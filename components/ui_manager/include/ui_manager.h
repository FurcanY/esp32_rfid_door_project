#ifndef UI_MANAGER_H
#define UI_MANAGER_H

/**
 * @file ui_manager.h
 * @brief SSD1306 OLED ekran yönetimi (I2C)

 * Bağlantı (I2C):
 *   SSD1306 SDA → GPIO 21
 *   SSD1306 SCL → GPIO 22
 *   SSD1306 VCC → 3.3V
 *   SSD1306 GND → GND
 *
 * Kütüphane: esp-idf-ssd1306 (bileşen olarak eklenmeli)
 * Alternatif: u8g2 kütüphanesi ile de kullanılabilir.
 */

#include "door_manager.h"

// ---------------------------------------------------------------------------
// Yapılandırma
// ---------------------------------------------------------------------------
#define UI_I2C_PORT I2C_NUM_0
#define UI_I2C_SDA_PIN 21
#define UI_I2C_SCL_PIN 22
#define UI_I2C_FREQ_HZ 400000 ///< Fast mode
#define UI_OLED_ADDR 0x3C     ///< SSD1306 varsayılan I2C adresi

/** UI güncelleme aralığı (ms) — saat için */
#define UI_UPDATE_INTERVAL_MS 500

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief UI Manager task'ını başlatır.
 *        OLED'i başlatır ve periyodik olarak ekranı günceller.
 */
void ui_manager_start_task(void);

/**
 * @brief Durum satırını günceller (door_manager state değiştiğinde çağrılır).
 *        Thread-safe: herhangi bir task'tan çağrılabilir.
 *
 * @param state  Yeni durum
 */
void ui_manager_set_state(door_state_t state);

/**
 * @brief Kart ID'sini ekranda göstermek için ayarlar.
 * @param card_id  UID string (ör. "A1B2C3D4")
 */
void ui_manager_set_card_id(const char *card_id);

#endif // UI_MANAGER_H