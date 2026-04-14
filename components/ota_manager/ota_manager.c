#include "ota_manager.h"

#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"

#include "esp_system.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_crt_bundle.h"

#include "cJSON.h"

// Merkezi event group ve bit tanımları (handle_manager yerine sistem kendi modülü)
#include "system_events.h"

static const char *TAG = "OTA_MANAGER";

/** GitHub API'den alınan yeni versiyon etiketi (dışarıya extern ile açık) */
char new_version_tag[32] = {0};

/** Firmware indirme URL'si (modül içi) */
static char download_url[256] = {0};


// ============================================================
//  HTTP EVENT HANDLER'LARI
// ============================================================

/**
 * @brief GitHub API (JSON) bağlantısı için HTTP event handler.
 *
 *  Bağlantı kurulduğunda (HTTP_EVENT_ON_CONNECTED):
 *    - Authorization: token <GITHUB_TOKEN>
 *    - Accept: application/vnd.github.v3+json
 *  başlıkları eklenir; böylece API kimlik doğrulaması ve JSON yanıtı sağlanır.
 */
static esp_err_t http_event_handler_json(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_CONNECTED) {
        char auth_header[160];
        snprintf(auth_header, sizeof(auth_header), "token %s", GITHUB_TOKEN);
        esp_http_client_set_header(evt->client, "Authorization", auth_header);
        esp_http_client_set_header(evt->client, "Accept",
                                   "application/vnd.github.v3+json");
    }
    return ESP_OK;
}

/**
 * @brief OTA binary indirme için HTTP event handler.
 *
 *  - HTTP_EVENT_ON_CONNECTED: Authorization + Accept: application/octet-stream
 *  - HTTP_EVENT_REDIRECT: Yönlendirme sonrası Authorization header'ı kaldırılır
 *    (GitHub CDN yönlendirmeleri token gerektirmez; token gönderilirse hata verir).
 */
static esp_err_t http_event_handler_ota(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_CONNECTED) {
        char auth_header[160];
        snprintf(auth_header, sizeof(auth_header), "token %s", GITHUB_TOKEN);
        esp_http_client_set_header(evt->client, "Authorization", auth_header);
        esp_http_client_set_header(evt->client, "Accept",
                                   "application/octet-stream");
    } else if (evt->event_id == HTTP_EVENT_REDIRECT) {
        // CDN yönlendirmelerinde token gönderme — 400/403 hatasını önler
        esp_http_client_set_header(evt->client, "Authorization", NULL);
    }
    return ESP_OK;
}


// ============================================================
//  GITHUB VERSİYON KONTROLÜ
// ============================================================

/**
 * @brief GitHub Releases API'sinden en son sürüm bilgisini alır.
 *
 * Başarılı olursa:
 *   - new_version_tag → release tag (örn. "v1.0.4")
 *   - download_url    → firmware.bin asset'inin API URL'si
 *
 * @return ESP_OK  — bilgi başarıyla alındı
 * @return ESP_FAIL — ağ/ayrıştırma hatası veya BINARY_FILENAME bulunamadı
 */
esp_err_t check_github_update(void)
{
    ESP_LOGI(TAG, "GitHub versiyon kontrolü başlatılıyor...");
    ESP_LOGI(TAG, "Mevcut sürüm: %s", SOFTWARE_VERSION);

    esp_http_client_config_t config = {
        .url                 = GITHUB_REPO_URL,
        .method              = HTTP_METHOD_GET,
        .crt_bundle_attach   = esp_crt_bundle_attach,
        .disable_auto_redirect = true,
        .timeout_ms          = 10000,
        .event_handler       = http_event_handler_json,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        ESP_LOGE(TAG, "HTTP istemcisi başlatılamadı.");
        return ESP_FAIL;
    }

    esp_err_t err = esp_http_client_open(client, 0 /* write_len */);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP bağlantısı açılamadı: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return err;
    }

    int content_length = esp_http_client_fetch_headers(client);
    if (content_length <= 0) {
        ESP_LOGE(TAG, "HTTP başlıkları alınamadı (content_length=%d).", content_length);
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    // JSON yanıtını tutacak buffer
    char *buffer = malloc(content_length + 1);
    if (!buffer) {
        ESP_LOGE(TAG, "Bellek yetersiz (%d byte).", content_length + 1);
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    int read_len = esp_http_client_read_response(client, buffer, content_length);
    buffer[read_len] = '\0';
    esp_http_client_cleanup(client);

    // JSON ayrıştırma
    cJSON *json = cJSON_Parse(buffer);
    free(buffer);

    if (!json) {
        ESP_LOGE(TAG, "JSON ayrıştırma hatası.");
        return ESP_FAIL;
    }

    // Versiyon etiketi
    cJSON *tag = cJSON_GetObjectItemCaseSensitive(json, "tag_name");
    if (cJSON_IsString(tag) && tag->valuestring) {
        strncpy(new_version_tag, tag->valuestring, sizeof(new_version_tag) - 1);
        new_version_tag[sizeof(new_version_tag) - 1] = '\0';
        ESP_LOGI(TAG, "En son sürüm: %s", new_version_tag);
    }

    // Asset URL'si arama
    cJSON *assets = cJSON_GetObjectItemCaseSensitive(json, "assets");
    cJSON *asset  = NULL;
    bool   found  = false;

    cJSON_ArrayForEach(asset, assets) {
        cJSON *name = cJSON_GetObjectItemCaseSensitive(asset, "name");
        if (cJSON_IsString(name) &&
            strcmp(name->valuestring, BINARY_FILENAME) == 0) {
            cJSON *url = cJSON_GetObjectItemCaseSensitive(asset, "url");
            if (cJSON_IsString(url)) {
                strncpy(download_url, url->valuestring,
                        sizeof(download_url) - 1);
                download_url[sizeof(download_url) - 1] = '\0';
                found = true;
                break;
            }
        }
    }

    cJSON_Delete(json);

    if (!found) {
        ESP_LOGW(TAG, "\"%s\" asset'i bulunamadı.", BINARY_FILENAME);
    }
    return found ? ESP_OK : ESP_FAIL;
}


// ============================================================
//  OTA İNDİRME VE UYGULAMA
// ============================================================

/**
 * @brief Daha önce check_github_update() ile doldurulan download_url'den
 *        firmware'i indirir ve flasha yazar.
 *
 * İndirme ilerlemesi her %10'da bir loglanır.
 * Başarılı olursa 3 saniye beklendikten sonra esp_restart() çağrılır.
 */
void run_ota_with_progress(void)
{
    if (download_url[0] == '\0') {
        ESP_LOGE(TAG, "İndirme URL'si boş — check_github_update() önce çağrılmalı.");
        return;
    }

    ESP_LOGW(TAG, "OTA güncelleme başlatılıyor...");
    ESP_LOGI(TAG, "URL: %s", download_url);

    esp_http_client_config_t http_cfg = {
        .url               = download_url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler     = http_event_handler_ota,
        .timeout_ms        = 60000,
        .keep_alive_enable = true,
        .buffer_size       = 4096,
        .buffer_size_tx    = 4096,
    };

    esp_https_ota_config_t ota_cfg = {
        .http_config = &http_cfg,
    };

    esp_https_ota_handle_t ota_handle = NULL;
    esp_err_t err = esp_https_ota_begin(&ota_cfg, &ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA başlatılamadı: %s", esp_err_to_name(err));
        return;
    }

    int total_size  = esp_https_ota_get_image_size(ota_handle);
    int last_pct    = -1;

    // Firmware indirme döngüsü
    while (1) {
        err = esp_https_ota_perform(ota_handle);
        if (err != ESP_ERR_HTTPS_OTA_IN_PROGRESS) break;

        if (total_size > 0) {
            int written  = esp_https_ota_get_image_len_read(ota_handle);
            int pct      = (written * 100) / total_size;
            int pct_step = (pct / 10) * 10; // Her %10'da bir log
            if (pct_step > last_pct) {
                ESP_LOGI(TAG, "İndiriliyor... %%%d  (%d / %d byte)",
                         pct_step, written, total_size);
                last_pct = pct_step;
            }
        }
    }

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA indirme hatası: %s", esp_err_to_name(err));
        esp_https_ota_abort(ota_handle);
        return;
    }

    err = esp_https_ota_finish(ota_handle);
    if (err == ESP_OK) {
        ESP_LOGW(TAG, "OTA BAŞARILI! 3 saniye içinde yeniden başlatılıyor...");
        vTaskDelay(pdMS_TO_TICKS(3000));
        esp_restart();
    } else {
        ESP_LOGE(TAG, "OTA bitirme hatası: %s", esp_err_to_name(err));
    }
}


// ============================================================
//  OTA KONTROL GİRİŞ NOKTASI
// ============================================================

/**
 * @brief Tek çağrılık OTA kontrol fonksiyonu.
 *
 * - GitHub'dan versiyon sorgular.
 * - Yeni sürüm varsa: OTA_READY_BIT'i temizler → güncelleme yapar → restart.
 * - Güncel ise: OTA_READY_BIT'i set eder → sistem normal akışa geçer.
 *
 * Bu fonksiyon WiFi bağlantısı kurulduktan sonra, MQTT/Config başlamadan
 * önce app_main içinden çağrılmalıdır.
 */
void ota_update_check(void)
{
    ESP_LOGI(TAG, "=== OTA Güncelleme Kontrolü ===");
    ESP_LOGI(TAG, "Mevcut firmware: %s", SOFTWARE_VERSION);

    if (check_github_update() == ESP_OK) {
        if (strcmp(new_version_tag, SOFTWARE_VERSION) != 0) {
            ESP_LOGW(TAG, "Yeni sürüm bulundu: %s (mevcut: %s)",
                     new_version_tag, SOFTWARE_VERSION);

            // Güncelleme sırasında diğer task'ların OTA_READY_BIT'i
            // beklemesini sağlıyoruz (bit temizlendi → bloke olurlar).
            if (system_event_group) {
                xEventGroupClearBits(system_event_group, OTA_READY_BIT);
            }

            run_ota_with_progress();
            // run_ota_with_progress() başarılıysa esp_restart() çağrıldığından
            // buraya düşülmez. Hata durumunda devam etmesine izin veriyoruz.
        } else {
            ESP_LOGI(TAG, "Firmware güncel.");
        }
    } else {
        ESP_LOGW(TAG, "GitHub'a ulaşılamadı veya sürüm bilgisi alınamadı. "
                      "OTA atlanıyor.");
    }

    // Kontrol tamamlandı (güncelleme yoksa veya hata aldıysa) → sisteme sinyal ver
    if (system_event_group) {
        xEventGroupSetBits(system_event_group, OTA_READY_BIT);
    }
    ESP_LOGI(TAG, "OTA kontrolü tamamlandı. OTA_READY_BIT set edildi.");
}
