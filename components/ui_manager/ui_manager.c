#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "esp_log.h"

#include "ui_manager.h"
#include "door_manager.h"
#include "time_manager.h"
#include "system_events.h"
#include "system_monitor.h"

// SSD1306 yalnızca OLED flag aktifse derlenir
#if CONFIG_ENABLE_OLED
#include "ssd1306.h"
#endif

static const char *TAG = "UI_MANAGER";

// ---------------------------------------------------------------------------
// Modül özel durum
// ---------------------------------------------------------------------------
#if CONFIG_ENABLE_OLED
static SSD1306_t         s_oled;
#endif
static SemaphoreHandle_t s_ui_mutex      = NULL;
static door_state_t      s_display_state = DOOR_STATE_IDLE;
static char              s_card_id[16]   = {0};

// ---------------------------------------------------------------------------
// Debug Ekran Güncelleme  (yalnızca OLED aktifse derlenir)
// ---------------------------------------------------------------------------

#if CONFIG_ENABLE_OLED
/**
 * @brief 128×64 OLED debug ekranını günceller (8 satır × 16 karakter).
 *
 * Satır düzeni:
 *   0: "=== DEBUG ===="
 *   1: "WiFi: BAGLI" / "WiFi: KOPUK"
 *   2: "MQTT: BAGLI" / "MQTT: KOPUK"
 *   3: "Saat: HH:MM:SS"
 *   4: "----------------"
 *   5: "Kart: AABBCCDD" / "Kart: ---"
 *   6: Durum mesajı (state machine)
 *   7: Erişim sonucu
 */
static void oled_update_display(void)
{
    char line[24];

    EventBits_t bits      = system_events_get();
    bool wifi_ok          = (bits & WIFI_CONNECTED_BIT) != 0;
    bool mqtt_ok          = (bits & MQTT_CONNECTED_BIT) != 0;
    bool system_ready     = (bits & SYSTEM_READY_BIT)   != 0;

    ssd1306_clear_screen(&s_oled, false);

    // Satır 0: Başlık
    ssd1306_display_text(&s_oled, 0, "=== DEBUG =====", 15, true);

    // Satır 1: WiFi
    snprintf(line, sizeof(line), "WiFi: %s", wifi_ok ? "BAGLI" : "KOPUK");
    ssd1306_display_text(&s_oled, 1, line, strlen(line), false);

    // Satır 2: MQTT
    snprintf(line, sizeof(line), "MQTT: %s", mqtt_ok ? "BAGLI" : "KOPUK");
    ssd1306_display_text(&s_oled, 2, line, strlen(line), false);

    // Satır 3: Saat
    char time_str[10] = "--:--:--";
    time_manager_get_timestring(time_str, sizeof(time_str));
    snprintf(line, sizeof(line), "Saat: %s", time_str);
    ssd1306_display_text(&s_oled, 3, line, strlen(line), false);

    // Satır 4: Ayırıcı
    ssd1306_display_text(&s_oled, 4, "----------------", 16, false);

    // Satır 5: Kart ID
    if (s_card_id[0] != '\0') {
        snprintf(line, sizeof(line), "Kart:%s", s_card_id);
    } else {
        snprintf(line, sizeof(line), "Kart: ---");
    }
    ssd1306_display_text(&s_oled, 5, line, strlen(line), false);

    // Satır 6-7: State machine
    switch (s_display_state) {
        case DOOR_STATE_IDLE:
            if (!system_ready) {
                ssd1306_display_text(&s_oled, 6, "!! BAGLANTI !!", 14, false);
                ssd1306_display_text(&s_oled, 7, " Bekleniyor...", 14, true);
            } else {
                ssd1306_display_text(&s_oled, 6, "Durum: BEKLEME", 14, false);
                ssd1306_display_text(&s_oled, 7, "Kart okutun...", 14, false);
            }
            break;

        case DOOR_STATE_CARD_READ:
        case DOOR_STATE_MQTT_PUBLISH:
            ssd1306_display_text(&s_oled, 6, "Durum: OKUNDU",  13, false);
            ssd1306_display_text(&s_oled, 7, "MQTT gonder...", 14, false);
            break;

        case DOOR_STATE_WAIT_RESPONSE:
            ssd1306_display_text(&s_oled, 6, "Durum: BEKLE",   12, false);
            ssd1306_display_text(&s_oled, 7, "Yanit bekleniyor", 16, false);
            break;

        case DOOR_STATE_ACCESS_GRANTED:
        case DOOR_STATE_DOOR_OPEN:
            ssd1306_display_text(&s_oled, 6, ">> IZIN VERILDI", 15, false);
            ssd1306_display_text(&s_oled, 7, ">> KAPI ACIK <<", 15, true);
            break;

        case DOOR_STATE_ACCESS_DENIED:
            ssd1306_display_text(&s_oled, 6, "XX IZIN YOK! XX", 15, false);
            ssd1306_display_text(&s_oled, 7, "Izinsiz Kart    ", 16, true);
            break;

        case DOOR_STATE_ERROR:
            ssd1306_display_text(&s_oled, 6, "!! HATA !!",   10, false);
            ssd1306_display_text(&s_oled, 7, "Sistem hatasi", 13, true);
            break;

        default:
            ssd1306_display_text(&s_oled, 6, "...", 3, false);
            ssd1306_display_text(&s_oled, 7, "",    0, false);
            break;
    }
}
#endif /* CONFIG_ENABLE_OLED */


// ---------------------------------------------------------------------------
// Task: UI Yöneticisi
// ---------------------------------------------------------------------------

static void ui_task(void *pvParameters)
{
    ESP_LOGI(TAG, "UI Task baslatildi.");

#if CONFIG_ENABLE_OLED
    // I2C ve OLED başlat
    i2c_master_init(&s_oled, UI_I2C_SDA_PIN, UI_I2C_SCL_PIN, -1);
    ssd1306_init(&s_oled, 128, 64);
    ssd1306_contrast(&s_oled, 0xFF);
    ESP_LOGI(TAG, "SSD1306 OLED baslatildi (SDA:%d, SCL:%d)",
             UI_I2C_SDA_PIN, UI_I2C_SCL_PIN);

    // Hoş geldiniz ekranı
    ssd1306_clear_screen(&s_oled, false);
    ssd1306_display_text(&s_oled, 2, "  RFID Erisim",   13, false);
    ssd1306_display_text(&s_oled, 3, "    Sistemi",      11, false);
    ssd1306_display_text(&s_oled, 5, " Baslatiliyor..",  15, false);
    vTaskDelay(pdMS_TO_TICKS(2000));
#else
    ESP_LOGW(TAG, "OLED devre disi (CONFIG_ENABLE_OLED=n). Sadece durum takibi yapilacak.");
#endif /* CONFIG_ENABLE_OLED */

    static char          s_last_card_id[16] = {0};
    static door_state_t  s_last_state       = DOOR_STATE_IDLE;
    static EventBits_t   s_last_bits        = 0;
    static int           s_last_sec         = -1;

    while (1) {
        system_monitor_update(MONITOR_TASK_UI);

        EventBits_t current_bits = system_events_get() &
                                   (WIFI_CONNECTED_BIT |
                                    MQTT_CONNECTED_BIT |
                                    SYSTEM_READY_BIT);

        time_t now = time_manager_get_timestamp();
        struct tm timeinfo;
        int current_sec = -1;
        if (now != (time_t)-1) {
            localtime_r(&now, &timeinfo);
            current_sec = timeinfo.tm_sec;
        }

        bool dirty = false;
        (void)dirty; /* OLED kapalıysa kullanılmaz — uyarıyı bastırır */

        if (s_ui_mutex &&
            xSemaphoreTake(s_ui_mutex, pdMS_TO_TICKS(50)) == pdPASS) {

            if (current_bits != s_last_bits        ||
                current_sec  != s_last_sec         ||
                s_display_state != s_last_state    ||
                strcmp(s_card_id, s_last_card_id) != 0) {

                dirty           = true;
                s_last_bits     = current_bits;
                s_last_sec      = current_sec;
                s_last_state    = s_display_state;
                strncpy(s_last_card_id, s_card_id, sizeof(s_last_card_id) - 1);
            }

#if CONFIG_ENABLE_OLED
            if (dirty) {
                oled_update_display();
            }
#endif
            xSemaphoreGive(s_ui_mutex);
        }

        vTaskDelay(pdMS_TO_TICKS(500)); // Max 2 Hz yenileme
    }
}


// ---------------------------------------------------------------------------
// Dışa Açık API
// ---------------------------------------------------------------------------

void ui_manager_start_task(void)
{
    s_ui_mutex = xSemaphoreCreateMutex();

    BaseType_t ret = xTaskCreate(ui_task, "ui_task", 3072, NULL, 3, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "ui_task olusturulamadi!");
    }
}

void ui_manager_set_state(door_state_t state)
{
    if (s_ui_mutex && xSemaphoreTake(s_ui_mutex, portMAX_DELAY) == pdPASS) {
        s_display_state = state;
        xSemaphoreGive(s_ui_mutex);
    }
}

void ui_manager_set_card_id(const char *card_id)
{
    if (!card_id) return;
    if (s_ui_mutex && xSemaphoreTake(s_ui_mutex, portMAX_DELAY) == pdPASS) {
        strncpy(s_card_id, card_id, sizeof(s_card_id) - 1);
        s_card_id[sizeof(s_card_id) - 1] = '\0';
        xSemaphoreGive(s_ui_mutex);
    }
}