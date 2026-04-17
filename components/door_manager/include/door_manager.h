#ifndef DOOR_MANAGER_H
#define DOOR_MANAGER_H

#include <stdbool.h>
#include "rfid_manager.h"

/**
 * @file door_manager.h
 * @brief State machine ile RFID kart işleme ve kapı kontrol yönetimi
 *
 * State Machine:
 *
 *   IDLE ──kart okundu──► CARD_READ
 *     ▲                       │
 *     │                   MQTT_PUBLISH
 *     │                       │
 *     │               WAIT_RESPONSE (3sn timeout)
 *     │                    ├── yanıt geldi
 *     │                    │     ├── granted → ACCESS_GRANTED → DOOR_OPEN
 *     │                    │     └── denied  → ACCESS_DENIED
 *     │                    └── timeout (max 2 retry) → ACCESS_DENIED
 *     │
 *     └───────────────────────────────────────────────────────── IDLE
 *
 * LED Davranışı:
 *   - ACCESS_GRANTED → Yeşil 2 saniye
 *   - ACCESS_DENIED  → Kırmızı 2 saniye
 *   - IDLE           → Kırmızı sürekli
 *   - WAIT_RESPONSE  → Her iki LED yanıp söner (bekleme göstergesi)
 *
 * Kapı Simülasyonu:
 *   - DOOR_OPEN → DOOR_OPEN_BIT set edilir, 2 saniye sonra temizlenir.
 */

// ---------------------------------------------------------------------------
// Pin Tanımlamaları
// ---------------------------------------------------------------------------
#define DOOR_LED_RED_GPIO    25   ///< Kırmızı LED GPIO pini
#define DOOR_LED_GREEN_GPIO  26   ///< Yeşil LED GPIO pini

// Röle pini
#define DOOR_RELAY_GPIO      27

// Röle lojik seviyesi — modüle göre ayarla
/*
    1) Erişimi olan kart okutulunca GPIO üzerinden 1 verilir. 
    Transistör üzerinden GND geçer ve Röle tetiklenir
    2) Erişimi olmayan kart okutulunca GPIO üzerinden 0 verilir. 
    Transistör üzerinden GND geçmez ve transistör kesim modunda olduğundan röle tetiklenmez.

    Dikkat: Normal bağlantıda röle aktif yüksektir. Normal kullanımda ESP32 ile voltaj aralığı sorunundan çalıştıramadım.

*/
#define DOOR_RELAY_ACTIVE_LEVEL   1   // Aktif-düşük için 0, aktif-yüksek için 1
#define DOOR_RELAY_IDLE_LEVEL     0

// ---------------------------------------------------------------------------
// Yapılandırma
// ---------------------------------------------------------------------------

/** MQTT yanıtı için bekleme süresi (ms) */
#define DOOR_MQTT_RESPONSE_TIMEOUT_MS    1500

/** Maksimum MQTT yeniden deneme sayısı */
#define DOOR_MQTT_MAX_RETRY              4

/** Kapı açık kalma süresi (ms) */
#define DOOR_OPEN_DURATION_MS            2000

/** State machine döngü gecikme süresi (ms) */
#define DOOR_SM_LOOP_DELAY_MS            50

// ---------------------------------------------------------------------------
// State Machine Durumları
// ---------------------------------------------------------------------------
typedef enum {
    DOOR_STATE_IDLE           = 0,  ///< Sistem bekleme modunda
    DOOR_STATE_CARD_READ,           ///< Kart okundu, işlenecek
    DOOR_STATE_MQTT_PUBLISH,        ///< MQTT'ye istek gönderildi
    DOOR_STATE_WAIT_RESPONSE,       ///< Yanıt bekleniyor
    DOOR_STATE_ACCESS_GRANTED,      ///< Erişim onaylandı
    DOOR_STATE_ACCESS_DENIED,       ///< Erişim reddedildi
    DOOR_STATE_DOOR_OPEN,           ///< Kapı açık simülasyonu
    DOOR_STATE_ERROR,               ///< Hata durumu
} door_state_t;

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief Door Manager task'ını başlatır.
 *
 * @param card_queue  rfid_manager'dan kart olaylarını alan queue.
 *                    Item tipi rfid_card_event_t olmalıdır.
 */
void door_manager_start_task(QueueHandle_t card_queue);

/**
 * @brief Mevcut state machine durumunu döner (UI veya loglama için).
 */
door_state_t door_manager_get_state(void);

#endif // DOOR_MANAGER_H