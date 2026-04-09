## PROMPT

bu projeyi ilk oluştururken kullanılan prompt'u saklamak istiyorum.

```bash
ESP32 (ESP-IDF) kullanarak modüler, event-driven ve fault-tolerant bir RFID geçiş sistemi geliştirmek istiyorum.
Donanımlar:

ESP32-WROOM32D
RFID-RC522
SSD1306 OLED (I2C)
1x Kırmızı LED, 1x Yeşil LED
Proje Gereksinimleri:

Sistem açıldığında:
WiFi bağlantısı kurulmalı
NTP üzerinden gerçek zaman (timestamp) alınmalı
MQTT broker bağlantısı kurulmalı
Tüm bağlantılar EventGroup ile yönetilmeli
EventGroup bitleri:
WIFI_CONNECTED_BIT
MQTT_CONNECTED_BIT
TIME_SYNCED_BIT
SYSTEM_READY_BIT (WIFI + MQTT + TIME varsa set edilir)
Zaman Yönetimi:
WiFi bağlantısından sonra SNTP (pool.ntp.org) ile zaman alınmalı
Zaman alınmadan sistem işlem yapmamalı
time() ile Unix timestamp üretilmeli
localtime ile insan okunabilir formata çevrilmeli
LCD ekranda sürekli güncel saat gösterilmeli (debug amaçlı)
Eğer WiFi, MQTT veya Time senkronizasyonu koparsa:
SYSTEM_READY_BIT temizlenmeli
ilgili task durmalı
reconnect mekanizması çalışmalı (retry + exponential backoff)
Sistem modüler olmalı (ESP-IDF components):
wifi_manager
mqtt_manager
rfid_manager
door_manager
ui_manager (LCD + LED)
system_event
data_model
time_manager (NTP senkronizasyonu için)
RFID senaryosu:
Kart okutulduğunda UID alınmalı
Aynı kart 2-3 saniye içinde tekrar okunursa ignore edilmeli (debounce)
Veri Queue üzerinden aktarılmalı:
rfid_task → queue
mqtt_task → publish
MQTT veri formatı JSON olmalı:
Publish:
{
"device_id": "esp32_1",
"card_id": "XXXX",
"timestamp": ,
"type": "entry"
}
Subscribe response:
{
"card_id": "XXXX",
"access": "granted" | "denied"
}
State machine kullanılmalı:
IDLE
CARD_READ
MQTT_PUBLISH
WAIT_RESPONSE (timeout: 3sn)
ACCESS_GRANTED
ACCESS_DENIED
DOOR_OPEN
ERROR
MQTT response timeout:
3 saniye bekle
gelmezse retry (max 2)
yine gelmezse ACCESS_DENIED
UI davranışı:
LCD:
"Kart Okundu"
"Erisim Onaylandi" / "Reddedildi"
Sürekli saat gösterimi (HH:MM:SS)
LED:
Red → Green geçiş (2 sn) = kapı açıldı simülasyonu
Red = hata / reddedildi
Task yapısı:
wifi_task
time_task (NTP sync)
mqtt_task
rfid_task
door_task
ui_task
Stabilite:
watchdog kullanılmalı
heap leak olmamalı
reconnect exponential backoff
Kod:
ESP-IDF uyumlu olmalı
her component ayrı .c/.h
event-driven yapı kullanılmalı
FreeRTOS queue ve event group kullanılmalı
Ek:
logging (ESP_LOGI)
hata yönetimi
Bu sistem için:

Component bazlı klasör yapısı
Her component için örnek .c/.h dosyası
Ana app_main akışı
State machine implementasyonu
Queue ve EventGroup kullanımı
NTP zaman senkronizasyon implementasyonu
LCD üzerinde saat gösterimi
detaylı ve production seviyesine yakın şekilde yaz.
```

