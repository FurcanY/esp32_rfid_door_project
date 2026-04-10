#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mqtt_client.h"

#include "config_manager.h"
#include "mqtt_manager.h"
#include "system_events.h"

static const char *TAG = "MQTT_MANAGER";

// ---------------------------------------------------------------------------
// Modül özel durum
// ---------------------------------------------------------------------------
static esp_mqtt_client_handle_t s_mqtt_client    = NULL;
static volatile bool             s_mqtt_connected = false;
static uint8_t                   s_mqtt_retry_cnt = 0;

/** Son erişim yanıtı */
static mqtt_access_response_t s_last_response  = {0};
static SemaphoreHandle_t      s_response_mutex = NULL;

/** Kapıya özel response topic (handshake'ten sonra doldurulur) */
static char s_door_response_topic[64] = {0};

// ---------------------------------------------------------------------------
// Yardımcı: JSON Erişim Yanıtını Parse Et
// ---------------------------------------------------------------------------

static void parse_access_response(const char *json_str, int len)
{
    char buf[256];
    if (len >= (int)sizeof(buf)) {
        ESP_LOGE(TAG, "JSON yanıtı çok büyük (%d byte).", len);
        return;
    }
    memcpy(buf, json_str, len);
    buf[len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        ESP_LOGE(TAG, "JSON parse hatası.");
        return;
    }

    cJSON *card_j   = cJSON_GetObjectItem(root, "card_id");
    cJSON *access_j = cJSON_GetObjectItem(root, "access");

    if (cJSON_IsString(card_j) && cJSON_IsString(access_j)) {
        xSemaphoreTake(s_response_mutex, portMAX_DELAY);

        strncpy(s_last_response.card_id, card_j->valuestring,
                sizeof(s_last_response.card_id) - 1);
        s_last_response.card_id[sizeof(s_last_response.card_id) - 1] = '\0';

        s_last_response.access_granted =
            (strcasecmp(access_j->valuestring, "GRANTED") == 0);
        s_last_response.valid = true;

        xSemaphoreGive(s_response_mutex);

        ESP_LOGI(TAG, "Erişim yanıtı: %s → %s",
                 s_last_response.card_id,
                 s_last_response.access_granted ? "ONAYLANDI" : "REDDEDİLDİ");
    } else {
        ESP_LOGW(TAG, "Yanıt JSON'da card_id veya access eksik.");
    }

    cJSON_Delete(root);
}

// ---------------------------------------------------------------------------
// MQTT Olay Yöneticisi
// ---------------------------------------------------------------------------

static void mqtt_event_handler(void            *handler_args,
                               esp_event_base_t  base,
                               int32_t           event_id,
                               void             *event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {

    // --------------------------------------------------------------------- //
    case MQTT_EVENT_CONNECTED:
        s_mqtt_connected = true;
        s_mqtt_retry_cnt = 0;
        system_events_set(MQTT_CONNECTED_BIT);
        system_events_clear(MQTT_DISCONNECTED_BIT);

        ESP_LOGI(TAG, "MQTT broker'a bağlandı.");

        // Handshake response topic'ini subscribe et: rfid/config/response/{MAC}
        {
            char mac[CONFIG_MAC_STR_LEN];
            config_manager_get_mac(mac, sizeof(mac));
            char config_resp_topic[64];
            snprintf(config_resp_topic, sizeof(config_resp_topic),
                     "rfid/config/response/%s", mac);
            esp_mqtt_client_subscribe(s_mqtt_client, config_resp_topic, 1);
            ESP_LOGI(TAG, "Config response topic subscribe edildi: %s",
                     config_resp_topic);
        }

        // Eğer door_id zaten biliniyorsa (NVS'den yüklendiyse) response topic'ini tekrar subscribe et
        if (strlen(s_door_response_topic) > 0) {
            esp_mqtt_client_subscribe(s_mqtt_client, s_door_response_topic, 1);
            ESP_LOGI(TAG, "Door response topic yeniden subscribe: %s",
                     s_door_response_topic);
        }
        break;

    // --------------------------------------------------------------------- //
    case MQTT_EVENT_DISCONNECTED:
        s_mqtt_connected = false;
        system_events_clear(MQTT_CONNECTED_BIT);
        system_events_set(MQTT_DISCONNECTED_BIT);

        s_mqtt_retry_cnt++;
        ESP_LOGW(TAG, "MQTT koptu. Retry: %d", s_mqtt_retry_cnt);

        ESP_LOGW(TAG, "MQTT koptu. ESP-MQTT arka planda yeniden bağlanmayı deneyecek... Retry: %d", s_mqtt_retry_cnt);
        s_mqtt_retry_cnt = 0;

        break;

    // --------------------------------------------------------------------- //
    case MQTT_EVENT_DATA:
        {
            // Hangi topic'ten geldi?
            char topic_buf[128] = {0};
            int tlen = (event->topic_len < (int)sizeof(topic_buf) - 1)
                       ? event->topic_len : (int)sizeof(topic_buf) - 1;
            memcpy(topic_buf, event->topic, tlen);

            ESP_LOGI(TAG, "Veri | topic=%s | %d byte", topic_buf, event->data_len);

            // 1. Config (handshake) yanıtı mı?
            if (strstr(topic_buf, "rfid/config/response/") != NULL) {
                config_manager_handle_response(event->data, event->data_len);
            }
            // 2. Erişim yanıtı mı? (rfid/{door_id}/access/response)
            else if (strlen(s_door_response_topic) > 0 &&
                     strcmp(topic_buf, s_door_response_topic) == 0) {
                parse_access_response(event->data, event->data_len);
            }
        }
        break;

    // --------------------------------------------------------------------- //
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT hatası: tip=%d", event->error_handle->error_type);
        if (event->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            ESP_LOGE(TAG, "TLS/TCP hata kodu: 0x%x",
                     event->error_handle->esp_tls_last_esp_err);
        }
        break;

    case MQTT_EVENT_PUBLISHED:
        ESP_LOGD(TAG, "Publish OK (msg_id=%d)", event->msg_id);
        break;

    case MQTT_EVENT_SUBSCRIBED:
        ESP_LOGI(TAG, "Subscribe OK (msg_id=%d)", event->msg_id);
        break;

    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Task: MQTT Başlatıcı
// ---------------------------------------------------------------------------

static void mqtt_manager_task(void *pvParameters)
{
    ESP_LOGI(TAG, "MQTT Manager Task başlatıldı. Wi-Fi bekleniyor...");

    xEventGroupWaitBits(system_event_group, WIFI_CONNECTED_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);

    ESP_LOGI(TAG, "Wi-Fi hazır. MQTT başlatılıyor...");

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker = {
            .address.uri = CONFIG_MQTT_BROKER_URI,
            .verification = {
                // WSS (WebSocket over TLS): Sertifika bundle'dan
                .crt_bundle_attach          = esp_crt_bundle_attach,
                .skip_cert_common_name_check = true, // Kendi broker'ı için
            },
        },
        .credentials = {
            .client_id              = CONFIG_MQTT_CLIENT_ID,
            .username               = CONFIG_MQTT_USERNAME,
            .authentication.password = CONFIG_MQTT_PASSWORD,
        },
        .network = {
            .timeout_ms             = MQTT_CONNECT_TIMEOUT_MS,
            .disable_auto_reconnect = false,
        },
        .session = {
            .keepalive = MQTT_KEEPALIVE_SEC,
        },
    };

    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_mqtt_client) {
        ESP_LOGE(TAG, "MQTT istemci oluşturulamadı!");
        vTaskDelete(NULL);
        return;
    }

    ESP_ERROR_CHECK(esp_mqtt_client_register_event(
        s_mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL));

    ESP_ERROR_CHECK(esp_mqtt_client_start(s_mqtt_client));

    ESP_LOGI(TAG, "MQTT istemci başlatıldı.");
    vTaskDelete(NULL);
}

// ---------------------------------------------------------------------------
// Dışa Açık API
// ---------------------------------------------------------------------------

void mqtt_manager_start_task(void)
{
    if (!s_response_mutex) {
        s_response_mutex = xSemaphoreCreateMutex();
    }

    BaseType_t ret = xTaskCreate(mqtt_manager_task, "mqtt_mgr", 4096, NULL, 4, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "mqtt_manager_task oluşturulamadı!");
    }
}

void mqtt_manager_subscribe_door_response(const char *door_id)
{
    if (!door_id || strlen(door_id) == 0) return;

    snprintf(s_door_response_topic, sizeof(s_door_response_topic),
             "rfid/%s/access/response", door_id);

    if (s_mqtt_connected && s_mqtt_client) {
        esp_mqtt_client_subscribe(s_mqtt_client, s_door_response_topic, 1);
        ESP_LOGI(TAG, "Door response topic subscribe edildi: %s",
                 s_door_response_topic);
    } else {
        // MQTT_EVENT_CONNECTED handler'ı yeniden bağlanınca subscribe edecek
        ESP_LOGW(TAG, "MQTT bağlı değil; door topic kaydedildi, bağlanınca subscribe edilecek.");
    }
}

bool mqtt_manager_publish_raw(const char *topic, const char *payload, int qos)
{
    if (!s_mqtt_connected || !s_mqtt_client) {
        ESP_LOGW(TAG, "publish_raw: MQTT bağlı değil.");
        return false;
    }

    int msg_id = esp_mqtt_client_publish(s_mqtt_client, topic, payload, 0, qos, 0);
    if (msg_id < 0) {
        ESP_LOGE(TAG, "publish_raw başarısız! topic=%s", topic);
        return false;
    }

    ESP_LOGI(TAG, "publish_raw OK | topic=%s", topic);
    return true;
}

bool mqtt_manager_publish_access_request(const char *card_id, time_t timestamp)
{
    // Rate limiting: 200ms içinde aynı kart tekrar gelmesin
    static int64_t s_last_pub_ms = 0;
    int64_t now_ms = esp_timer_get_time() / 1000LL;
    if (now_ms - s_last_pub_ms < 200) {
        ESP_LOGW(TAG, "Rate limit: Publish iptal edildi.");
        return false;
    }
    s_last_pub_ms = now_ms;

    // Önceki yanıtı temizle
    mqtt_manager_clear_response();

    if (!s_mqtt_connected || !s_mqtt_client) {
        ESP_LOGW(TAG, "MQTT bağlı değil; publish yapılamadı.");
        return false;
    }

    // door_id ve direction'ı config_manager'dan al
    char door_id[CONFIG_DOOR_ID_MAX_LEN] = {0};
    if (!config_manager_get_door_id(door_id, sizeof(door_id))) {
        ESP_LOGE(TAG, "door_id bilinmiyor! Handshake tamamlandı mı?");
        return false;
    }
    int8_t direction = config_manager_get_direction();

    // JSON payload
    char payload[256];
    snprintf(payload, sizeof(payload),
             "{"
             "\"device_id\":\"%s\","
             "\"card_id\":\"%s\","
             "\"door_id\":\"%s\","
             "\"timestamp\":%lld,"
             "\"direction\":%d"
             "}",
             CONFIG_MQTT_DEVICE_ID,
             card_id,
             door_id,
             (long long)timestamp,
             (int)direction);

    int msg_id = esp_mqtt_client_publish(
        s_mqtt_client,
        MQTT_TOPIC_ACCESS_REQUEST,
        payload,
        0, 1, 0);

    if (msg_id < 0) {
        ESP_LOGE(TAG, "Access request publish başarısız!");
        return false;
    }

    ESP_LOGI(TAG, "Access request → door=%s | card=%s | dir=%d",
             door_id, card_id, direction);
    return true;
}

bool mqtt_manager_get_response(mqtt_access_response_t *out)
{
    if (!out || !s_response_mutex) return false;

    xSemaphoreTake(s_response_mutex, portMAX_DELAY);
    bool has = s_last_response.valid;
    if (has) {
        *out = s_last_response;
        s_last_response.valid = false;
    }
    xSemaphoreGive(s_response_mutex);

    return has;
}

void mqtt_manager_clear_response(void)
{
    if (!s_response_mutex) return;
    xSemaphoreTake(s_response_mutex, portMAX_DELAY);
    s_last_response.valid = false;
    memset(s_last_response.card_id, 0, sizeof(s_last_response.card_id));
    xSemaphoreGive(s_response_mutex);
}

bool mqtt_manager_is_connected(void)
{
    return s_mqtt_connected;
}