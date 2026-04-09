#ifndef TIME_MANAGER_H
#define TIME_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

/**
 * @file time_manager.h
 * @brief SNTP/NTP zaman senkronizasyonu yönetimi
 *
 * Wi-Fi bağlantısından sonra NTP sunucusuna bağlanır ve sistem saatini
 * senkronize eder. Periyodik olarak yeniden senkronizasyon yapar.
 *
 * Kullanılan NTP sunucusu: pool.ntp.org (varsayılan)
 * Saat dilimi: Europe/Istanbul (TZ: TRT-3) (varsayılan)
 */

// ---------------------------------------------------------------------------
// Yapılandırma
// ---------------------------------------------------------------------------

/** NTP sunucu adresi */
#define TIME_NTP_SERVER          "pool.ntp.org"

/** Saat dilimi (POSIX TZ formatı) — Türkiye: UTC+3 */
#define TIME_TIMEZONE_TZ         "TRT-3"

/** SNTP senkronizasyon zaman aşımı (ms) */
#define TIME_SYNC_TIMEOUT_MS     10000

/** Başarısız senkronizasyonda yeniden deneme gecikmesi (ms) */
#define TIME_SYNC_RETRY_MS       10000

/** Başarılı senkronizasyon sonrası periyodik yeniden senkronizasyon aralığı (ms) */
#define TIME_RESYNC_INTERVAL_MS  (3600 * 1000)   // 1 saat

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief Zaman yöneticisi task'ını başlatır.
 *        Wi-Fi bağlantısından sonra SNTP'yi başlatır ve TIME_SYNCED_BIT'i set eder.
 */
void time_manager_start_task(void);

/**
 * @brief Mevcut Unix epoch zaman damgasını döner.
 * @return time_t  Epoch saniyesi (senkronize değilse -1)
 */
time_t time_manager_get_timestamp(void);

/**
 * @brief Saati "HH:MM:SS" formatında string olarak döner.
 *
 * @param buf      Hedef buffer (en az 9 byte)
 * @param buf_len  Buffer boyutu
 * @return true    Saat başarıyla yazıldı
 *         false   Henüz senkronize değil veya buffer küçük
 */
bool time_manager_get_timestring(char *buf, size_t buf_len);

/**
 * @brief Tarih ve saati "YYYY-MM-DD HH:MM:SS" formatında döner.
 *
 * @param buf      Hedef buffer (en az 20 byte)
 * @param buf_len  Buffer boyutu
 * @return true    Başarılı
 *         false   Senkronize değil veya buffer küçük
 */
bool time_manager_get_datetime_string(char *buf, size_t buf_len);

#endif // TIME_MANAGER_H