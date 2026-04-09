#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "nvs_flash.h"

// Sistem bileşenleri
#include "system_events.h"
#include "wifi_manager.h"
#include "time_manager.h"
#include "mqtt_manager.h"
#include "rfid_manager.h"
#include "door_manager.h"
#include "ui_manager.h"
#include "system_monitor.h"

static const char *TAG = "MAIN";

// ---------------------------------------------------------------------------
// Watchdog yapılandırması
// ---------------------------------------------------------------------------
#define WDT_TIMEOUT_SEC     30   ///< Watchdog zaman aşımı (saniye)

// ---------------------------------------------------------------------------
// Queue Boyutu
// ---------------------------------------------------------------------------
#define RFID_QUEUE_SIZE     5    ///< Eşzamanlı işlenecek maksimum kart olayı

// ---------------------------------------------------------------------------
// Yardımcı Fonksiyonlar
// ---------------------------------------------------------------------------

/**
 * @brief NVS (Non-Volatile Storage) başlatma.
 *
 * NVS, Wi-Fi ve diğer ESP-IDF bileşenlerinin kalıcı veri saklaması için
 * gereklidir. Bölüm doluysa veya format değiştiyse siler ve yeniden başlatır.
 */
static void init_nvs(void)
{
    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS bölümü geçersiz. Siliniyor ve yeniden başlatılıyor...");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }

    ESP_ERROR_CHECK(ret);
    ESP_LOGI(TAG, "NVS başarıyla başlatıldı.");
}

/**
 * @brief Task Watchdog'u başlatır.
 *
 * Bir task WDT_TIMEOUT_SEC saniye boyunca hiç dönmezse (deadlock, sonsuz döngü)
 * sistem otomatik olarak yeniden başlatılır.
 *
 * NOT: Her uzun süre çalışan task esp_task_wdt_reset() çağırmalıdır.
 * Bu örnekte basitlik için sadece app_main'de aktive edilmiştir.
 */
static void init_watchdog(void)
{
#if CONFIG_ESP_TASK_WDT
    esp_task_wdt_config_t wdt_cfg = {
        .timeout_ms    = WDT_TIMEOUT_SEC * 1000,
        .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,
        .trigger_panic  = true,  // WDT tetiklenirse panic → core dump
    };
    ESP_ERROR_CHECK(esp_task_wdt_reconfigure(&wdt_cfg));
    ESP_LOGI(TAG, "Task Watchdog başlatıldı (%d sn timeout).", WDT_TIMEOUT_SEC);
#else
    ESP_LOGW(TAG, "CONFIG_ESP_TASK_WDT devre dışı. Watchdog aktif değil.");
#endif
}

/**
 * @brief Heap durumunu loglar (bellek sızıntısı takibi için).
 */
static void log_heap_info(void)
{
    ESP_LOGI(TAG, "Heap: toplam=%lu, boş=%lu, min_boş=%lu",
             (unsigned long)esp_get_minimum_free_heap_size() + heap_caps_get_free_size(MALLOC_CAP_8BIT) - heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
}

// ---------------------------------------------------------------------------
// Ana Uygulama
// ---------------------------------------------------------------------------

/**
 * @brief Uygulama giriş noktası.
 *
 * Başlatma sırası (sıra önemlidir):
 *  1. NVS           → Diğer bileşenler NVS'e bağımlıdır
 *  2. Watchdog      → Sistem stabilitesi için erken başlatılmalı
 *  3. SystemEvents  → EventGroup, tüm task'lardan önce var olmalı
 *  4. Wi-Fi         → Ağ bağlantısı
 *  5. TimeManager   → NTP (Wi-Fi'a bağımlı, ama task içinde bekler)
 *  6. MQTT          → Broker (Wi-Fi'a bağımlı, task içinde bekler)
 *  7. UI            → Ekran (bağımsız, ama sistem bilgisini gösterir)
 *  8. RFID          → Kart okuma (queue üzerinden door_manager'a bağlanır)
 *  9. Door          → State machine (RFID queue'sunu tüketir)
 */
void app_main(void)
{
    ESP_LOGI(TAG, "============================================");
    ESP_LOGI(TAG, "  RFID Erisim Sistemi");
    ESP_LOGI(TAG, "============================================");

    // ------------------------------------------------------------------ //
    // 1. NVS Başlatma
    // ------------------------------------------------------------------ //
    init_nvs();

    // ------------------------------------------------------------------ //
    // 2. Watchdog
    // ------------------------------------------------------------------ //
    init_watchdog();

    // ------------------------------------------------------------------ //
    // 3. Merkezi Olay Grubu (EventGroup)
    //    TÜM task'lardan önce oluşturulmalıdır.
    // ------------------------------------------------------------------ //
    system_events_init();
    ESP_LOGI(TAG, "[1/7] Sistem olay grubu hazır.");

    // ------------------------------------------------------------------ //
    // 4. Wi-Fi Manager
    //    wifi_manager_init       → altyapıyı bir kez kurar
    //    wifi_manager_start_task → bağlanır, WIFI_CONNECTED_BIT set eder
    //    wifi_connect_task       → periyodik DNS kontrolü
    // ------------------------------------------------------------------ //
    wifi_manager_init();
    wifi_manager_start_task();
    ESP_LOGI(TAG, "[2/7] Wi-Fi Manager task'ları başlatıldı.");

    // ------------------------------------------------------------------ //
    // 5. Zaman Yöneticisi (NTP)
    //    Wi-Fi hazır olmadan kendi içinde bekler.
    // ------------------------------------------------------------------ //
    time_manager_start_task();
    ESP_LOGI(TAG, "[3/7] NTP Zaman Yöneticisi başlatıldı.");

    // ------------------------------------------------------------------ //
    // 6. MQTT Manager
    //    Wi-Fi bağlanana kadar kendi içinde bekler.
    // ------------------------------------------------------------------ //
    mqtt_manager_start_task();
    ESP_LOGI(TAG, "[4/7] MQTT Manager başlatıldı.");

    // ------------------------------------------------------------------ //
    // 7. UI Manager (SSD1306 OLED + LED)
    //    Bağımsız çalışır; sistem durumunu ekranda gösterir.
    // ------------------------------------------------------------------ //
    ui_manager_start_task();
    ESP_LOGI(TAG, "[5/7] UI Manager başlatıldı.");

    // ------------------------------------------------------------------ //
    // 8. RFID - Door Queue Oluşturma
    //    rfid_manager kart olaylarını bu queue'ya yazar.
    //    door_manager bu queue'dan okur ve state machine'i çalıştırır.
    // ------------------------------------------------------------------ //
    QueueHandle_t rfid_card_queue = xQueueCreate(RFID_QUEUE_SIZE, sizeof(rfid_card_event_t));
    if (rfid_card_queue == NULL) {
        ESP_LOGE(TAG, "KRITIK: RFID queue oluşturulamadı! Heap yetersiz.");
        esp_restart();
    }
    ESP_LOGI(TAG, "RFID-Door queue oluşturuldu (kapasite: %d).", RFID_QUEUE_SIZE);

    // ------------------------------------------------------------------ //
    // 9. RFID Manager
    //    Kart okuduğunda rfid_card_queue'ya yazar.
    // ------------------------------------------------------------------ //
    rfid_manager_start_task(rfid_card_queue);
    ESP_LOGI(TAG, "[6/7] RFID Manager başlatıldı.");

    // ------------------------------------------------------------------ //
    // 10. Door Manager (State Machine)
    //     Queue'dan kart olaylarını alır, MQTT'ye gönderir, LED'i yönetir.
    // ------------------------------------------------------------------ //
    door_manager_start_task(rfid_card_queue);
    ESP_LOGI(TAG, "[7/7] Door Manager State Machine başlatıldı.");

    // ------------------------------------------------------------------ //
    // 11. System Monitor
    // ------------------------------------------------------------------ //
    system_monitor_start_task();
    ESP_LOGI(TAG, "[8/8] System Monitor başlatıldı.");

    // ------------------------------------------------------------------ //
    // Sistem İzleme Döngüsü (app_main)
    //
    // app_main bir FreeRTOS task'ıdır; silinmemeli.
    // Burada sistem durumunu periyodik olarak loglarız.
    // ------------------------------------------------------------------ //
    ESP_LOGI(TAG, "Tüm bileşenler başlatıldı. Sistem izleme döngüsü başlıyor...");

    uint32_t monitor_cycle = 0;

    while (1) {
        // Her 30 saniyede bir sistem durumunu logla
        if (monitor_cycle % 30 == 0) {
            EventBits_t bits = xEventGroupGetBits(system_event_group);
            ESP_LOGI(TAG, "--- Sistem Durum Raporu (döngü: %lu) ---", (unsigned long)monitor_cycle);
            ESP_LOGI(TAG, "  WiFi     : %s", (bits & WIFI_CONNECTED_BIT)  ? "BAĞLI" : "KOPUK");
            ESP_LOGI(TAG, "  MQTT     : %s", (bits & MQTT_CONNECTED_BIT)  ? "BAĞLI" : "KOPUK");
            ESP_LOGI(TAG, "  NTP Sync : %s", (bits & TIME_SYNCED_BIT)     ? "TAMAM" : "BEKLIYOR");
            ESP_LOGI(TAG, "  Sistem   : %s", (bits & SYSTEM_READY_BIT)    ? "HAZIR" : "HAZIR DEĞİL");
            ESP_LOGI(TAG, "  SM Durum : %d", (int)door_manager_get_state());
            log_heap_info();
        }

        monitor_cycle++;
        vTaskDelay(pdMS_TO_TICKS(1000)); // 1 saniyede bir
    }
}