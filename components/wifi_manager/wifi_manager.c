#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include <esp_timer.h>

#include "wifi_manager.h"
#include "system_events.h"

// ---------------------------------------------------------------------------
// Sabitler
// ---------------------------------------------------------------------------
static const char *TAG = "WIFI_MANAGER";

/** Bağlantı kopmalarında maksimum retry sayısı (log amaçlı) */
#define MAX_RETRY_LOG_THRESHOLD  5

// ---------------------------------------------------------------------------
// Modül özel değişkenler
// ---------------------------------------------------------------------------
static uint8_t s_retry_count = 0;
static esp_timer_handle_t s_reconnect_timer = NULL;
static bool s_wifi_init_done = false;
static esp_netif_t *s_sta_netif = NULL;

static void wifi_reconnect_timer_cb(void* arg) {
    ESP_LOGI(TAG, "Yeniden bağlanılıyor...");
    esp_wifi_connect();
}


// ---------------------------------------------------------------------------
// Olay Yöneticisi
// ---------------------------------------------------------------------------

/**
 * @brief Wi-Fi ve IP olaylarını yakalar; system_event_group'u günceller.
 *
 * Bu handler esp_event_loop_create_default() üzerinden çalışır.
 * FreeRTOS task'ı değildir, ISR benzeri kısa tutulmalıdır.
 */
static void wifi_event_handler(void        *arg,
                               esp_event_base_t event_base,
                               int32_t      event_id,
                               void        *event_data)
{
    // ------------------------------------------------------------------ //
    //  Wi-Fi STA Başlatıldı → Bağlanmayı dene                            //
    // ------------------------------------------------------------------ //
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Wi-Fi STA başlatıldı → bağlanılıyor...");
        esp_wifi_connect();
    }

    // ------------------------------------------------------------------ //
    //  Wi-Fi Bağlantısı Koptu → Bitleri güncelle ve yeniden bağlan       //
    // ------------------------------------------------------------------ //
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *disc =
            (wifi_event_sta_disconnected_t *)event_data;

        system_events_clear(WIFI_CONNECTED_BIT);
        system_events_set(WIFI_DISCONNECTED_BIT);

        s_retry_count++;

        switch (disc->reason) {
            case WIFI_REASON_AUTH_FAIL:
                ESP_LOGE(TAG, "Kimlik doğrulama başarısız! SSID/şifre yanlış olabilir. "
                              "Bağlantı yeniden deneniyor... (%d)", s_retry_count);
                break;
            case WIFI_REASON_NO_AP_FOUND:
                ESP_LOGW(TAG, "Ağ bulunamadı. Yeniden deneniyor... (%d)", s_retry_count);
                break;
            case WIFI_REASON_HANDSHAKE_TIMEOUT:
                ESP_LOGW(TAG, "Handshake zaman aşımı. Yeniden deneniyor... (%d)", s_retry_count);
                break;
            default:
                ESP_LOGW(TAG, "Bağlantı koptu (sebep: %d). Yeniden deneniyor... (%d)",
                         disc->reason, s_retry_count);
                break;
        }

        if (s_retry_count >= MAX_RETRY_LOG_THRESHOLD) {
            ESP_LOGE(TAG, "Bağlantı %d kez başarısız oldu!", s_retry_count);
        }

        // Exponential backoff
        int delay_ms = 1000 << (s_retry_count > 6 ? 5 : (s_retry_count - 1));
        if (delay_ms > 30000) delay_ms = 30000;
        
        ESP_LOGI(TAG, "%d ms sonra yeniden bağlanılacak...", delay_ms);
        esp_timer_start_once(s_reconnect_timer, delay_ms * 1000ULL);
    }

    // ------------------------------------------------------------------ //
    //  Wi-Fi STA Bağlandı (henüz IP yok)                                 //
    // ------------------------------------------------------------------ //
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_CONNECTED) {
        ESP_LOGI(TAG, "Wi-Fi katmanında bağlantı kuruldu. IP bekleniyor...");
        s_retry_count = 0; // Başarılı bağlantıda sayacı sıfırla
    }

    // ------------------------------------------------------------------ //
    //  IP Alındı → Sistem tam bağlandı                                   //
    // ------------------------------------------------------------------ //
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;

        ESP_LOGI(TAG, "IP alındı: " IPSTR, IP2STR(&event->ip_info.ip));

        system_events_clear(WIFI_DISCONNECTED_BIT);
        system_events_set(WIFI_CONNECTED_BIT);

        s_retry_count = 0;
    }
}

// ---------------------------------------------------------------------------
// Wi-Fi Başlatma ve Yapılandırma
// ---------------------------------------------------------------------------

/**
 * @brief Wi-Fi sürücüsünü ve ağ yığınını bir kez başlatır.
 */
void wifi_manager_init(void)
{
    if (s_wifi_init_done) {
        ESP_LOGW(TAG, "Wi-Fi zaten initialize edilmiş. Atlanıyor.");
        return;
    }

    // 1. LwIP ve Netif başlatma
    esp_err_t ret = esp_netif_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_netif_init basarisiz: %s", esp_err_to_name(ret));
    }

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event_loop basarisiz: %s", esp_err_to_name(ret));
    }

    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (s_sta_netif == NULL) {
        ESP_LOGE(TAG, "esp_netif_create_default_wifi_sta basarisiz!");
    }

    // 2. Wi-Fi Sürücü Başlatma
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init basarisiz: %s", esp_err_to_name(ret));
    }

    // Timer oluşturma
    esp_timer_create_args_t timer_args = {
        .callback = &wifi_reconnect_timer_cb,
        .name = "wifi_reconnect"
    };
    esp_timer_create(&timer_args, &s_reconnect_timer);

    // Olay dinleyicilerini kaydet
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    // SSID ve şifre yapılandırması
    wifi_config_t wifi_config = {
        .sta = {
            .ssid     = CONFIG_WIFI_SSID,
            .password = CONFIG_WIFI_PASSWORD,
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {
                .capable  = true,
                .required = false,
            },
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    
    // Güç tasarrufu kapalı
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    s_wifi_init_done = true;
    ESP_LOGI(TAG, "Wi-Fi altyapisi basariyla initialize edildi.");
}

/**
 * @brief Wi-Fi sürücüsünü başlatır.
 */
static void wifi_manager_start(void)
{
    if (!s_wifi_init_done) {
        ESP_LOGE(TAG, "Wi-Fi baslatilamadi: Once wifi_manager_init cagrilmali!");
        return;
    }

    esp_err_t ret = esp_wifi_start();
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "esp_wifi_start basarili.");
    } else if (ret == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "Wi-Fi zaten calisiyor.");
    } else {
        ESP_LOGE(TAG, "esp_wifi_start hatasi: %s", esp_err_to_name(ret));
    }
}

// ---------------------------------------------------------------------------
// DNS Canlılık Kontrolü
// ---------------------------------------------------------------------------

/**
 * @brief Google DNS'e UDP paketi göndererek gerçek internet erişimini doğrular.
 *
 * Sadece Wi-Fi layer bağlı görünse bile ISP veya modem tarafında kopukluk
 * olabilir. Bu fonksiyon "hayalet bağlantı" senaryosunu yakalar.
 *
 * @return true  → Paket gönderildi ve cevap alındı (internet var)
 * @return false → Bağlantı yok veya timeout
 */
static bool is_connection_alive(void)
{
    struct sockaddr_in dest_addr = {
        .sin_family = AF_INET,
        .sin_port   = htons(53), // DNS portu
    };
    inet_pton(AF_INET, "8.8.8.8", &dest_addr.sin_addr); // Google Public DNS

    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "Socket oluşturulamadı (errno: %d)", errno);
        return false;
    }

    struct timeval timeout = {
        .tv_sec  = WIFI_DNS_TIMEOUT_SEC,
        .tv_usec = 0,
    };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    // Minimal DNS sorgu paketi (www.google.com, A kaydı)
    const uint8_t dns_query[] = {
        0xaa, 0xaa, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x03, 0x77, 0x77, 0x77,
        0x06, 0x67, 0x6f, 0x6f, 0x67, 0x6c, 0x65, 0x03,
        0x63, 0x6f, 0x6d, 0x00, 0x00, 0x01, 0x00, 0x01
    };

    int err = sendto(sock, dns_query, sizeof(dns_query), 0,
                     (struct sockaddr *)&dest_addr, sizeof(dest_addr));
    if (err < 0) {
        ESP_LOGW(TAG, "DNS paketi gönderilemedi (errno: %d)", errno);
        close(sock);
        return false;
    }

    uint8_t response[128];
    socklen_t addr_len = sizeof(dest_addr);
    err = recvfrom(sock, response, sizeof(response), 0,
                   (struct sockaddr *)&dest_addr, &addr_len);
    close(sock);

    return (err > 0);
}

// ---------------------------------------------------------------------------
// Task: Wi-Fi Başlatıcı
// ---------------------------------------------------------------------------

/**
 * @brief Wi-Fi sürücüsünü başlatır, ilk IP'yi bekler, sonra silinir.
 *
 * Task hafızasını geri almak için vTaskDelete(NULL) ile temiz kapanır.
 * Reconnect işlemleri wifi_event_handler üstlenir.
 */
static void wifi_manager_task(void *pvParameters)
{
    ESP_LOGI(TAG, "Wi-Fi Manager Task başlatıldı.");
    wifi_manager_start();

    // İlk IP alınana kadar burada bloke ol
    system_events_wait(WIFI_CONNECTED_BIT, false, true, portMAX_DELAY);

    ESP_LOGI(TAG, "İlk Wi-Fi bağlantısı kuruldu. Başlatıcı task sonlandırılıyor.");
    vTaskDelete(NULL); // Task hafızasını FreeRTOS'a iade et
}

// ---------------------------------------------------------------------------
// Task: Bağlantı Canlılık Kontrolü
// ---------------------------------------------------------------------------

/**
 * @brief Belirli aralıklarla DNS sorgusu ile gerçek internet bağlantısını kontrol eder.
 *
 * Wi-Fi bağlı görünse bile DNS yanıt vermiyorsa bağlantıyı sıfırlar.
 */
static void wifi_connect_task(void *pvParameters)
{
    ESP_LOGI(TAG, "Wi-Fi Canlılık Kontrol Task başlatıldı.");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(WIFI_CONNECTIVITY_CHECK_MS));

        EventBits_t bits = system_events_get();

        if (!(bits & WIFI_CONNECTED_BIT)) {
            // Zaten kopuk; event handler yeniden bağlanmayı yönetiyor
            continue;
        }

        if (!is_connection_alive()) {
            ESP_LOGW(TAG, "DNS sorgusu başarısız! Bağlantı donmuş olabilir. Sıfırlanıyor...");

            system_events_clear(WIFI_CONNECTED_BIT);
            system_events_set(WIFI_DISCONNECTED_BIT);

            esp_wifi_disconnect();
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_wifi_connect();
        } else {
            ESP_LOGD(TAG, "Bağlantı canlı (DNS OK).");
        }
    }
}

// ---------------------------------------------------------------------------
// Dışa Açık API
// ---------------------------------------------------------------------------

void wifi_manager_start_task(void)
{
    BaseType_t ret;

    ret = xTaskCreate(wifi_manager_task, "wifi_mgr", 4096, NULL, 5, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "wifi_manager_task oluşturulamadı!");
    }

    ret = xTaskCreate(wifi_connect_task, "wifi_chk", 3072, NULL, 2, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "wifi_connect_task oluşturulamadı!");
    }
}