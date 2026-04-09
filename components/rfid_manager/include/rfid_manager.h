#ifndef RFID_MANAGER_H
#define RFID_MANAGER_H

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <stdbool.h>
#include <stdint.h>

/**
 * @file rfid_manager.h
 * @brief MFRC522 RFID kart okuyucu yönetimi
 *
 * Bağlantı şeması (SPI):
 *   RC522 SDA  → GPIO 5  (CS)
 *   RC522 SCK  → GPIO 18 (SPI CLK)
 *   RC522 MOSI → GPIO 23 (SPI MOSI)
 *   RC522 MISO → GPIO 19 (SPI MISO)
 *   RC522 RST  → GPIO 4
 *   RC522 3.3V → 3.3V
 *   RC522 GND  → GND
 *
 * Özellikler:
 *   - Debounce: Aynı kart 2-3 saniye içinde tekrar okunursa ignore edilir.
 *   - UID string: "A1B2C3D4" formatında (hex, büyük harf)
 *   - Queue üzerinden rfid_task → mqtt_task veri aktarımı
 */

// ---------------------------------------------------------------------------
// Pin Tanımlamaları
// ---------------------------------------------------------------------------
#define RFID_SPI_HOST SPI2_HOST
#define RFID_PIN_CS 5
#define RFID_PIN_SCK 18
#define RFID_PIN_MOSI 23
#define RFID_PIN_MISO 19
#define RFID_PIN_RST 4
#define RFID_SPI_FREQ_HZ (1 * 1000 * 1000) ///< 1 MHz, RC522 max 10MHz

// ---------------------------------------------------------------------------
// Yapılandırma
// ---------------------------------------------------------------------------

/** Aynı kartın tekrar okunmaması için minimum süre (ms) */
#define RFID_DEBOUNCE_MS 500

/** Kart UID maksimum byte uzunluğu (MIFARE: 4 veya 7) */
#define RFID_UID_MAX_BYTES 7

/** UID string maksimum uzunluğu (7 byte × 2 hex char + null) */
#define RFID_UID_STR_LEN 16

// ---------------------------------------------------------------------------
// Veri Tipleri
// ---------------------------------------------------------------------------

/**
 * @brief RFID kart okuma sonucu (queue'dan geçen mesaj)
 */
typedef struct {
  char uid_str[RFID_UID_STR_LEN]; ///< "A1B2C3D4" formatında UID
  uint8_t uid_len;                ///< UID byte sayısı
  int64_t read_time_ms;           ///< esp_timer_get_time() / 1000 (ms)
  int direction;                  ///< 0: Giriş, 1: Çıkış
} rfid_card_event_t;

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief RFID Manager task'ını başlatır.
 *
 * @param card_queue  Kart olaylarının yazılacağı FreeRTOS queue handle'ı.
 *                    Queue item tipi rfid_card_event_t olmalıdır.
 */
void rfid_manager_start_task(QueueHandle_t card_queue);

#endif // RFID_MANAGER_H