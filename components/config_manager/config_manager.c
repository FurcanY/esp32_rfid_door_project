#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"

#include "esp_log.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "cJSON.h"

#include "config_manager.h"
#include "system_events.h"

static const char *TAG = "CONFIG_MANAGER";

// NVS
#define NVS_NAMESPACE   "cfg"
#define NVS_KEY_DOOR_ID "door_id"
#define NVS_KEY_DIR     "direction"

// ---------------------------------------------------------------------------
// Modül özel durum
// ---------------------------------------------------------------------------
static char    s_door_id[CONFIG_DOOR_ID_MAX_LEN] = {0};
static int8_t  s_direction = -1;
static bool    s_ready     = false;

// Handshake yanıtı için sinyal (config_task ile mqtt callback arasında)
static volatile bool s_response_received = false;

// ---------------------------------------------------------------------------
// NVS İşlemleri
// ---------------------------------------------------------------------------

static bool nvs_load_config(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) return false;

    size_t len = sizeof(s_door_id);
    bool ok = (nvs_get_str(h, NVS_KEY_DOOR_ID, s_door_id, &len) == ESP_OK);

    uint8_t dir = 0;
    if (nvs_get_u8(h, NVS_KEY_DIR, &dir) == ESP_OK) {
        s_direction = (int8_t)dir;
    }

    nvs_close(h);

    if (ok && strlen(s_door_id) > 0) {
        ESP_LOGI(TAG, "NVS'den yüklendi: door_id=%s, direction=%d",
                 s_door_id, s_direction);
        return true;
    }
    return false;
}

static void nvs_save_config(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "NVS açılamadı!");
        return;
    }
    nvs_set_str(h, NVS_KEY_DOOR_ID, s_door_id);
    nvs_set_u8 (h, NVS_KEY_DIR, (uint8_t)s_direction);
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "Konfigürasyon NVS'e kaydedildi.");
}

// ---------------------------------------------------------------------------
// Dışa Açık: MQTT'den gelen handshake yanıtını işle
// ---------------------------------------------------------------------------

void config_manager_handle_response(const char *payload, int len)
{
    char buf[256];
    if (len >= (int)sizeof(buf)) {
        ESP_LOGE(TAG, "Config yanıtı çok büyük.");
        return;
    }
    memcpy(buf, payload, len);
    buf[len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        ESP_LOGE(TAG, "Config JSON parse hatası.");
        return;
    }

    cJSON *status_j  = cJSON_GetObjectItem(root, "status");
    cJSON *door_j    = cJSON_GetObjectItem(root, "door_id");
    cJSON *dir_j     = cJSON_GetObjectItem(root, "direction");

    if (cJSON_IsString(status_j) &&
        strcasecmp(status_j->valuestring, "OK") == 0 &&
        cJSON_IsString(door_j))
    {
        strncpy(s_door_id, door_j->valuestring, sizeof(s_door_id) - 1);
        s_door_id[sizeof(s_door_id) - 1] = '\0';

        if (cJSON_IsNumber(dir_j)) {
            s_direction = (int8_t)dir_j->valueint;
        } else {
            s_direction = 0;
        }

        ESP_LOGI(TAG, "Handshake OK: door_id=%s, direction=%d",
                 s_door_id, s_direction);

        nvs_save_config();
        s_response_received = true;

    } else if (cJSON_IsString(status_j) &&
               strcasecmp(status_j->valuestring, "UNREGISTERED") == 0) {
        ESP_LOGE(TAG, "Bu cihaz backend'e kayıtlı değil! MAC adresini backend'e ekleyin.");
        // Yanıt alındı ama geçersiz — yeniden deneme için true set etme
        // s_response_received = false; (zaten false)
    }

    cJSON_Delete(root);
}

// ---------------------------------------------------------------------------
// Task: Handshake
// ---------------------------------------------------------------------------

static void config_task(void *pvParameters)
{
    ESP_LOGI(TAG, "Config Manager Task başlatıldı.");

    // 1. Önce NVS'den yükle (Offline çalışabilme ve hızlı boot için)
    bool is_nvs_loaded = nvs_load_config();
    if (is_nvs_loaded) {
        s_ready = true;
        system_events_set(CONFIG_READY_BIT);
        ESP_LOGI(TAG, "Konfigürasyon NVS'den yüklendi. Sistem çalışmaya başlıyor...");
    }

    // 2. MAC adresini al
    char mac_str[CONFIG_MAC_STR_LEN];
    config_manager_get_mac(mac_str, sizeof(mac_str));
    ESP_LOGI(TAG, "Cihaz MAC: %s", mac_str);

    // 3. MQTT hazır olana kadar bekle
    xEventGroupWaitBits(system_event_group, MQTT_CONNECTED_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);

    // 4. Arka plan güncelleme (Refresh) döngüsü
    // NVS dolu olsa bile en güncel ayarı çekmek için her zaman bir kez çalışır.
    bool backend_synced = false;

    while (!backend_synced) {
        s_response_received = false;

        char payload[64];
        snprintf(payload, sizeof(payload), "{\"mac\":\"%s\"}", mac_str);

        extern bool mqtt_manager_publish_raw(const char *topic, const char *payload, int qos);
        bool ok = mqtt_manager_publish_raw("rfid/config/request", payload, 1);

        if (!ok) {
            ESP_LOGW(TAG, "Config publish başarısız. MQTT bekleniyor...");
            xEventGroupWaitBits(system_event_group, MQTT_CONNECTED_BIT,
                                pdFALSE, pdTRUE, portMAX_DELAY);
            continue;
        }

        ESP_LOGI(TAG, "Backend ile senkronizasyon isteği gönderildi...");

        // Yanıt için bekle
        uint32_t elapsed = 0;
        while (!s_response_received && elapsed < CONFIG_HANDSHAKE_TIMEOUT_MS) {
            vTaskDelay(pdMS_TO_TICKS(100));
            elapsed += 100;
        }

        if (s_response_received) {
            // Yanıt başarıyla alındı ve handle_response içinde NVS'ye yazıldı.
            s_ready = true;
            system_events_set(CONFIG_READY_BIT);
            backend_synced = true; // Senkronizasyon bitti, döngüden çık
            ESP_LOGI(TAG, "Cihaz backend ile başarıyla güncellendi! door_id=%s", s_door_id);
        } else {
            // Eğer yanıt gelmediyse:
            if (is_nvs_loaded) {
                // NVS'de eski veri var, cihaz çalışmaya devam edebilir.
                // Sistemi tıkamamak için sunucuyu darlamayı bırak, 60 saniye sonra tekrar dene.
                ESP_LOGW(TAG, "Backend'den yanıt alınamadı ama NVS verisi ile çalışmaya devam ediliyor. 60sn sonra tekrar denenecek.");
                vTaskDelay(pdMS_TO_TICKS(60000));
            } else {
                // Cihaz fabrikadan yeni çıkmış (NVS boş) ve sunucuya da ulaşamıyor. Cihaz felç durumunda.
                // Hızlıca tekrar denemesi lazım.
                ESP_LOGW(TAG, "Cihazın yapılandırması YOK! %d ms sonra tekrar deneniyor...", CONFIG_HANDSHAKE_RETRY_MS);
                vTaskDelay(pdMS_TO_TICKS(CONFIG_HANDSHAKE_RETRY_MS));
            }
        }
    }

    ESP_LOGI(TAG, "Config Manager görevi tamamlandı. Task sonlandırılıyor.");
    vTaskDelete(NULL);
}

// ---------------------------------------------------------------------------
// Dışa Açık API
// ---------------------------------------------------------------------------

void config_manager_start_task(void)
{
    BaseType_t ret = xTaskCreate(config_task, "cfg_task", 4096, NULL, 4, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "config_task oluşturulamadı!");
    }
}

bool config_manager_get_door_id(char *buf, size_t buf_len)
{
    if (!buf || buf_len == 0 || !s_ready) return false;
    strncpy(buf, s_door_id, buf_len - 1);
    buf[buf_len - 1] = '\0';
    return (strlen(buf) > 0);
}

int8_t config_manager_get_direction(void)
{
    return s_direction;
}

bool config_manager_is_ready(void)
{
    return s_ready;
}

void config_manager_get_mac(char *buf, size_t buf_len)
{
    uint8_t mac[6];
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    snprintf(buf, buf_len, "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}