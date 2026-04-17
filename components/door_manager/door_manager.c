#include <stdbool.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "config_manager.h"
#include "door_manager.h"
#include "mqtt_manager.h"
#include "system_events.h"
#include "system_monitor.h"
#include "time_manager.h"
#include "ui_manager.h"

static const char *TAG = "DOOR_MANAGER";

// ---------------------------------------------------------------------------
// Modül özel durum
// ---------------------------------------------------------------------------
static volatile door_state_t s_current_state = DOOR_STATE_IDLE;

// ---------------------------------------------------------------------------
// LED Kontrol
// ---------------------------------------------------------------------------

static void door_hardware_init(void)
{
// --- Röle ve LED GPIO Yapılandırması ---

    // 1. Standart LED Yapılandırması (Push-Pull)
    gpio_config_t led_conf = {
        .pin_bit_mask = (1ULL << DOOR_LED_RED_GPIO) |
                        (1ULL << DOOR_LED_GREEN_GPIO)|
                        (1ULL << DOOR_RELAY_GPIO),
        .mode         = GPIO_MODE_OUTPUT,            // LED'ler için normal çıkış
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&led_conf);

    // --- Başlangıç Seviyeleri ---

    // LED'ler normal çalışır: 1 = yanar, 0 = söner (Common Cathode ise)
    gpio_set_level(DOOR_LED_RED_GPIO,   1); 
    gpio_set_level(DOOR_LED_GREEN_GPIO, 0);


    // röle açmak için 1, kapatmak için 0 ( 2n2222 transistör ile )
    gpio_set_level(DOOR_RELAY_GPIO, 0);
}

static inline void led_set(bool red, bool green)
{
    gpio_set_level(DOOR_LED_RED_GPIO,   red   ? 1 : 0);
    gpio_set_level(DOOR_LED_GREEN_GPIO, green ? 1 : 0);
}

static void led_blink_once(bool red, bool green, uint32_t duration_ms)
{
    led_set(red, green);
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
    led_set(false, false);
    vTaskDelay(pdMS_TO_TICKS(100));
}

// ---------------------------------------------------------------------------
// State Machine Yardımcıları
// ---------------------------------------------------------------------------

static const char *state_name(door_state_t state)
{
    switch (state) {
        case DOOR_STATE_IDLE:           return "IDLE";
        case DOOR_STATE_CARD_READ:      return "CARD_READ";
        case DOOR_STATE_MQTT_PUBLISH:   return "MQTT_PUBLISH";
        case DOOR_STATE_WAIT_RESPONSE:  return "WAIT_RESPONSE";
        case DOOR_STATE_ACCESS_GRANTED: return "ACCESS_GRANTED";
        case DOOR_STATE_ACCESS_DENIED:  return "ACCESS_DENIED";
        case DOOR_STATE_DOOR_OPEN:      return "DOOR_OPEN";
        case DOOR_STATE_ERROR:          return "ERROR";
        default:                        return "UNKNOWN";
    }
}

static void transition_to(door_state_t new_state)
{
    if (s_current_state != new_state) {
        ESP_LOGI(TAG, "State: %s → %s",
                 state_name(s_current_state), state_name(new_state));
        s_current_state = new_state;
    }
}

// ---------------------------------------------------------------------------
// Task: Kapı Yöneticisi (State Machine)
// ---------------------------------------------------------------------------

static void door_task(void *pvParameters)
{
    QueueHandle_t card_queue = (QueueHandle_t)pvParameters;

    ESP_LOGI(TAG, "Door Manager Task başlatıldı.");
    door_hardware_init();

    rfid_card_event_t current_card      = {0};
    uint8_t           retry_count       = 0;
    int64_t           state_enter_ms    = 0;

    while (1) {
        // Task'ın yaşadığını sistem monitörüne bildir
        system_monitor_update(MONITOR_TASK_DOOR);

        // ---------------------------------------------------------------- //
        // Sistem henüz tam hazır değilse IDLE'da bekle
        // ---------------------------------------------------------------- //
        if (!(system_events_get() & SYSTEM_READY_BIT)) {
            if (s_current_state != DOOR_STATE_IDLE) {
                ui_manager_set_state(DOOR_STATE_IDLE);
                transition_to(DOOR_STATE_IDLE);
            }
            led_blink_once(true, false, 100); // Hazır değilken kırmızı yanıp söner
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        switch (s_current_state) {

        // ============================================================ //
        case DOOR_STATE_IDLE:
            led_set(false, false);
            ui_manager_set_card_id("---");

            if (xQueueReceive(card_queue, &current_card, pdMS_TO_TICKS(100)) == pdPASS) {
                retry_count = 0;
                transition_to(DOOR_STATE_CARD_READ);
            }
            break;

        // ============================================================ //
        case DOOR_STATE_CARD_READ:
            ESP_LOGI(TAG, "Kart işleniyor: %s", current_card.uid_str);
            ui_manager_set_card_id(current_card.uid_str);
            led_set(true, false);    
            ui_manager_set_state(DOOR_STATE_CARD_READ);
            transition_to(DOOR_STATE_MQTT_PUBLISH);
            break;

        // ============================================================ //
        case DOOR_STATE_MQTT_PUBLISH:
            {
                time_t ts = time_manager_get_timestamp();

                // door_id ve direction config_manager'dan mqtt_manager içinde alınır
                bool ok = mqtt_manager_publish_access_request(current_card.uid_str, ts);

                if (ok) {
                    state_enter_ms = esp_timer_get_time() / 1000LL;
                    ui_manager_set_state(DOOR_STATE_WAIT_RESPONSE);
                    transition_to(DOOR_STATE_WAIT_RESPONSE);
                } else {
                    ESP_LOGE(TAG, "MQTT publish başarısız! Erişim reddedildi.");
                    ui_manager_set_state(DOOR_STATE_ACCESS_DENIED);
                    transition_to(DOOR_STATE_ACCESS_DENIED);
                }
            }
            break;

        // ============================================================ //
        case DOOR_STATE_WAIT_RESPONSE:
            {
                
                // Yanıt beklerken ağ koparsa körü körüne timeout bekleme, anında iptal et!
                if (!(system_events_get() & MQTT_CONNECTED_BIT)) {
                    ESP_LOGE(TAG, "Bekleme sırasında MQTT bağlantısı koptu! İşlem iptal ediliyor.");
                    ui_manager_set_state(DOOR_STATE_ACCESS_DENIED);
                    transition_to(DOOR_STATE_ACCESS_DENIED);
                    break;
                }

                
                led_set(true, false);    

                mqtt_access_response_t resp;
                if (mqtt_manager_get_response(&resp)) {
                    // card_id eşleşmesini kontrol et
                    if (strcmp(resp.card_id, current_card.uid_str) == 0) {
                        if (resp.access_granted) {
                            ui_manager_set_state(DOOR_STATE_ACCESS_GRANTED);
                            transition_to(DOOR_STATE_ACCESS_GRANTED);
                        } else {
                            ui_manager_set_state(DOOR_STATE_ACCESS_DENIED);
                            transition_to(DOOR_STATE_ACCESS_DENIED);
                        }
                    } else {
                        ESP_LOGW(TAG, "Yanıt kart ID uyuşmadı: beklenen=%s, gelen=%s",
                                 current_card.uid_str, resp.card_id);
                    }
                    break;
                }

                // Timeout kontrolü
                int64_t elapsed = (esp_timer_get_time() / 1000LL) - state_enter_ms;
                if (elapsed >= DOOR_MQTT_RESPONSE_TIMEOUT_MS) {
                    retry_count++;
                    ESP_LOGW(TAG, "MQTT yanıt zaman aşımı (%d/%d)",
                             retry_count, DOOR_MQTT_MAX_RETRY);

                    if (retry_count <= DOOR_MQTT_MAX_RETRY) {
                        ESP_LOGI(TAG, "Yeniden publish yapılıyor...");
                        transition_to(DOOR_STATE_MQTT_PUBLISH);
                    } else {
                        ESP_LOGE(TAG, "Maksimum retry aşıldı. Erişim reddedildi.");
                        ui_manager_set_state(DOOR_STATE_ACCESS_DENIED);
                        transition_to(DOOR_STATE_ACCESS_DENIED);
                        
                        // DİKKAT: system_events_clear(MQTT_CONNECTED_BIT); BURADAN SİLİNDİ!
                        // Kapı yöneticisi ağ bayraklarıyla oynamamalıdır.
                    }
                }
            }
            break;

        // ============================================================ //
        case DOOR_STATE_ACCESS_GRANTED:
            ESP_LOGI(TAG, "ERİŞİM ONAYLANDI: %s", current_card.uid_str);
            led_set(false, true);    // Yeşil
            gpio_set_level(DOOR_RELAY_GPIO, DOOR_RELAY_ACTIVE_LEVEL); // röle aktif (kilit açılır)
            system_events_set(DOOR_OPEN_BIT);
            state_enter_ms = esp_timer_get_time() / 1000LL;
            ui_manager_set_state(DOOR_STATE_DOOR_OPEN);
            transition_to(DOOR_STATE_DOOR_OPEN);
            break;

        // ============================================================ //
        case DOOR_STATE_DOOR_OPEN:
            {
                int64_t elapsed = (esp_timer_get_time() / 1000LL) - state_enter_ms;
                if (elapsed >= DOOR_OPEN_DURATION_MS) {
                    ESP_LOGI(TAG, "Kapı süresi doldu. Kilit kapanıyor.");
                    gpio_set_level(DOOR_RELAY_GPIO, DOOR_RELAY_IDLE_LEVEL); // röle pasif (kilit kapanır)
                    system_events_clear(DOOR_OPEN_BIT);
                    vTaskDelay(pdMS_TO_TICKS(100));
                    xQueueReset(card_queue);    // Kapı açıkken okunan kartları temizle
                    ui_manager_set_state(DOOR_STATE_IDLE);
                    transition_to(DOOR_STATE_IDLE);
                }
                // Süre dolana kadar yeşil LED açık kalır
            }
            break;

        // ============================================================ //
        case DOOR_STATE_ACCESS_DENIED:
            ESP_LOGW(TAG, "ERİŞİM REDDEDİLDİ: %s", current_card.uid_str);
            led_set(true, false);    // Kırmızı
            gpio_set_level(DOOR_RELAY_GPIO, DOOR_RELAY_IDLE_LEVEL); // röle pasif (kilit kapanır)
            vTaskDelay(pdMS_TO_TICKS(1000));
            vTaskDelay(pdMS_TO_TICKS(100));
            xQueueReset(card_queue);
            ui_manager_set_state(DOOR_STATE_IDLE);
            transition_to(DOOR_STATE_IDLE);
            break;

        // ============================================================ //
        case DOOR_STATE_ERROR:
            ESP_LOGE(TAG, "Hata durumu! Sıfırlanıyor...");
            led_blink_once(true, false, 200);
            vTaskDelay(pdMS_TO_TICKS(2000));
            xQueueReset(card_queue);
            ui_manager_set_state(DOOR_STATE_IDLE);
            transition_to(DOOR_STATE_IDLE);
            break;

        default:
            transition_to(DOOR_STATE_IDLE);
            break;
        }

        vTaskDelay(pdMS_TO_TICKS(DOOR_SM_LOOP_DELAY_MS));
    }
}

// ---------------------------------------------------------------------------
// Dışa Açık API
// ---------------------------------------------------------------------------

void door_manager_start_task(QueueHandle_t card_queue)
{
    BaseType_t ret = xTaskCreate(door_task, "door_task", 4096,
                                 (void *)card_queue, 4, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "door_task oluşturulamadı!");
    }
}

door_state_t door_manager_get_state(void)
{
    return s_current_state;
}