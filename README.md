# RFID Geçiş Sistemi — ESP32 / ESP-IDF

ESP32-WROOM32D tabanlı, modüler, event-driven ve fault-tolerant RFID kapı erişim sistemi.

---

## Özellikler

| Özellik | Detay |
|---|---|
| Kart Okuyucu | MFRC522 (SPI) |
| Ekran | SSD1306 128×64 OLED (I2C) |
| Bağlantı | Wi-Fi STA + MQTT (TLS) |
| Zaman | SNTP / NTP (pool.ntp.org) |
| Mimari | FreeRTOS + EventGroup + Queue |
| Durum Makinesi | 8 durumlu (IDLE → DOOR_OPEN) |

---

## Klasör Yapısı

```
rfid_access_system/
├── main/
│   ├── main.c                    ← Uygulama giriş noktası, tüm task'ları başlatır
│   ├── CMakeLists.txt
│   ├── Kconfig.projbuild         ← menuconfig menüsü
│   └── idf_component.yml         ← Harici bileşen bağımlılıkları
│
├── components/
│   ├── system_events/            ← Merkezi EventGroup + bit tanımları
│   │   ├── include/system_events.h
│   │   ├── system_events.c
│   │   └── CMakeLists.txt
│   │
│   ├── wifi_manager/             ← Wi-Fi bağlantı + DNS canlılık kontrolü
│   │   ├── include/wifi_manager.h
│   │   ├── wifi_manager.c
│   │   └── CMakeLists.txt
│   │
│   ├── time_manager/             ← SNTP NTP senkronizasyonu
│   │   ├── include/time_manager.h
│   │   ├── time_manager.c
│   │   └── CMakeLists.txt
│   │
│   ├── mqtt_manager/             ← MQTT broker bağlantısı + publish/subscribe
│   │   ├── include/mqtt_manager.h
│   │   ├── mqtt_manager.c
│   │   └── CMakeLists.txt
│   │
│   ├── rfid_manager/             ← RC522 SPI sürücüsü + debounce
│   │   ├── include/rfid_manager.h
│   │   ├── rfid_manager.c
│   │   └── CMakeLists.txt
│   │
│   ├── door_manager/             ← State machine + LED kontrolü
│   │   ├── include/door_manager.h
│   │   ├── door_manager.c
│   │   └── CMakeLists.txt
│   │
│   └── ui_manager/               ← SSD1306 OLED ekran yönetimi
│       ├── include/ui_manager.h
│       ├── ui_manager.c
│       └── CMakeLists.txt
│
├── CMakeLists.txt                 ← Ana proje CMake
└── sdkconfig.defaults             ← Varsayılan SDK yapılandırması
```

---

## Donanım Bağlantıları

### RC522 RFID (SPI)
| RC522 Pin | ESP32 GPIO |
|-----------|-----------|
| SDA (CS)  | GPIO 5    |
| SCK       | GPIO 18   |
| MOSI      | GPIO 23   |
| MISO      | GPIO 19   |
| RST       | GPIO 4    |
| 3.3V      | 3.3V      |
| GND       | GND       |

### SSD1306 OLED (I2C)
| OLED Pin | ESP32 GPIO |
|----------|-----------|
| SDA      | GPIO 21   |
| SCL      | GPIO 22   |
| VCC      | 3.3V      |
| GND      | GND       |

### LED'ler
| LED       | GPIO |
|-----------|------|
| Kırmızı   | GPIO 25 |
| Yeşil     | GPIO 26 |

---

## Kurulum



### 1. Projeyi Yapılandır
```bash
cd rfid_access_system
idf.py menuconfig
```

`menuconfig` içinde şu alanları düzenle:
- **RFID Erisim Sistemi Yapilandirmasi → Wi-Fi Ayarlari**: SSID ve şifre
- **RFID Erisim Sistemi Yapilandirmasi → MQTT Ayarlari**: Broker URI, istemci kimliği

### 2. Harici Bileşenleri Yükle (SSD1306)
```bash
idf.py add-dependency "nopnop2002/ssd1306"
```

### 3. Derle ve Yükle
```bash
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

---

## MQTT Mesaj Formatı

### Publish (ESP32 → Broker)
**Topic:** `rfid/access/request`
```json
{
  "device_id": "esp32_1",
  "card_id": "A1B2C3D4",
  "timestamp": 1710000000,
  "type": "entry"
}
```

### Subscribe (Broker → ESP32)
**Topic:** `rfid/access/response`
```json
{
  "card_id": "A1B2C3D4",
  "access": "granted"
}
```
veya
```json
{
  "card_id": "A1B2C3D4",
  "access": "denied"
}
```

---



## EventGroup Bitleri

| Bit | Anlamı |
|-----|--------|
| `WIFI_CONNECTED_BIT` (BIT0) | Wi-Fi bağlandı ve IP aldı |
| `WIFI_DISCONNECTED_BIT` (BIT1) | Wi-Fi koptu |
| `MQTT_CONNECTED_BIT` (BIT2) | MQTT broker bağlantısı aktif |
| `MQTT_DISCONNECTED_BIT` (BIT3) | MQTT bağlantısı koptu |
| `TIME_SYNCED_BIT` (BIT4) | NTP senkronizasyonu tamamlandı |
| `SYSTEM_READY_BIT` (BIT5) | Tüm servisler hazır (WiFi+MQTT+TIME) |
| `RFID_CARD_READ_BIT` (BIT6) | Kart okundu |
| `DOOR_OPEN_BIT` (BIT7) | Kapı açık simülasyonu |

---

## Task Listesi

| Task Adı | Öncelik | Yığın | Açıklama |
|----------|---------|-------|----------|
| `wifi_mgr` | 5 | 4096 | Wi-Fi init + ilk bağlantı (sonra silinir) |
| `wifi_chk` | 2 | 3072 | DNS canlılık kontrolü (15 sn'de bir) |
| `time_task` | 4 | 3072 | NTP senkronizasyonu |
| `mqtt_mgr` | 4 | 4096 | MQTT init (sonra silinir, sürücü devralır) |
| `rfid_task` | 5 | 4096 | RC522 kart okuma + debounce |
| `door_task` | 4 | 4096 | State machine + LED |
| `ui_task` | 3 | 3072 | OLED ekran güncelleme |
| `app_main` | 1 | — | Sistem izleme döngüsü |

---

## Fault Tolerance

- **Wi-Fi kopması**: `WIFI_DISCONNECTED_BIT` set, `SYSTEM_READY_BIT` temizlenir, `esp_wifi_connect()` otomatik yeniden dener.
- **MQTT kopması**: `MQTT_DISCONNECTED_BIT` set, `SYSTEM_READY_BIT` temizlenir, `disable_auto_reconnect=false` ile sürücü yeniden bağlanır.
- **NTP başarısız**: 10 sn sonra tekrar dener; `TIME_SYNCED_BIT` temizlenir.
- **MQTT yanıt yok**: 3 sn bekler, max 2 kez tekrar dener, sonra `ACCESS_DENIED`.
- **Watchdog**: 30 sn donma tespitinde `panic` + core dump.
- **Heap izleme**: `log_heap_info()` ile 30 sn'de bir minimum free heap loglanır.

---

## Notlar

- RC522 SPI sürücüsü bu projede sıfırdan yazılmıştır (harici bağımlılık yok).
- SSD1306 için `nopnop2002/ssd1306` veya `u8g2` bileşeni gereklidir.
- MQTT TLS için `esp_crt_bundle_attach` kullanılmıştır; manuel sertifika gerekmez.
- `Kconfig.projbuild` ile tüm parametreler `menuconfig` üzerinden yönetilebilir.