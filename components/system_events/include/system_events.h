#ifndef SYSTEM_EVENTS_H
#define SYSTEM_EVENTS_H

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

/**
 * @file system_events.h
 * @brief Merkezi sistem olay grubu ve bit tanımlamaları
 *
 * EventGroup tek bir 32-bit register üzerinde çalışır.
 * Her bit, bir servisin anlık durumunu temsil eder.
 * Task'lar xEventGroupWaitBits ile bloke olur → CPU boşa harcanmaz.
 */

extern EventGroupHandle_t system_event_group;

// ---------------------------------------------------------------------------
// Sistem Durum Bitleri
// ---------------------------------------------------------------------------
#define WIFI_CONNECTED_BIT      BIT0  ///< Wi-Fi STA bağlandı ve IP aldı
#define WIFI_DISCONNECTED_BIT   BIT1  ///< Wi-Fi koptu
#define MQTT_CONNECTED_BIT      BIT2  ///< MQTT broker bağlantısı aktif
#define MQTT_DISCONNECTED_BIT   BIT3  ///< MQTT bağlantısı koptu
#define TIME_SYNCED_BIT         BIT4  ///< SNTP senkronizasyonu tamamlandı
#define SYSTEM_READY_BIT        BIT5  ///< Tüm servisler hazır
#define RFID_CARD_READ_BIT      BIT6  ///< Kart okundu
#define DOOR_OPEN_BIT           BIT7  ///< Kapı açık
#define CONFIG_READY_BIT        BIT8  ///< Handshake tamamlandı, door_id bilindi
#define OTA_READY_BIT           BIT9  ///< OTA kontrolü tamamlandı, sistem devam edebilir

/**
 * SYSTEM_READY_BIT için gereken bitlerin maskesi.
 * Handshake (CONFIG_READY_BIT) da dahil — kapı kimliği bilinmeden sistem
 * kart okumamalıdır.
 */
#define SYSTEM_READY_MASK  (WIFI_CONNECTED_BIT  | \
                            MQTT_CONNECTED_BIT  | \
                            TIME_SYNCED_BIT     | \
                            CONFIG_READY_BIT)

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/** EventGroup'u oluşturur. app_main içinde ilk çağrılmalıdır. */
void system_events_init(void);

/** Bit(leri) set eder. */
void system_events_set(EventBits_t bits);

/** Bit(leri) temizler ve SYSTEM_READY_BIT'i yeniden değerlendirir. */
void system_events_clear(EventBits_t bits);

/** Anlık bit değerini döner (bloke etmez). */
EventBits_t system_events_get(void);

/** SYSTEM_READY_MASK bitlerine göre SYSTEM_READY_BIT'i günceller. */
void system_events_update_ready_bit(void);


/**
 * @brief Belirtilen bitleri bekler.
 */
EventBits_t system_events_wait(EventBits_t bits_to_wait_for, bool clear_on_exit, bool wait_for_all, TickType_t ticks_to_wait);

#endif // SYSTEM_EVENTS_H


