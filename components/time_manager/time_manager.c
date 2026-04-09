#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_log.h"
#include "esp_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "system_events.h"
#include "time_manager.h"

static const char *TAG = "TIME_MANAGER";

// ---------------------------------------------------------------------------
// Modül özel durum
// ---------------------------------------------------------------------------
static volatile bool s_time_synced = false;

// ---------------------------------------------------------------------------
// SNTP Senkronizasyon Callback'i
// ---------------------------------------------------------------------------

/**
 * @brief SNTP sürücüsü, NTP sunucusundan başarılı zaman aldığında bu callback
 *        çağrılır. ISR benzeri — çok kısa tutulmalıdır.
 */
static void sntp_sync_callback(struct timeval *tv) {
  s_time_synced = true;
  ESP_LOGI(TAG, "SNTP senkronizasyonu tamamlandı. Epoch: %lld",
           (long long)tv->tv_sec);
}

// ---------------------------------------------------------------------------
// SNTP Başlatma
// ---------------------------------------------------------------------------

static void sntp_start(void) {
  esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
  esp_sntp_setservername(0, TIME_NTP_SERVER);
  sntp_set_time_sync_notification_cb(sntp_sync_callback);
  
  // Set SNTP sync interval to 1 hour (3600000 ms)
  sntp_set_sync_interval(3600000);
  
  esp_sntp_init();

  // Saat dilimi ayarı (TZ ortam değişkeni)
  setenv("TZ", TIME_TIMEZONE_TZ, 1);
  tzset();

  ESP_LOGI(TAG, "SNTP başlatıldı. Sunucu: %s, TZ: %s", TIME_NTP_SERVER,
           TIME_TIMEZONE_TZ);
}

// ---------------------------------------------------------------------------
// Task: Zaman Senkronizasyonu
// ---------------------------------------------------------------------------

/**
 * @brief Wi-Fi bağlantısını bekler, SNTP başlatır, senkronizasyonu izler.
 *
 * Akış:
 *  1. WIFI_CONNECTED_BIT'i bekle.
 *  2. SNTP'yi başlat.
 *  3. TIME_SYNC_TIMEOUT_MS içinde senkronizasyon gerçekleşirse
 * TIME_SYNCED_BIT'i set et.
 *  4. Başarısız olursa TIME_SYNC_RETRY_MS bekleyip yeniden dene.
 *  5. Başarı sonrası TIME_RESYNC_INTERVAL_MS'de bir yeniden senkronize et.
 */
static void time_task(void *pvParameters) {
  ESP_LOGI(TAG, "Zaman Yöneticisi Task başlatıldı.");

  // -------------------------------------------------------------------
  // 1. Wi-Fi bağlantısını bekle
  // -------------------------------------------------------------------
  ESP_LOGI(TAG, "Wi-Fi bekleniyor...");
  system_events_wait(WIFI_CONNECTED_BIT, false, true, portMAX_DELAY);
  ESP_LOGI(TAG, "Wi-Fi hazır. SNTP başlatılıyor...");

  // -------------------------------------------------------------------
  // 2. SNTP'yi başlat (tek seferlik init)
  // -------------------------------------------------------------------
  sntp_start();

  // -------------------------------------------------------------------
  // 3. Senkronizasyon döngüsü
  // -------------------------------------------------------------------
  while (1) {
    s_time_synced = false;

    // Wi-Fi hala bağlı mı kontrol et
    EventBits_t bits = system_events_get();
    if (!(bits & WIFI_CONNECTED_BIT)) {
      ESP_LOGW(TAG, "Wi-Fi koptu. Senkronizasyon bekleniyor...");
      system_events_wait(WIFI_CONNECTED_BIT, false, true, portMAX_DELAY);
      // Yeniden bağlandığında SNTP'yi yenile
      esp_sntp_restart();
    }

    // Senkronizasyon tamamlanana kadar bekle (timeout ile)
    uint32_t elapsed_ms = 0;
    while (!s_time_synced && elapsed_ms < TIME_SYNC_TIMEOUT_MS) {
      vTaskDelay(pdMS_TO_TICKS(500));
      elapsed_ms += 500;
    }

    if (s_time_synced) {
      // Başarı
      system_events_set(TIME_SYNCED_BIT);

      time_t now;
      struct tm timeinfo;
      time(&now);
      localtime_r(&now, &timeinfo);
      ESP_LOGI(TAG, "Saat: %04d-%02d-%02d %02d:%02d:%02d",
               timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday,
               timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);

      // Periyodik yeniden senkronizasyona kadar bekle
      vTaskDelay(pdMS_TO_TICKS(TIME_RESYNC_INTERVAL_MS));

    } else {
      // Timeout
      ESP_LOGE(TAG,
               "SNTP senkronizasyonu %d ms içinde tamamlanamadı! Tekrar "
               "deneniyor...",
               TIME_SYNC_TIMEOUT_MS);
      system_events_clear(TIME_SYNCED_BIT);

      vTaskDelay(pdMS_TO_TICKS(TIME_SYNC_RETRY_MS));
    }
  }
}

// ---------------------------------------------------------------------------
// Dışa Açık API
// ---------------------------------------------------------------------------

void time_manager_start_task(void) {
  BaseType_t ret = xTaskCreate(time_task, "time_task", 3072, NULL, 4, NULL);
  if (ret != pdPASS) {
    ESP_LOGE(TAG, "time_task oluşturulamadı!");
  }
}

time_t time_manager_get_timestamp(void) {
  if (!s_time_synced)
    return -1;

  time_t now;
  time(&now);
  return now;
}

bool time_manager_get_timestring(char *buf, size_t buf_len) {
  if (!buf || buf_len < 9)
    return false;
  if (!s_time_synced) {
    snprintf(buf, buf_len, "--:--:--");
    return false;
  }

  time_t now;
  struct tm timeinfo;
  time(&now);
  localtime_r(&now, &timeinfo);
  snprintf(buf, buf_len, "%02d:%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min,
           timeinfo.tm_sec);
  return true;
}

bool time_manager_get_datetime_string(char *buf, size_t buf_len) {
  if (!buf || buf_len < 20)
    return false;
  if (!s_time_synced) {
    snprintf(buf, buf_len, "----/--/-- --:--:--");
    return false;
  }

  time_t now;
  struct tm timeinfo;
  time(&now);
  localtime_r(&now, &timeinfo);
  snprintf(buf, buf_len, "%04d-%02d-%02d %02d:%02d:%02d",
           timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday,
           timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
  return true;
}