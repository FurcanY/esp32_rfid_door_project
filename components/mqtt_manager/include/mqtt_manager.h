#ifndef MQTT_MANAGER_H
#define MQTT_MANAGER_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/**
 * @file mqtt_manager.h
 * @brief MQTT bağlantı yönetimi, publish ve subscribe işlemleri
 *
 * Mimari:
 *  - mqtt_manager_start_task() : SYSTEM_READY_BIT'i bekler, ardından MQTT'yi başlatır.
 *  - mqtt_event_handler        : MQTT olaylarını yakalar, bitleri günceller.
 *  - mqtt_manager_publish()    : JSON veriyi broker'a gönderir.
 *  - mqtt_manager_get_response(): Subscribe edilen topic'ten son yanıtı okur.
 *
 * Mesaj formatı (publish):
 *   { "device_id": "esp32_1", "card_id": "XXXX", "timestamp": 1234567890, "type": "entry" }
 *
 * Yanıt formatı (subscribe):
 *   { "card_id": "XXXX", "access": "granted" | "denied" }
 */

// ---------------------------------------------------------------------------
// Yapılandırma (Kconfig ile override edilebilir)
// ---------------------------------------------------------------------------
#ifndef CONFIG_MQTT_BROKER_URI
    #define CONFIG_MQTT_BROKER_URI  "mqtts://broker.example.com:8883"
#endif

#ifndef CONFIG_MQTT_CLIENT_ID
    #define CONFIG_MQTT_CLIENT_ID   "esp32_rfid_1"
#endif

#ifndef CONFIG_MQTT_DEVICE_ID
    #define CONFIG_MQTT_DEVICE_ID   "esp32_1"
#endif

/** Publish topic: erişim istekleri */
#define MQTT_TOPIC_ACCESS_REQUEST   "rfid/access/request"

/** Subscribe topic: erişim yanıtları */
#define MQTT_TOPIC_ACCESS_RESPONSE  "rfid/access/response"

/** Keepalive süresi (saniye) */
#define MQTT_KEEPALIVE_SEC          60

/** Bağlantı timeout (ms) */
#define MQTT_CONNECT_TIMEOUT_MS     10000

// ---------------------------------------------------------------------------
// Veri tipleri
// ---------------------------------------------------------------------------

/**
 * @brief MQTT üzerinden alınan erişim yanıtını temsil eder.
 */
typedef struct {
    char card_id[16];       ///< Kart kimliği
    bool access_granted;    ///< true = onaylı, false = reddedildi
    bool valid;             ///< true = geçerli yanıt var, false = henüz yanıt yok
} mqtt_access_response_t;

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief MQTT Manager task'ını başlatır.
 *        Wi-Fi bağlantısından sonra çağrılmalıdır.
 */
void mqtt_manager_start_task(void);

/**
 * @brief RFID kart bilgisini JSON formatında MQTT broker'a gönderir.
 *
 * @param card_id    Kart UID string'i (ör. "A1B2C3D4")
 * @param timestamp  Unix epoch saniyesi
 * @return true      → Publish başarılı
 *         false     → MQTT bağlı değil veya hata
 */
bool mqtt_manager_publish_access_request(const char *card_id, time_t timestamp, int direction);

/**
 * @brief Subscribe edilen topic'ten son yanıtı okur ve sıfırlar.
 *
 * @param out  Yanıt verisi buraya yazılır
 * @return true  → Okunmamış geçerli yanıt var
 *         false → Yanıt yok veya zaten okundu
 */
bool mqtt_manager_get_response(mqtt_access_response_t *out);

/**
 * @brief Mevcut son yanıtı temizler.
 */
void mqtt_manager_clear_response(void);

#endif // MQTT_MANAGER_H