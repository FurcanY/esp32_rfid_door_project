#ifndef MQTT_MANAGER_H
#define MQTT_MANAGER_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/**
 * @file mqtt_manager.h
 * @brief MQTT bağlantı, publish ve subscribe yönetimi
 *
 * Topic Mimarisi:
 *
 *  [Handshake]
 *   Publish  → rfid/config/request
 *   Subscribe← rfid/config/response/{MAC}
 *
 *  [Erişim Kontrolü]
 *   Publish  → rfid/access/request
 *   Subscribe← rfid/{door_id}/access/response
 *
 * Dinamik topic'ler (door_id) handshake sonrası config_manager'dan alınır.
 * mqtt_manager, config_manager'a bağımlı değildir; door_id dışarıdan verilir.
 */

// ---------------------------------------------------------------------------
// Yapılandırma (Kconfig ile override edilebilir)
// ---------------------------------------------------------------------------
#ifndef CONFIG_MQTT_BROKER_URI
    #define CONFIG_MQTT_BROKER_URI   "wss://mqtt.furkanio.xyz:443"
#endif
#ifndef CONFIG_MQTT_CLIENT_ID
    #define CONFIG_MQTT_CLIENT_ID    "esp32_rfid"
#endif
#ifndef CONFIG_MQTT_USERNAME
    #define CONFIG_MQTT_USERNAME     "admin"
#endif
#ifndef CONFIG_MQTT_PASSWORD
    #define CONFIG_MQTT_PASSWORD     "12345678"
#endif
#ifndef CONFIG_MQTT_DEVICE_ID
    #define CONFIG_MQTT_DEVICE_ID    "esp32_1"
#endif

// Sabit topic'ler
#define MQTT_TOPIC_CONFIG_REQUEST    "rfid/config/request"
#define MQTT_TOPIC_ACCESS_REQUEST    "rfid/access/request"

#define MQTT_KEEPALIVE_SEC           60
#define MQTT_CONNECT_TIMEOUT_MS      10000

// ---------------------------------------------------------------------------
// Veri Tipleri
// ---------------------------------------------------------------------------

typedef struct {
    char card_id[16];
    bool access_granted;
    bool valid;
} mqtt_access_response_t;

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief MQTT Manager task'ını başlatır.
 *        Wi-Fi hazır olmadan kendi içinde bekler.
 */
void mqtt_manager_start_task(void);

/**
 * @brief Handshake tamamlandıktan sonra, kapıya özel response topic'ini
 *        subscribe eder. config_manager handshake'i bitince çağırmalıdır.
 *
 * @param door_id   Backend'den alınan kapı ID'si (ör. "door_lab_1")
 */
void mqtt_manager_subscribe_door_response(const char *door_id);

/**
 * @brief Erişim isteğini MQTT'ye gönderir.
 *
 * JSON payload: { "device_id", "card_id", "door_id", "timestamp", "direction" }
 *
 * door_id ve direction config_manager'dan otomatik alınır.
 *
 * @param card_id    Kart UID string'i
 * @param timestamp  Unix epoch saniyesi
 * @return true  → Publish başarılı
 *         false → MQTT bağlı değil veya hata
 */
bool mqtt_manager_publish_access_request(const char *card_id,
                                         time_t      timestamp);

/**
 * @brief Herhangi bir topic'e ham veri gönderir (config_manager handshake için).
 *
 * @param topic    Topic string
 * @param payload  Gönderilecek içerik
 * @param qos      QoS seviyesi (0/1)
 * @return true → Başarılı
 */
bool mqtt_manager_publish_raw(const char *topic,
                              const char *payload,
                              int         qos);

/**
 * @brief Subscribe edilen topic'ten son erişim yanıtını alır ve sıfırlar.
 *
 * @param out  Yanıt buraya yazılır
 * @return true  → Okunmamış geçerli yanıt var
 *         false → Yanıt yok
 */
bool mqtt_manager_get_response(mqtt_access_response_t *out);

/**
 * @brief Bekleyen yanıtı temizler (yeni kart işlemi öncesinde çağrılır).
 */
void mqtt_manager_clear_response(void);

/**
 * @brief MQTT bağlantı durumunu döner.
 */
bool mqtt_manager_is_connected(void);

#endif // MQTT_MANAGER_H