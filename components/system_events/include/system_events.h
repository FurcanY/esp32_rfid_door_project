#ifndef SYSTEM_EVENTS_H
#define SYSTEM_EVENTS_H

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

/**
 * @file system_events.h
 * @brief Merkezi sistem olay grubu ve bit tanımlamaları
 *
 * Tüm task'lar bu dosyayı include ederek sistem durumunu okur/yazar.
 * xEventGroupWaitBits ile bloke olup, ilgili bit set edilince uyanan mimariye
 * dayalı, CPU'yu boşa harcamayan event-driven bir yapı sağlar.
 */

// ---------------------------------------------------------------------------
// Merkezi Olay Grubu Handle'ı
// ---------------------------------------------------------------------------
extern EventGroupHandle_t system_event_group;

// ---------------------------------------------------------------------------
// Sistem Durum Bitleri
// ---------------------------------------------------------------------------
#define WIFI_CONNECTED_BIT      BIT0   ///< Wi-Fi STA modunda bağlandı ve IP aldı
#define WIFI_DISCONNECTED_BIT   BIT1   ///< Wi-Fi bağlantısı koptu
#define MQTT_CONNECTED_BIT      BIT2   ///< MQTT broker bağlantısı aktif
#define MQTT_DISCONNECTED_BIT   BIT3   ///< MQTT bağlantısı koptu
#define TIME_SYNCED_BIT         BIT4   ///< SNTP ile zaman senkronizasyonu tamamlandı
#define SYSTEM_READY_BIT        BIT5   ///< Tüm servisler hazır (WIFI+MQTT+TIME)
#define RFID_CARD_READ_BIT      BIT6   ///< Yeni kart okundu, işlem bekliyor
#define DOOR_OPEN_BIT           BIT7   ///< Kapı açma sinyali aktif

#define MAX_SYSTEM_BIT_RETRY    5      ///< Tüm bitler 5 kere hazır olmazsa sistem resetlenir

/**
 * @brief SYSTEM_READY_BIT'in set edilmesi için gereken tüm bitler
 * Bu macro, "sistem tam hazır mı?" sorusunu tek satırda sormayı sağlar.
 */
#define SYSTEM_READY_MASK  (WIFI_CONNECTED_BIT | MQTT_CONNECTED_BIT | TIME_SYNCED_BIT)

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief Merkezi olay grubunu heap üzerinde oluşturur.
 *        app_main içinde, diğer tüm task'lardan ÖNCE çağrılmalıdır.
 */
void system_events_init(void);

/**
 * @brief Mevcut sistem durumunu kontrol edip SYSTEM_READY_BIT'i günceller.
 *        WIFI + MQTT + TIME bitleri hepsi 1 ise SYSTEM_READY set edilir,
 *        biri bile 0 olursa SYSTEM_READY temizlenir.
 *        Bu fonksiyon her servis durumu değiştiğinde çağrılmalıdır.
 */
void system_events_update_ready_bit(void);

/**
 * @brief Belirtilen bit(ler)i set eder ve gerekiyorsa SYSTEM_READY'i günceller.
 */
void system_events_set(EventBits_t bits);

/**
 * @brief Belirtilen bit(ler)i temizler ve gerekiyorsa SYSTEM_READY'i günceller.
 */
void system_events_clear(EventBits_t bits);

/**
 * @brief Mevcut bitleri döndürür.
 */
EventBits_t system_events_get(void);

/**
 * @brief Belirtilen bitleri bekler.
 */
EventBits_t system_events_wait(EventBits_t bits_to_wait_for, bool clear_on_exit, bool wait_for_all, TickType_t ticks_to_wait);

#endif // SYSTEM_EVENTS_H