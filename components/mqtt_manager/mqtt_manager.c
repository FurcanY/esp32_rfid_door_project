#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "mqtt_client.h"

#include "mqtt_manager.h"
#include "system_events.h"

static const char *TAG = "MQTT_MANAGER";

// ---------------------------------------------------------------------------
// Modül özel durum
// ---------------------------------------------------------------------------
static esp_mqtt_client_handle_t s_mqtt_client = NULL;
static volatile bool s_mqtt_connected = false;

/** Son gelen yanıt ve erişim mutex'i */
static mqtt_access_response_t s_last_response = {0};
static SemaphoreHandle_t s_response_mutex = NULL;
static uint8_t s_mqtt_retry_count = 0;

// ---------------------------------------------------------------------------
// JSON Yardımcısı
// ---------------------------------------------------------------------------

/**
 * @brief Subscribe edilen topic'ten gelen JSON yanıtını ayrıştırır.
 *
 * Beklenen format: { "card_id": "XXXX", "access": "granted" | "denied" }
 */
static void parse_access_response(const char *json_str, int len) {
  // Static buffer for fragment-free parsing
  char buf[256];
  if (len >= sizeof(buf)) {
    ESP_LOGE(TAG, "JSON verisi cok buyuk, parse edilmedi.");
    return;
  }
  memcpy(buf, json_str, len);
  buf[len] = '\0';

  cJSON *root = cJSON_Parse(buf);

  if (!root) {
    ESP_LOGE(TAG, "JSON parse hatası: %s", cJSON_GetErrorPtr());
    return;
  }

  cJSON *card_id_j = cJSON_GetObjectItem(root, "card_id");
  cJSON *access_j = cJSON_GetObjectItem(root, "access");

  if (cJSON_IsString(card_id_j) && cJSON_IsString(access_j)) {
    xSemaphoreTake(s_response_mutex, portMAX_DELAY);

    strncpy(s_last_response.card_id, card_id_j->valuestring,
            sizeof(s_last_response.card_id) - 1);
    s_last_response.card_id[sizeof(s_last_response.card_id) - 1] = '\0';

    s_last_response.access_granted =
        (strcasecmp(access_j->valuestring, "granted") == 0);
    s_last_response.valid = true;

    xSemaphoreGive(s_response_mutex);

    // RFID task'ına yanıt geldiğini bildir
    // (Yanıtı bekleyen task xEventGroupWaitBits ile uyandırılabilir;
    //  bu örnekte polling ile kontrol ediliyor.)

    ESP_LOGI(TAG, "Erişim yanıtı: card_id=%s, access=%s",
             s_last_response.card_id,
             s_last_response.access_granted ? "ONAYLANDI" : "REDDEDİLDİ");
  } else {
    ESP_LOGW(TAG, "Eksik JSON alanı: card_id veya access");
  }

  cJSON_Delete(root);
}

// ---------------------------------------------------------------------------
// MQTT Olay Yöneticisi
// ---------------------------------------------------------------------------

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data) {
  esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

  switch ((esp_mqtt_event_id_t)event_id) {

  // ---------------------------------------------------------------- //
  case MQTT_EVENT_CONNECTED:
    s_mqtt_connected = true;
    s_mqtt_retry_count = 0;
    system_events_set(MQTT_CONNECTED_BIT);
    system_events_clear(MQTT_DISCONNECTED_BIT);

    ESP_LOGI(TAG, "MQTT broker'a bağlandı.");

    // Yanıt topic'ine abone ol
    esp_mqtt_client_subscribe(s_mqtt_client, MQTT_TOPIC_ACCESS_RESPONSE, 1);
    ESP_LOGI(TAG, "Topic subscribe edildi: %s", MQTT_TOPIC_ACCESS_RESPONSE);
    break;

  // ---------------------------------------------------------------- //
  case MQTT_EVENT_DISCONNECTED:
    s_mqtt_connected = false;
    system_events_clear(MQTT_CONNECTED_BIT);
    system_events_set(MQTT_DISCONNECTED_BIT);

    s_mqtt_retry_count++;
    ESP_LOGW(TAG, "MQTT bağlantısı kesildi. Yeniden bağlanılıyor... Retry: %d", s_mqtt_retry_count);
    
    if (s_mqtt_retry_count > 5) {
        ESP_LOGE(TAG, "MQTT çok fazla koptu. WiFi yeniden başlatılıyor...");
        esp_wifi_disconnect();
        s_mqtt_retry_count = 0;
    }
    break;

  // ---------------------------------------------------------------- //
  case MQTT_EVENT_DATA:
    ESP_LOGI(TAG, "Veri alındı | Topic: %.*s | Uzunluk: %d byte",
             event->topic_len, event->topic, event->data_len);

    // Sadece beklenen topic'ten gelen verileri işle
    if (event->topic_len > 0 &&
        strncmp(event->topic, MQTT_TOPIC_ACCESS_RESPONSE, event->topic_len) ==
            0) {
      parse_access_response(event->data, event->data_len);
    }
    break;

  // ---------------------------------------------------------------- //
  case MQTT_EVENT_ERROR:
    ESP_LOGE(TAG, "MQTT hatası: tip=%d", event->error_handle->error_type);
    if (event->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
      ESP_LOGE(TAG, "TCP/TLS hata kodu: 0x%x",
               event->error_handle->esp_tls_last_esp_err);
    }
    break;

  // ---------------------------------------------------------------- //
  case MQTT_EVENT_PUBLISHED:
    ESP_LOGD(TAG, "Mesaj yayınlandı (msg_id=%d)", event->msg_id);
    break;

  // ---------------------------------------------------------------- //
  case MQTT_EVENT_SUBSCRIBED:
    ESP_LOGI(TAG, "Subscribe başarılı (msg_id=%d)", event->msg_id);
    break;

  default:
    break;
  }
}

// ---------------------------------------------------------------------------
// Task: MQTT Yönetici
// ---------------------------------------------------------------------------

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

// ---------------------------------------------------------------------------
// Dışa Açık API
// ---------------------------------------------------------------------------

void mqtt_manager_start_task(void) {
  if (!s_response_mutex) {
    s_response_mutex = xSemaphoreCreateMutex();
  }

  BaseType_t ret =
      xTaskCreate(mqtt_manager_task, "mqtt_mgr", 4096, NULL, 4, NULL);
  if (ret != pdPASS) {
    ESP_LOGE(TAG, "mqtt_manager_task oluşturulamadı!");
  }
}

bool mqtt_manager_publish_access_request(const char *card_id,
                                         time_t timestamp,
                                         int direction) { // Parametre eklendi
  static int64_t s_last_pub_ms = 0;
  int64_t now_ms = esp_timer_get_time() / 1000LL;
  
  if (now_ms - s_last_pub_ms < 200) {
      ESP_LOGW(TAG, "Rate limit: Publish iptal edildi.");
      return false;
  }
  s_last_pub_ms = now_ms;

  mqtt_manager_clear_response();

  if (!s_mqtt_connected || !s_mqtt_client) {
    ESP_LOGW(TAG, "MQTT bağlı değil; publish yapılamadı.");
    return false;
  }

  // JSON mesajı oluştur - direction alanı eklendi
  char payload[256];
  snprintf(payload, sizeof(payload),
           "{"
           "\"device_id\":\"%s\","
           "\"card_id\":\"%s\","
           "\"timestamp\":%lld,"
           "\"direction\":%d" // Buraya yön bilgisi geliyor (0 veya 1)
           "}",
           CONFIG_MQTT_DEVICE_ID, card_id, (long long)timestamp, direction);

  int msg_id =
      esp_mqtt_client_publish(s_mqtt_client, MQTT_TOPIC_ACCESS_REQUEST, payload,
                              0, // uzunluk (0 = strlen kullan)
                              1, // QoS 1
                              0  // retain = false
      );

  if (msg_id < 0) {
    ESP_LOGE(TAG, "Publish başarısız!");
    return false;
  }

  ESP_LOGI(TAG, "Publish OK | direction=%d | payload=%s", direction, payload);
  return true;
}

bool mqtt_manager_get_response(mqtt_access_response_t *out) {
  if (!out || !s_response_mutex)
    return false;

  xSemaphoreTake(s_response_mutex, portMAX_DELAY);
  bool has_data = s_last_response.valid;
  if (has_data) {
    *out = s_last_response;
    s_last_response.valid = false; // Okundu olarak işaretle
  }
  xSemaphoreGive(s_response_mutex);

  return has_data;
}

void mqtt_manager_clear_response(void) {
    if (!s_response_mutex) return;
    xSemaphoreTake(s_response_mutex, portMAX_DELAY);
    s_last_response.valid = false;
    memset(s_last_response.card_id, 0, sizeof(s_last_response.card_id));
    xSemaphoreGive(s_response_mutex);
}

bool mqtt_manager_is_connected(void) { return s_mqtt_connected; }