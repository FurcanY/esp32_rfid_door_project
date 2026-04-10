#ifndef CONFIG_MANAGER_H
#define CONFIG_MANAGER_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/**
 * @file config_manager.h
 * @brief Cihaz konfigürasyonu: MAC bazlı Handshake ve dinamik door_id yönetimi
 *
 * Akış:
 *  1. Sistem açıldığında Wi-Fi + MQTT hazır olduktan sonra config_manager_start()
 *     çağrılır.
 *  2. Cihazın MAC adresi alınır, rfid/config/request kanalına yayınlanır.
 *  3. Backend, rfid/config/response/{MAC} kanalından door_id ve direction döner.
 *  4. Bu bilgiler NVS'e kalıcı olarak yazılır (sonraki açılışta ağ gerekmez).
 *  5. CONFIG_READY_BIT set edilir; diğer task'lar bu bitle bekler.
 *
 * NVS Anahtarları:
 *   namespace : "cfg"
 *   door_id   : "door_id"   (string)
 *   direction : "direction" (uint8)
 */

// ---------------------------------------------------------------------------
// Yapılandırma
// ---------------------------------------------------------------------------

/** Handshake yanıtı için maksimum bekleme süresi (ms) */
#define CONFIG_HANDSHAKE_TIMEOUT_MS     10000

/** Handshake başarısız olunca tekrar deneme aralığı (ms) */
#define CONFIG_HANDSHAKE_RETRY_MS       5000

/** door_id maksimum uzunluğu */
#define CONFIG_DOOR_ID_MAX_LEN          32

/** MAC adresi string uzunluğu ("AA:BB:CC:DD:EE:FF\0" = 18) */
#define CONFIG_MAC_STR_LEN              18

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief Konfigürasyon yöneticisi task'ını başlatır.
 *        MQTT bağlandıktan sonra (MQTT_CONNECTED_BIT set edildikten sonra) çalışır.
 *        Handshake tamamlanınca CONFIG_READY_BIT set eder.
 */
void config_manager_start_task(void);

/**
 * @brief MQTT event handler'ından handshake yanıtını işler.
 *        mqtt_manager, config topic'inden gelen mesajı bu fonksiyona iletir.
 *
 * @param payload   JSON payload string
 * @param len       Payload uzunluğu
 */
void config_manager_handle_response(const char *payload, int len);

/**
 * @brief Mevcut door_id'yi döner.
 * @param buf     Çıktı buffer'ı
 * @param buf_len Buffer uzunluğu
 * @return true  → Geçerli door_id var
 *         false → Henüz konfigüre edilmedi
 */
bool config_manager_get_door_id(char *buf, size_t buf_len);

/**
 * @brief Kapı yönünü döner (0 = giriş, 1 = çıkış).
 * @return int8_t → direction değeri, -1 = bilinmiyor
 */
int8_t config_manager_get_direction(void);

/**
 * @brief Konfigürasyonun tamamlanıp tamamlanmadığını döner.
 */
bool config_manager_is_ready(void);

/**
 * @brief Cihaz MAC adresini "AA:BB:CC:DD:EE:FF" formatında döner.
 * @param buf     Çıktı buffer'ı (en az CONFIG_MAC_STR_LEN byte)
 */
void config_manager_get_mac(char *buf, size_t buf_len);

#endif // CONFIG_MANAGER_H