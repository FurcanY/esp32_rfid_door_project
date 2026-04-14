#ifndef OTA_MANAGER_H
#define OTA_MANAGER_H

/**
 * @file ota_manager.h
 * @brief Over-The-Air (OTA) güncelleme yönetimi — GitHub Releases üzerinden.
 *
 * Akış:
 *  1. check_github_update()  → GitHub API'sine bağlanır, en son release tag'ini
 *                               ve asset indirme URL'sini alır.
 *  2. run_ota_with_progress() → esp_https_ota ile firmware indirir ve flasha yazar.
 *  3. ota_update_check()      → İkisini bir araya getirir; mevcut sürümle
 *                               karşılaştırıp gerekirse güncelleme başlatır.
 *                               Kontrol sonunda OTA_READY_BIT set edilir.
 *
 * Kullanım (app_main içinde, WiFi bağlandıktan hemen sonra):
 * @code
 *   xEventGroupWaitBits(system_event_group, WIFI_CONNECTED_BIT, ...);
 *   ota_update_check();
 *   // Buradan sonra sistem normal akışa devam eder.
 * @endcode
 */

#include "esp_err.h"

// ---------------------------------------------------------------------------
// GitHub / OTA Ayarları
// ---------------------------------------------------------------------------

/** GitHub API endpoint — en son release bilgisi */
#define GITHUB_REPO_URL \
    "https://api.github.com/repos/FurcanY/esp32_ota_firmware_update/releases/latest"

/**
 * GitHub kişisel erişim token'ı.
 * @note Güvenlik: .gitignore'a sdkconfig eklenmiş olsun.
 *       Üretim ortamı için Kconfig string veya NVS yöntemi tercih edilebilir.
 */
#define GITHUB_TOKEN   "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"

/** GitHub release asset'inin dosya adı */
#define BINARY_FILENAME "firmware.bin"

/** Mevcut firmware versiyonu — GitHub tag ile karşılaştırılır */
#define SOFTWARE_VERSION "v1.0.3"

// ---------------------------------------------------------------------------
// Değişkenler (dışarıdan salt-okunur)
// ---------------------------------------------------------------------------

/** check_github_update() sonrası doldurulan yeni versiyon etiketi */
extern char new_version_tag[32];

// ---------------------------------------------------------------------------
// Fonksiyon Prototipleri
// ---------------------------------------------------------------------------

/**
 * @brief GitHub Releases API'sine bağlanır ve en son sürümü sorgular.
 *
 * @return ESP_OK  → yeni sürüm bilgisi bulundu (new_version_tag + download_url dolu)
 * @return ESP_FAIL → bağlantı hatası veya asset bulunamadı
 */
esp_err_t check_github_update(void);

/**
 * @brief esp_https_ota ile firmware indirir ve flasha yazar.
 *        İndirme ilerleme durumu her %10'da bir loglanır.
 *        Başarılı olursa 3 saniye sonra cihaz yeniden başlatılır.
 */
void run_ota_with_progress(void);

/**
 * @brief OTA kontrol sürecinin giriş noktası.
 *        Yeni sürüm varsa güncelleme yapar; yoksa OTA_READY_BIT set eder.
 *        WiFi bağlantısı kurulduktan sonra, diğer servisler başlamadan önce
 *        çağrılmalıdır.
 */
void ota_update_check(void);

#endif // OTA_MANAGER_H
