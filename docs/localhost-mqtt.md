# localhost mqtt

localhostta backend ve mqtt kurup test etmek istersek dikkat etmemiz gereken şeyler vardır:

ilk olarak linux ve esp32 aynı ağda olmalı. bunun için telefonumu hotspot olarak kullanıyorum

PC IP adresini doğrula (hotspot ağındaki):

- Terminalde: hostname -I (senin verdiğin IP'ler)
- Hotspot ağındaki IP genellikle 10.x.x.x veya 192.168.x.x olur.
- Senin IP'lerin arasında 10.180.210.177 muhtemelen hotspot IP'si (mobil veri değil).
- ESP32'de idf.py menuconfig aç:

- RFID Erisim Sistemi Yapilandirmasi → MQTT Ayarlari → MQTT Broker URI
- Değeri: mqtt://10.180.210.177:1883 olarak ayarla.
- Diğer ayarlar (anonim local broker için):
- MQTT_USERNAME: Boş bırak
- MQTT_PASSWORD: Boş bırak
- MQTT_CLIENT_ID: esp32_furkan (varsayılan)
- MQTT_DEVICE_ID: esp32_1 (varsayılan)
- ESP32'yi yeniden build et ve flash et:

idf.py build
idf.py flash
Test et:

ESP32'yi hotspot'a bağla
Backend loglarında ESP32'nin bağlandığını gör: New client connected from ...

## MQTT Verilerini görme

MQTT verilerini görmek için bilgisayarınıza mqtt explorer yükleyin.
connection kısmına şu bilgileri girin:
name : localhsot
protocol: mqtt://
host: localhost
port: 1883
username: boş
password: boş

sonra `connect` basın ve esp32 ile kart okutun.
log dosyalarını `rfid/access/request` ve `rfid/access/response` kısmında göreceksiniz.

## Normalde mqtt ve esp32 erişimi

```c
static void mqtt_manager_task(void *pvParameters) {
  ESP_LOGI(TAG, "MQTT Manager Task başlatıldı. Wi-Fi bekleniyor...");

  // Wi-Fi bağlantısını bekle
  xEventGroupWaitBits(system_event_group, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE,
                      portMAX_DELAY);

  ESP_LOGI(TAG, "Wi-Fi hazır. MQTT başlatılıyor...");

  // MQTT istemci yapılandırması
  esp_mqtt_client_config_t mqtt_cfg = {
      .broker =
          {
              .address.uri = CONFIG_MQTT_BROKER_URI,
              .verification =
                  {
                      .crt_bundle_attach = esp_crt_bundle_attach,
                      .skip_cert_common_name_check = false,
                  },
          },
      .credentials =
          {
              .client_id = CONFIG_MQTT_CLIENT_ID,
              .username = CONFIG_MQTT_USERNAME,
              .authentication.password = CONFIG_MQTT_PASSWORD,
          },
      .network =
          {
              .timeout_ms = MQTT_CONNECT_TIMEOUT_MS,
              .disable_auto_reconnect = false,
          },
      .session =
          {
              .keepalive = MQTT_KEEPALIVE_SEC,
          },
  };

  s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
  if (!s_mqtt_client) {
    ESP_LOGE(TAG, "MQTT istemci oluşturulamadı!");
    vTaskDelete(NULL);
    return;
  }

  ESP_ERROR_CHECK(esp_mqtt_client_register_event(
      s_mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL));

  ESP_ERROR_CHECK(esp_mqtt_client_start(s_mqtt_client));

  ESP_LOGI(TAG, "MQTT istemci başlatıldı. Bağlantı bekleniyor...");

  // Mutex oluştur
  if (!s_response_mutex) {
    s_response_mutex = xSemaphoreCreateMutex();
  }

  // Task'ı sonlandır — artık MQTT sürücüsü ve event handler devralır
  vTaskDelete(NULL);
}

```

## localhost mqtt erişimi

```c
static void mqtt_manager_task(void *pvParameters) {
  ESP_LOGI(TAG, "MQTT Manager Task başlatıldı. Wi-Fi bekleniyor...");

  // Wi-Fi bağlantısını bekle
  xEventGroupWaitBits(system_event_group, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE,
                      portMAX_DELAY);

  ESP_LOGI(TAG, "Wi-Fi hazır. MQTT başlatılıyor...");

  // MQTT istemci yapılandırması
  esp_mqtt_client_config_t mqtt_cfg = {
      .broker =
          {
              .address.uri = CONFIG_MQTT_BROKER_URI,
              // No SSL for local broker
              // .verification =
              //     {
              //         .crt_bundle_attach = esp_crt_bundle_attach,
              //         .skip_cert_common_name_check = false,
              //     },
          },
      .credentials =
          {
              .client_id = CONFIG_MQTT_CLIENT_ID,
              // No username/password for local anonymous connection
              // .username = CONFIG_MQTT_USERNAME,
              // .authentication.password = CONFIG_MQTT_PASSWORD,
          },
      .network =
          {
              .timeout_ms = MQTT_CONNECT_TIMEOUT_MS,
              .disable_auto_reconnect = false,
          },
      .session =
          {
              .keepalive = MQTT_KEEPALIVE_SEC,
          },
  };

  s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
  if (!s_mqtt_client) {
    ESP_LOGE(TAG, "MQTT istemci oluşturulamadı!");
    vTaskDelete(NULL);
    return;
  }

  ESP_ERROR_CHECK(esp_mqtt_client_register_event(
      s_mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL));

  ESP_ERROR_CHECK(esp_mqtt_client_start(s_mqtt_client));

  ESP_LOGI(TAG, "MQTT istemci başlatıldı. Bağlantı bekleniyor...");

  // Mutex oluştur
  if (!s_response_mutex) {
    s_response_mutex = xSemaphoreCreateMutex();
  }

  // Task'ı sonlandır — artık MQTT sürücüsü ve event handler devralır
  vTaskDelete(NULL);
}

```