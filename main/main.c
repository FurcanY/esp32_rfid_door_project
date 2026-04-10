#include <stdio.h>

#include "esp_log.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "config_manager.h"
#include "door_manager.h"
#include "mqtt_manager.h"
#include "rfid_manager.h"
#include "system_events.h"
#include "system_monitor.h"
#include "time_manager.h"
#include "ui_manager.h"
#include "wifi_manager.h"

static const char *TAG = "MAIN";

#define WDT_TIMEOUT_SEC 30
#define RFID_QUEUE_SIZE 5

// ---------------------------------------------------------------------------
// Yardımcı Fonksiyonlar
// ---------------------------------------------------------------------------

static void init_nvs(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS geçersiz, siliniyor...");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    ESP_LOGI(TAG, "NVS başlatıldı.");
}

static void init_watchdog(void)
{
#if CONFIG_ESP_TASK_WDT
    esp_task_wdt_config_t wdt_cfg = {
        .timeout_ms     = WDT_TIMEOUT_SEC * 1000,
        .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,
        .trigger_panic  = true,
    };
    ESP_ERROR_CHECK(esp_task_wdt_reconfigure(&wdt_cfg));
    ESP_LOGI(TAG, "Watchdog başlatıldı (%d sn).", WDT_TIMEOUT_SEC);
#endif
}

static void log_heap_info(void)
{
    ESP_LOGI(TAG, "Heap free=%lu, min_free=%lu byte",
             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
}

// ---------------------------------------------------------------------------
// Ana Uygulama
// ---------------------------------------------------------------------------

/**
 * Başlatma sırası (sıra kritik):
 *
 *  1. NVS              → Tüm bileşenler NVS'e bağımlıdır
 *  2. Watchdog         → Erken koruma
 *  3. system_events    → EventGroup herkesten önce var olmalı
 *  4. wifi_manager     → Ağ bağlantısı
 *  5. time_manager     → NTP (Wi-Fi'a bağımlı, task içinde bekler)
 *  6. mqtt_manager     → MQTT istemci (Wi-Fi'a bağımlı, task içinde bekler)
 *  7. config_manager   → Handshake (MQTT'ye bağımlı, task içinde bekler)
 *                         → Tamamlanınca CONFIG_READY_BIT set eder
 *                         → mqtt_manager_subscribe_door_response() çağrılır
 *  8. ui_manager       → OLED ekran (bağımsız)
 *  9. rfid_manager     → Kart okuma
 * 10. door_manager     → State machine
 * 11. system_monitor   → Task sağlık izleme
 */
void app_main(void)
{
    ESP_LOGI(TAG, "=========================================");
    ESP_LOGI(TAG, "  RFID Merkezi Erisim Sistemi");
    ESP_LOGI(TAG, "=========================================");

    // 1. NVS
    init_nvs();

    // 2. Watchdog
    init_watchdog();

    // 3. Merkezi EventGroup — HERKESTen ÖNCE
    system_events_init();
    ESP_LOGI(TAG, "[1] EventGroup hazır.");

    // 4. Wi-Fi
    wifi_manager_init();
    wifi_manager_start_task();
    ESP_LOGI(TAG, "[2] Wi-Fi Manager başlatıldı.");

    // 5. NTP
    time_manager_start_task();
    ESP_LOGI(TAG, "[3] Time Manager başlatıldı.");

    // 6. MQTT
    mqtt_manager_start_task();
    ESP_LOGI(TAG, "[4] MQTT Manager başlatıldı.");

    // 7. Config (Handshake)
    //    Handshake tamamlanınca door_id'yi mqtt_manager'a bildirir.
    //    Bu işlem config_task içinde asenkron yapılır.
    config_manager_start_task();
    ESP_LOGI(TAG, "[5] Config Manager (Handshake) başlatıldı.");

    // 8. UI
    ui_manager_start_task();
    ESP_LOGI(TAG, "[6] UI Manager başlatıldı.");

    // 9-10. RFID Queue + RFID + Door Manager
    QueueHandle_t rfid_queue = xQueueCreate(RFID_QUEUE_SIZE,
                                            sizeof(rfid_card_event_t));
    if (!rfid_queue) {
        ESP_LOGE(TAG, "KRITIK: RFID queue oluşturulamadı!");
        esp_restart();
    }

    rfid_manager_start_task(rfid_queue);
    ESP_LOGI(TAG, "[7] RFID Manager başlatıldı.");

    door_manager_start_task(rfid_queue);
    ESP_LOGI(TAG, "[8] Door Manager başlatıldı.");

    // 11. System Monitor
    system_monitor_start_task();
    ESP_LOGI(TAG, "[9] System Monitor başlatıldı.");

    // ------------------------------------------------------------------ //
    // Handshake tamamlanınca door response topic'ini subscribe et.
    // Bu blok CONFIG_READY_BIT bitini bekler; bloke olur, CPU yemez.
    // ------------------------------------------------------------------ //
    ESP_LOGI(TAG, "Handshake tamamlanması bekleniyor...");
    xEventGroupWaitBits(system_event_group, CONFIG_READY_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);

    char door_id[CONFIG_DOOR_ID_MAX_LEN];
    if (config_manager_get_door_id(door_id, sizeof(door_id))) {
        mqtt_manager_subscribe_door_response(door_id);
        ESP_LOGI(TAG, "Door response topic subscribe edildi: door_id=%s", door_id);
    }

    // ------------------------------------------------------------------ //
    // İzleme Döngüsü
    // ------------------------------------------------------------------ //
    ESP_LOGI(TAG, "Sistem tam çalışır durumda. İzleme başlıyor...");
    uint32_t cycle = 0;

    while (1) {
        if (cycle % 30 == 0) {
            EventBits_t bits = system_events_get();
            ESP_LOGI(TAG, "--- Durum Raporu (döngü: %lu) ---", (unsigned long)cycle);
            ESP_LOGI(TAG, "  WiFi     : %s", (bits & WIFI_CONNECTED_BIT) ? "BAĞLI"  : "KOPUK");
            ESP_LOGI(TAG, "  MQTT     : %s", (bits & MQTT_CONNECTED_BIT) ? "BAĞLI"  : "KOPUK");
            ESP_LOGI(TAG, "  NTP      : %s", (bits & TIME_SYNCED_BIT)    ? "TAMAM"  : "BEKLIYOR");
            ESP_LOGI(TAG, "  Config   : %s", (bits & CONFIG_READY_BIT)   ? "HAZIR"  : "HANDSHAKE BEKLIYOR");
            ESP_LOGI(TAG, "  Sistem   : %s", (bits & SYSTEM_READY_BIT)   ? "HAZIR"  : "HAZIR DEĞİL");
            ESP_LOGI(TAG, "  door_id  : %s", door_id);
            ESP_LOGI(TAG, "  direction: %d", config_manager_get_direction());
            ESP_LOGI(TAG, "  SM Durum : %s", door_id); // door_manager_get_state() string'i burada
            log_heap_info();
        }
        cycle++;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}