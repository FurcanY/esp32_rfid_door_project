#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include <esp_timer.h>
#include "esp_system.h"
#include "system_monitor.h"

static const char *TAG = "SYSTEM_MONITOR";

// Görevlerin son guncellenme zamanlari (ms cinsinden)
static int64_t s_task_timestamps[MONITOR_TASK_COUNT] = {0};

// Hangi gorevin ismini loglayalim (kullanici dostu)
static const char* s_task_names[MONITOR_TASK_COUNT] = {
    "RFID_TASK",
    "DOOR_TASK",
    "UI_TASK"
};

// Eger bir gorevden bu kadar sure haber gelmezse sistem resetlenir (15 saniye)
#define MONITOR_TIMEOUT_MS 15000

void system_monitor_update(monitor_task_id_t task_id) {
    if (task_id < MONITOR_TASK_COUNT) {
        s_task_timestamps[task_id] = esp_timer_get_time() / 1000LL;
    }
}

static void system_monitor_task(void *pvParam) {
    ESP_LOGI(TAG, "Watchdog/System Monitor Task baslatildi.");

    // Ilk boot'ta dogrudan kilitlenmis dememek icin degiskenlere baslangic zamani verelim
    int64_t start_time = esp_timer_get_time() / 1000LL;
    for (int i = 0; i < MONITOR_TASK_COUNT; i++) {
        s_task_timestamps[i] = start_time;
    }

    while (1) {
        // Kontrol sıklığı: 5 saniyede bir
        vTaskDelay(pdMS_TO_TICKS(5000));
        
        int64_t now = esp_timer_get_time() / 1000LL;
        
        for (int i = 0; i < MONITOR_TASK_COUNT; i++) {
            if (now - s_task_timestamps[i] > MONITOR_TIMEOUT_MS) {
                ESP_LOGE(TAG, "CRITICAL: %s yanit vermiyor! (%lld ms gecti). Sistem yeniden baslatiliyor...", 
                         s_task_names[i], now - s_task_timestamps[i]);
                         
                // Log okunabilsin diye kisa bir sure bekle
                vTaskDelay(pdMS_TO_TICKS(500));
                
                // Cihazi yeniden baslat (Kritik Hata Yonetimi)
                esp_restart();
            }
        }
    }
}

void system_monitor_start_task(void) {
    BaseType_t ret = xTaskCreate(system_monitor_task, "sys_monitor", 2048, NULL, 6, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "System Monitor olusturulamadi!");
    }
}
