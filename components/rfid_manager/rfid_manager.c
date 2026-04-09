#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "rfid_manager.h"
#include "system_events.h"
#include "system_monitor.h"

static const char *TAG = "RFID_MANAGER";

// ---------------------------------------------------------------------------
// RC522 Register Adresleri
// ---------------------------------------------------------------------------
#define RC522_REG_COMMAND           0x01
#define RC522_REG_COM_I_EN          0x02
#define RC522_REG_DIV_I_EN          0x03
#define RC522_REG_COM_IRQ           0x04
#define RC522_REG_DIV_IRQ           0x05
#define RC522_REG_ERROR             0x06
#define RC522_REG_STATUS1           0x07
#define RC522_REG_STATUS2           0x08
#define RC522_REG_FIFO_DATA         0x09
#define RC522_REG_FIFO_LEVEL        0x0A
#define RC522_REG_WATER_LEVEL       0x0B
#define RC522_REG_CONTROL           0x0C
#define RC522_REG_BIT_FRAMING       0x0D
#define RC522_REG_COLL              0x0E
#define RC522_REG_MODE              0x11
#define RC522_REG_TX_MODE           0x12
#define RC522_REG_RX_MODE           0x13
#define RC522_REG_TX_CONTROL        0x14
#define RC522_REG_TX_ASK            0x15
#define RC522_REG_CRC_RESULT_H      0x21
#define RC522_REG_CRC_RESULT_L      0x22
#define RC522_REG_MOD_WIDTH         0x24
#define RC522_REG_RF_CFG            0x26
#define RC522_REG_T_MODE            0x2A
#define RC522_REG_T_PRESCALER       0x2B
#define RC522_REG_T_RELOAD_H        0x2C
#define RC522_REG_T_RELOAD_L        0x2D
#define RC522_REG_VERSION           0x37

// RC522 Komutları
#define RC522_CMD_IDLE              0x00
#define RC522_CMD_CALCULATE_CRC     0x03
#define RC522_CMD_TRANSMIT          0x04
#define RC522_CMD_RECEIVE           0x08
#define RC522_CMD_TRANSCEIVE        0x0C
#define RC522_CMD_SOFT_RESET        0x0F

// PICC (Kart) Komutları
#define PICC_CMD_REQA               0x26
#define PICC_CMD_ANTICOLL_1         0x93
#define PICC_CMD_ANTICOLL_2         0x95

// SPI yazma/okuma bitleri
#define RC522_SPI_WRITE(addr)       (((addr) << 1) & 0x7E)
#define RC522_SPI_READ(addr)        ((((addr) << 1) & 0x7E) | 0x80)

// ---------------------------------------------------------------------------
// SPI Handle
// ---------------------------------------------------------------------------
static spi_device_handle_t s_spi_dev = NULL;

// ---------------------------------------------------------------------------
// Düşük Seviye SPI Fonksiyonları
// ---------------------------------------------------------------------------

static void rc522_write_reg(uint8_t reg, uint8_t value)
{
    uint8_t tx[2] = { RC522_SPI_WRITE(reg), value };
    spi_transaction_t t = {
        .length    = 16,
        .tx_buffer = tx,
        .rx_buffer = NULL,
    };
    spi_device_polling_transmit(s_spi_dev, &t);
}

static uint8_t rc522_read_reg(uint8_t reg)
{
    uint8_t tx[2] = { RC522_SPI_READ(reg), 0x00 };
    uint8_t rx[2] = { 0 };
    spi_transaction_t t = {
        .length    = 16,
        .tx_buffer = tx,
        .rx_buffer = rx,
    };
    spi_device_polling_transmit(s_spi_dev, &t);
    return rx[1];
}

static void rc522_set_bit_mask(uint8_t reg, uint8_t mask)
{
    rc522_write_reg(reg, rc522_read_reg(reg) | mask);
}

static void rc522_clear_bit_mask(uint8_t reg, uint8_t mask)
{
    rc522_write_reg(reg, rc522_read_reg(reg) & (~mask));
}

// ---------------------------------------------------------------------------
// RC522 Başlatma
// ---------------------------------------------------------------------------

static esp_err_t rc522_spi_init(void)
{
    // SPI bus yapılandırması
    spi_bus_config_t bus_cfg = {
        .mosi_io_num   = RFID_PIN_MOSI,
        .miso_io_num   = RFID_PIN_MISO,
        .sclk_io_num   = RFID_PIN_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 64,
    };

    esp_err_t ret = spi_bus_initialize(RFID_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus başlatılamadı: %s", esp_err_to_name(ret));
        return ret;
    }

    // SPI cihaz yapılandırması
    spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = RFID_SPI_FREQ_HZ,
        .mode           = 0,
        .spics_io_num   = RFID_PIN_CS,
        .queue_size     = 7,
    };

    ret = spi_bus_add_device(RFID_SPI_HOST, &dev_cfg, &s_spi_dev);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SPI cihazı eklenemedi: %s", esp_err_to_name(ret));
        return ret;
    }

    return ESP_OK;
}

static void rc522_reset(void)
{
    // Donanım reset (RST pini)
    gpio_set_direction(RFID_PIN_RST, GPIO_MODE_OUTPUT);
    gpio_set_level(RFID_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(RFID_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(50));

    // Yazılım reset
    rc522_write_reg(RC522_REG_COMMAND, RC522_CMD_SOFT_RESET);
    vTaskDelay(pdMS_TO_TICKS(50));
}

static void rc522_configure(void)
{
    // Timer ayarları (timeout için)
    rc522_write_reg(RC522_REG_T_MODE,      0x8D);
    rc522_write_reg(RC522_REG_T_PRESCALER, 0x3E);
    rc522_write_reg(RC522_REG_T_RELOAD_L,  30);
    rc522_write_reg(RC522_REG_T_RELOAD_H,  0);

    rc522_write_reg(RC522_REG_TX_ASK,      0x40); // 100% ASK modülasyon
    rc522_write_reg(RC522_REG_MODE,        0x3D); // CRC başlangıç 0x6363

    // Anteni aç
    rc522_set_bit_mask(RC522_REG_TX_CONTROL, 0x03);
}

// ---------------------------------------------------------------------------
// ISO14443A Protokol Fonksiyonları
// ---------------------------------------------------------------------------

/**
 * @brief RC522 ile veri alışverişi yapar (transceive).
 *
 * @param send_data  Gönderilecek veri
 * @param send_len   Gönderilecek byte sayısı
 * @param recv_data  Alınan verinin yazılacağı buffer
 * @param recv_len   [in/out] Buffer boyutu → alınan byte sayısı
 * @return ESP_OK → başarılı, ESP_ERR_TIMEOUT → timeout, diğer → hata
 */
static esp_err_t rc522_transceive(const uint8_t *send_data, uint8_t send_len,
                                  uint8_t *recv_data, uint8_t *recv_len)
{
    // FIFO ve IRQ'yu temizle
    rc522_write_reg(RC522_REG_COM_I_EN,   0x77);
    rc522_clear_bit_mask(RC522_REG_COM_IRQ, 0x80);
    rc522_set_bit_mask(RC522_REG_FIFO_LEVEL, 0x80);
    rc522_write_reg(RC522_REG_COMMAND, RC522_CMD_IDLE);

    // Veriyi FIFO'ya yaz
    for (uint8_t i = 0; i < send_len; i++) {
        rc522_write_reg(RC522_REG_FIFO_DATA, send_data[i]);
    }

    rc522_write_reg(RC522_REG_COMMAND, RC522_CMD_TRANSCEIVE);
    rc522_set_bit_mask(RC522_REG_BIT_FRAMING, 0x80); // Tx başlat

    // IRQ bitini bekle
    uint8_t n;
    uint16_t timeout = 2000;
    do {
        n = rc522_read_reg(RC522_REG_COM_IRQ);
        timeout--;
        vTaskDelay(1);
    } while ((timeout != 0) && !(n & 0x01) && !(n & 0x30));

    rc522_clear_bit_mask(RC522_REG_BIT_FRAMING, 0x80);

    if (timeout == 0) return ESP_ERR_TIMEOUT;
    if (!(n & 0x30))  return ESP_ERR_TIMEOUT;
    if (rc522_read_reg(RC522_REG_ERROR) & 0x1B) return ESP_FAIL;

    // FIFO'dan oku
    uint8_t fifo_level = rc522_read_reg(RC522_REG_FIFO_LEVEL);
    uint8_t last_bits  = rc522_read_reg(RC522_REG_CONTROL) & 0x07;
    uint8_t total = (last_bits ? (fifo_level - 1) * 8 + last_bits : fifo_level * 8) / 8;

    if (total == 0) total = 1;
    if (total > *recv_len) total = *recv_len;

    for (uint8_t i = 0; i < total; i++) {
        recv_data[i] = rc522_read_reg(RC522_REG_FIFO_DATA);
    }
    *recv_len = total;

    return ESP_OK;
}

/**
 * @brief REQA komutu gönderir; kart varsa ATQA alır.
 * @return true → Kart alanı içinde
 */
static bool rc522_detect_card(void)
{
    rc522_write_reg(RC522_REG_BIT_FRAMING, 0x07); // 7 bit gönder

    uint8_t cmd    = PICC_CMD_REQA;
    uint8_t resp[2];
    uint8_t resp_len = sizeof(resp);

    esp_err_t ret = rc522_transceive(&cmd, 1, resp, &resp_len);
    rc522_write_reg(RC522_REG_BIT_FRAMING, 0x00);

    return (ret == ESP_OK && resp_len == 2);
}

/**
 * @brief Anticollision döngüsü ile kartın UID'sini okur.
 *
 * @param uid      UID byte'larının yazılacağı buffer (en az RFID_UID_MAX_BYTES)
 * @param uid_len  [out] Okunan UID uzunluğu
 * @return true → UID başarıyla alındı
 */
static bool rc522_read_uid(uint8_t *uid, uint8_t *uid_len)
{
    uint8_t send[2] = { PICC_CMD_ANTICOLL_1, 0x20 };
    uint8_t recv[8];
    uint8_t recv_len = sizeof(recv);

    esp_err_t ret = rc522_transceive(send, 2, recv, &recv_len);
    if (ret != ESP_OK || recv_len < 5) return false;

    // XOR checksum doğrulama
    uint8_t check = 0;
    for (int i = 0; i < 4; i++) check ^= recv[i];
    if (check != recv[4]) {
        ESP_LOGW(TAG, "UID checksum hatası!");
        return false;
    }

    memcpy(uid, recv, 4);
    *uid_len = 4;
    return true;
}

// ---------------------------------------------------------------------------
// UID Debounce
// ---------------------------------------------------------------------------

static char    s_last_uid_str[RFID_UID_STR_LEN] = {0};
static int64_t s_last_read_time_ms              = 0;

/**
 * @brief Aynı kartın kısa sürede tekrar okunmasını engeller.
 *
 * @param uid_str  Yeni okunan kart UID string'i
 * @return true    → Yeni kart, işleme alınabilir
 *         false   → Debounce süresi dolmadı, görmezden gel
 */
static bool rfid_debounce_check(const char *uid_str)
{
    int64_t now_ms = esp_timer_get_time() / 1000LL;

    if (strcmp(uid_str, s_last_uid_str) == 0) {
        int64_t elapsed = now_ms - s_last_read_time_ms;
        
        // Kart hala buradaysa, zamanlayıcıyı SÜREKLİ sıfırla.
        // Böylece 2.5 sn süresi, kart okuyucudan ÇEKİLDİKTEN sonra başlar.
        s_last_read_time_ms = now_ms;

        if (elapsed < RFID_DEBOUNCE_MS) {
            ESP_LOGD(TAG, "Debounce: Aynı kart okuyucuda tutuluyor, görmezden geliniyor.");
            return false;
        }
    }

    strncpy(s_last_uid_str, uid_str, sizeof(s_last_uid_str) - 1);
    s_last_read_time_ms = now_ms;
    return true;
}

// ---------------------------------------------------------------------------
// Task: RFID Okuyucu
// ---------------------------------------------------------------------------

static void rfid_task(void *pvParameters)
{
    QueueHandle_t card_queue = (QueueHandle_t)pvParameters;

    ESP_LOGI(TAG, "RFID Task başlatıldı. SPI başlatılıyor...");

    if (rc522_spi_init() != ESP_OK) {
        ESP_LOGE(TAG, "SPI başlatılamadı! Task sonlandırılıyor.");
        vTaskDelete(NULL);
        return;
    }

    rc522_reset();
    rc522_configure();

    uint8_t ver = rc522_read_reg(RC522_REG_VERSION);
    ESP_LOGI(TAG, "RC522 firmware versiyonu: 0x%02X %s",
             ver, (ver == 0x91 || ver == 0x92) ? "(OK)" : "(Beklenmedik)");

    ESP_LOGI(TAG, "Kart bekleniyor...");

    while (1) {
        // Watchdog/System Monitor'a yasadigimizi bildiriyoruz
        system_monitor_update(MONITOR_TASK_RFID);

        // SYSTEM_READY olmasa bile RFID okuma devam eder;
        // fakat queue'ya gönderim RFID task sorumluluğundadır.
        // Işlem sadece sistem tam hazır olduğunda (WIFI+MQTT+TIME) yapılmalıdır.
        EventBits_t bits = system_events_get();
        if ((bits & SYSTEM_READY_BIT) == 0) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        if (!rc522_detect_card()) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        // Kart algılandı
        uint8_t uid[RFID_UID_MAX_BYTES];
        uint8_t uid_len = 0;

        if (!rc522_read_uid(uid, &uid_len)) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        // UID → Hex string
        char uid_str[RFID_UID_STR_LEN] = {0};
        for (int i = 0; i < uid_len; i++) {
            snprintf(uid_str + (i * 2), 3, "%02X", uid[i]);
        }

        // Debounce kontrolü
        if (!rfid_debounce_check(uid_str)) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        ESP_LOGI(TAG, "Kart okundu: UID=%s (%d byte)", uid_str, uid_len);

        // Queue'ya gönder (Flood engellemek için timeout 0 yani non-blocking drop)
        rfid_card_event_t event = {
            .uid_len      = uid_len,
            .read_time_ms = esp_timer_get_time() / 1000LL,
        };
        strncpy(event.uid_str, uid_str, sizeof(event.uid_str) - 1);

        if (xQueueSend(card_queue, &event, 0) != pdPASS) {
            ESP_LOGW(TAG, "Queue dolu! Kart olayı atıldı (Non-Blocking Drop): %s", uid_str);
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

// ---------------------------------------------------------------------------
// Dışa Açık API
// ---------------------------------------------------------------------------

void rfid_manager_start_task(QueueHandle_t card_queue)
{
    BaseType_t ret = xTaskCreate(rfid_task, "rfid_task", 4096, (void *)card_queue, 5, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "rfid_task oluşturulamadı!");
    }
}