#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

/**
 * @file wifi_manager.h
 * @brief Wi-Fi bağlantı yönetimi: init, reconnect, DNS canlılık kontrolü
 *
 * Mimari:
 *  - wifi_manager_task  : Wi-Fi'yı başlatır, ilk bağlantıyı bekler, sonra silinir.
 *  - wifi_connect_task  : 15 sn'de bir DNS ile bağlantının gerçekten canlı olduğunu
 *                         doğrular; "hayalet bağlantı" senaryolarını yakalar.
 *  - wifi_event_handler : WIFI_EVENT ve IP_EVENT olaylarını yakalar,
 *                         system_event_group bitlerini günceller.
 *
 * Reconnect stratejisi: esp_wifi_connect() çağrısı yeterlidir; sürücü
 * kendi içinde yeniden deneme yapar. Burada ek exponential backoff
 * uygulanmamıştır; ihtiyaç halinde WIFI_EVENT_STA_DISCONNECTED handler'ına
 * eklenebilir.
 */

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

// ---------------------------------------------------------------------------
// Yapılandırma (Kconfig ile override edilebilir)
// ---------------------------------------------------------------------------
#ifndef CONFIG_WIFI_SSID
    #define CONFIG_WIFI_SSID "YOUR_SSID"
#endif

#ifndef CONFIG_WIFI_PASSWORD
    #define CONFIG_WIFI_PASSWORD "YOUR_PASSWORD"
#endif

/** DNS canlılık kontrolü aralığı (ms) */
#define WIFI_CONNECTIVITY_CHECK_MS   (15 * 1000)

/** DNS sorgusu için timeout (saniye) */
#define WIFI_DNS_TIMEOUT_SEC         2

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief Wi-Fi sürücüsünü ve ağ yığınını (netif) bir kez başlatır.
 *        app_main içinde, task'lar başlamadan önce çağrılmalıdır.
 */
void wifi_manager_init(void);

/**
 * @brief Wi-Fi Manager ve Connectivity Check task'larını başlatır.
 */
void wifi_manager_start_task(void);

#endif // WIFI_MANAGER_H