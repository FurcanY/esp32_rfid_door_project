## mqtt haberlesme

mqtt haberlesme veri tipi şu şekildedir.

```bash
{"device_id":"esp32_test","card_id":"F9A50307","timestamp":1775720532,"direction":0}
```

bu esp32 üzerinden backend'e gönderilen veri tipidir.

backend'den geri dönen veri ise şu şekildedir:
```bash
{"card_id": "F9A50307", "access": "DENIED"}
```

## veri tipi

rfid_manager.h içerisinde esp32'nin kullandığı yapı şu şekildedir:

```c
/**
 * @brief RFID kart okuma sonucu (queue'dan geçen mesaj)
 */
typedef struct {
  char uid_str[RFID_UID_STR_LEN]; ///< "A1B2C3D4" formatında UID
  uint8_t uid_len;                ///< UID byte sayısı
  int64_t read_time_ms;           ///< esp_timer_get_time() / 1000 (ms)
  int direction;                  ///< 0: Giriş, 1: Çıkış
} rfid_card_event_t;

```

Şu anda giriş için esp32 kullanım senaryosunu deniyoruz.
