"""
RFID Merkezi Erişim Sistemi — Backend
======================================
PostgreSQL + MQTT (WSS/TLS) üzerinden çalışan, 20+ ESP32 cihazını
merkezi olarak yöneten erişim kontrol sunucusu.

Mimari:
  - on_connect     : Config ve access request topic'lerini subscribe eder
  - on_message     : Gelen mesajı ilgili handler'a yönlendirir
  - handle_config  : MAC → door_id/direction eşleşmesini döner
  - handle_access  : INNER JOIN ile yetki kontrolü yapar, log kaydeder

Topic Akışı:
  [Handshake]
    ESP32 Publish  → rfid/config/request        {mac}
    Server Publish → rfid/config/response/{MAC} {door_id, direction, status}

  [Erişim]
    ESP32 Publish  → rfid/access/request         {device_id, card_id, door_id, timestamp, direction}
    Server Publish → rfid/{door_id}/access/response {card_id, access}
"""

import json
import logging
import os
import ssl
import sys
import time
from contextlib import contextmanager

import psycopg2
import psycopg2.pool
import paho.mqtt.client as mqtt

# EKLENEN KISIM: dotenv kütüphanesi
from dotenv import load_dotenv

# .env dosyasını bul ve içindeki değişkenleri sisteme yükle
load_dotenv()

# ---------------------------------------------------------------------------
# Loglama
# ---------------------------------------------------------------------------
logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
    datefmt="%Y-%m-%d %H:%M:%S",
    stream=sys.stdout,
)
log = logging.getLogger("rfid_backend")

# ---------------------------------------------------------------------------
# Yapılandırma (Artık doğrudan .env dosyasından çekiliyor)
# ---------------------------------------------------------------------------
MQTT_BROKER = os.getenv("MQTT_BROKER", "mqtt")
MQTT_PORT   = int(os.getenv("MQTT_PORT", 000))
MQTT_USER   = os.getenv("MQTT_USER",  "test")
MQTT_PASS   = os.getenv("MQTT_PASS",  "test")

DB_HOST = os.getenv("DB_HOST", "db")
DB_NAME = os.getenv("DB_NAME", "db")
DB_USER = os.getenv("DB_USER", "user")
DB_PASS = os.getenv("DB_PASSWORD", "pass")

# Topic sabitleri
TOPIC_CONFIG_REQUEST  = "rfid/config/request"
TOPIC_ACCESS_REQUEST  = "rfid/access/request"

# Duplicate kontrolü: Son gönderilen erişim isteklerinin kaydı
# Format: (door_id, card_id, timestamp_sec) -> timestamp_sec
_last_requests_cache = {}  # Hızlı kontrol için
DUPLICATE_WINDOW_SEC = 3   # 3 saniye içindeki duplicateleri filtrele

# ---------------------------------------------------------------------------
# Veritabanı: Bağlantı Havuzu
# ---------------------------------------------------------------------------
_db_pool: psycopg2.pool.ThreadedConnectionPool | None = None


def init_db_pool() -> None:
    """
    Yeniden deneme mantığı ile PostgreSQL bağlantı havuzunu oluşturur.
    Uygulama başlangıcında çağrılır.
    """
    global _db_pool
    max_attempts = 10

    for attempt in range(1, max_attempts + 1):
        try:
            _db_pool = psycopg2.pool.ThreadedConnectionPool(
                minconn=2,
                maxconn=10,
                host=DB_HOST,
                database=DB_NAME,
                user=DB_USER,
                password=DB_PASS,
                connect_timeout=5,
            )
            log.info("DB bağlantı havuzu oluşturuldu (%s/%s).", DB_HOST, DB_NAME)
            return
        except psycopg2.OperationalError as e:
            log.warning("DB bağlantısı başarısız (deneme %d/%d): %s",
                        attempt, max_attempts, e)
            time.sleep(3)

    log.critical("Veritabanına bağlanılamadı! Uygulama sonlandırılıyor.")
    sys.exit(1)


@contextmanager
def get_db():
    """
    Bağlantı havuzundan bir bağlantı alır, işlem bitince iade eder.
    Hata durumunda rollback yapar.

    Kullanım:
        with get_db() as (conn, cur):
            cur.execute(...)
    """
    conn = _db_pool.getconn()
    try:
        cur = conn.cursor()
        yield conn, cur
        conn.commit()
    except Exception:
        conn.rollback()
        raise
    finally:
        cur.close()
        _db_pool.putconn(conn)


# ---------------------------------------------------------------------------
# Veritabanı: Şema Oluşturma
# ---------------------------------------------------------------------------

def init_schema() -> None:
    """
    Tabloları ve varsayılan test verilerini oluşturur.
    CREATE TABLE IF NOT EXISTS kullandığı için güvenle tekrar çağrılabilir.
    """
    with get_db() as (conn, cur):
        # 1. Kullanıcı havuzu
        cur.execute("""
            CREATE TABLE IF NOT EXISTS cards (
                card_id    VARCHAR PRIMARY KEY,
                owner_name VARCHAR NOT NULL,
                is_active  INTEGER NOT NULL DEFAULT 1
            )
        """)

        # 2. Donanım envanteri
        cur.execute("""
            CREATE TABLE IF NOT EXISTS device_settings (
                mac_address VARCHAR PRIMARY KEY,
                door_id     VARCHAR UNIQUE NOT NULL,
                location    VARCHAR,
                direction   INTEGER NOT NULL DEFAULT 0
            )
        """)

        # 3. Yetki köprüsü (Many-to-Many) - is_active eklendi
        cur.execute("""
            CREATE TABLE IF NOT EXISTS permissions (
                card_id   VARCHAR NOT NULL REFERENCES cards(card_id)             ON DELETE CASCADE,
                door_id   VARCHAR NOT NULL REFERENCES device_settings(door_id)   ON DELETE CASCADE,
                is_active INTEGER NOT NULL DEFAULT 1,
                PRIMARY KEY (card_id, door_id)
            )
        """)

        # 4. Denetim izleri
        cur.execute("""
            CREATE TABLE IF NOT EXISTS logs (
                id            SERIAL PRIMARY KEY,
                door_id       VARCHAR NOT NULL,
                card_id       VARCHAR NOT NULL,
                timestamp     BIGINT,
                access_result VARCHAR NOT NULL,
                direction     INTEGER DEFAULT 0,
                created_at    TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                UNIQUE(door_id, card_id, timestamp, direction)
            )
        """)

        # Varsayılan test verileri (sadece boş DB'ye eklenir)
        cur.execute("SELECT COUNT(*) FROM cards")
        if cur.fetchone()[0] == 0:
            log.info("Test verileri ekleniyor...")
            cur.execute(
                "INSERT INTO cards (card_id, owner_name, is_active) VALUES (%s, %s, %s)",
                ("46C6D5B8", "Furkan Yildirim", 1)
            )
            cur.execute(
                "INSERT INTO cards (card_id, owner_name, is_active) VALUES (%s, %s, %s)",
                ("83CD5A3D", "Test User", 1)
            )
            # İnaktif bir kart örneği
            cur.execute(
                "INSERT INTO cards (card_id, owner_name, is_active) VALUES (%s, %s, %s)",
                ("AABBCCDD", "Inactive User", 0)
            )
            
            cur.execute(
                """INSERT INTO device_settings (mac_address, door_id, location, direction)
                   VALUES (%s, %s, %s, %s)""",
                ("28:05:A5:0E:16:5C", "kapi_14", "Ana_giris_kapi", 0)
            )
            
            # Aktif yetki
            cur.execute(
                "INSERT INTO permissions (card_id, door_id, is_active) VALUES (%s, %s, %s)",
                ("46C6D5B8", "kapi_14", 1)
            )
            # İnaktif yetki örneği (test için)
            cur.execute(
                "INSERT INTO permissions (card_id, door_id, is_active) VALUES (%s, %s, %s)",
                ("83CD5A3D", "kapi_14", 0)
            )

    log.info("DB şeması hazır.")


# ---------------------------------------------------------------------------
# MQTT Handler'ları
# ---------------------------------------------------------------------------
def is_duplicate_request(door_id: str, card_id: str, timestamp_sec: int) -> bool:
    """
    Aynı kapıdan aynı karttan kısa süre içinde gelen istekleri duplicate olarak işaretler.
    
    Args:
        door_id: Kapı ID'si
        card_id: Kart ID'si
        timestamp_sec: Kart okuması zamanı (saniye cinsinden, ESP32'den gelen)
    
    Returns:
        True: Duplicate → işleme alınmamalı
        False: Yeni istek → işleme alınabilir
    """
    global _last_requests_cache
    now_sec = int(time.time())
    
    # Cache key: (door_id, card_id)
    cache_key = (door_id, card_id)
    
    if cache_key in _last_requests_cache:
        last_ts = _last_requests_cache[cache_key]
        # Fark göz önüne alarak: ESP32 timestamp ile server zamanı senkron olmayabilir
        # Abs() kullanarak her iki yönde de kontrol yapalım
        time_diff = abs(now_sec - last_ts)
        if time_diff < DUPLICATE_WINDOW_SEC:
            log.debug("[DEDUP] Cache hit: door=%s, card=%s, diff=%d sn",
                     door_id, card_id, time_diff)
            return True
    
    _last_requests_cache[cache_key] = now_sec
    
    # Eski cache girdilerini temizle (bellek sızıntısını önle)
    if len(_last_requests_cache) > 1000:
        oldest_key = min(_last_requests_cache.keys(),
                        key=lambda k: _last_requests_cache[k])
        del _last_requests_cache[oldest_key]
    
    return False

def handle_config_request(client: mqtt.Client, data: dict) -> None:
    """
    Handshake isteğini işler.

    Giriş : { "mac": "AA:BB:CC:DD:EE:FF" }
    Yanıt : rfid/config/response/{MAC} → { "door_id", "direction", "status" }
    """
    mac = data.get("mac", "").strip().upper()
    if not mac:
        log.warning("[CONFIG] MAC adresi eksik.")
        return

    response_topic = f"rfid/config/response/{mac}"

    try:
        with get_db() as (_, cur):
            cur.execute(
                "SELECT door_id, direction FROM device_settings WHERE mac_address = %s",
                (mac,)
            )
            row = cur.fetchone()
    except Exception as e:
        log.error("[CONFIG] DB sorgu hatası: %s", e)
        client.publish(response_topic,
                       json.dumps({"status": "ERROR", "message": str(e)}))
        return

    if row:
        door_id, direction = row
        payload = json.dumps({
            "status":    "OK",
            "door_id":   door_id,
            "direction": direction,
        })
        client.publish(response_topic, payload, qos=1)
        log.info("[CONFIG] %s → door_id=%s, direction=%d", mac, door_id, direction)
    else:
        client.publish(response_topic, json.dumps({"status": "UNREGISTERED"}), qos=1)
        log.warning("[CONFIG] %s kayıtlı değil!", mac)


def handle_access_request(client: mqtt.Client, data: dict) -> None:
    """
    Erişim isteğini işler.

    Giriş : { "device_id", "card_id", "door_id", "timestamp", "direction" }
    Yanıt : rfid/{door_id}/access/response → { "card_id", "access" }
    
    Yetki kontrolü: 
    - Kart aktif olmalı (cards.is_active = 1)
    - Yetki aktif olmalı (permissions.is_active = 1)
    """
    card_id   = data.get("card_id",   "").strip()
    door_id   = data.get("door_id",   "").strip()
    timestamp = data.get("timestamp", 0)
    direction = data.get("direction", 0)

    
    if not card_id or not door_id:
        log.warning("[ACCESS] Eksik alan: card_id=%s, door_id=%s", card_id, door_id)
        return

    # DUPLICATE KONTROLÜ (in-memory cache — hızlı)
    if is_duplicate_request(door_id, card_id, timestamp):
        log.warning("[ACCESS] Duplicate istek filtrelendi: door=%s, card=%s, ts=%d",
                   door_id, card_id, timestamp)
        return

    response_topic = f"rfid/{door_id}/access/response"

    try:
        with get_db() as (conn, cur):
            # GÜNCELLENEN SORGU: Hem kart aktifliğini hem de yetki aktifliğini kontrol et
            cur.execute("""
                SELECT c.is_active, p.is_active
                FROM cards c
                INNER JOIN permissions p
                    ON c.card_id = p.card_id
                WHERE c.card_id = %s
                  AND p.door_id = %s
            """, (card_id, door_id))

            row = cur.fetchone()
            
            # Her iki is_active değeri de 1 olmalı
            is_granted = bool(row and row[0] == 1 and row[1] == 1)
            result_str = "GRANTED" if is_granted else "DENIED"

            # Denetim kaydı (son 5 saniye içinde aynı log varsa skip et)
            # Bu SQL-level check ile container restart'ta bile duplicate'ler önlenir
            cur.execute("""
                INSERT INTO logs (door_id, card_id, timestamp, access_result, direction)
                SELECT %s, %s, %s, %s, %s
                WHERE NOT EXISTS (
                    SELECT 1 FROM logs 
                    WHERE door_id = %s 
                    AND card_id = %s 
                    AND ABS(timestamp - %s) <= 5  -- ±5 saniye içinde
                    AND direction = %s
                )
            """, (door_id, card_id, timestamp, result_str, direction,
                  door_id, card_id, timestamp, direction))
            
            # Loglama için ek detay
            if not is_granted and row:
                if row[0] != 1:
                    log.info("[ACCESS] Kart inaktif: %s", card_id)
                elif row[1] != 1:
                    log.info("[ACCESS] Yetki inaktif: card=%s, door=%s", card_id, door_id)

    except Exception as e:
        log.error("[ACCESS] DB hatası: %s", e)
        # Hata durumunda güvenli tarafta kal → DENIED
        client.publish(response_topic,
                       json.dumps({"card_id": card_id, "access": "DENIED"}),
                       qos=1)
        return

    client.publish(
        response_topic,
        json.dumps({"card_id": card_id, "access": result_str}),
        qos=1,
    )
    log.info("[ACCESS] door=%s | card=%s | %s | dir=%d",
             door_id, card_id, result_str, direction)


# ---------------------------------------------------------------------------
# MQTT Callbacks
# ---------------------------------------------------------------------------

def on_connect(client: mqtt.Client, userdata, flags, rc: int) -> None:
    if rc == 0:
        log.info("MQTT broker'a bağlandı.")
        client.subscribe(TOPIC_CONFIG_REQUEST,  qos=1)
        client.subscribe(TOPIC_ACCESS_REQUEST,  qos=1)
        log.info("Subscribe edildi: %s, %s",
                 TOPIC_CONFIG_REQUEST, TOPIC_ACCESS_REQUEST)
    else:
        log.error("MQTT bağlantısı reddedildi: rc=%d", rc)


def on_disconnect(client: mqtt.Client, userdata, rc: int) -> None:
    if rc != 0:
        log.warning("MQTT beklenmedik kopma (rc=%d). Yeniden bağlanılıyor...", rc)


def on_message(client: mqtt.Client, userdata, msg: mqtt.MQTTMessage) -> None:
    """
    Gelen MQTT mesajını topic'e göre ilgili handler'a yönlendirir.
    """
    try:
        data = json.loads(msg.payload.decode("utf-8"))
    except (json.JSONDecodeError, UnicodeDecodeError) as e:
        log.error("JSON decode hatası (topic=%s): %s", msg.topic, e)
        return

    log.debug("Mesaj | topic=%s | data=%s", msg.topic, data)

    if msg.topic == TOPIC_CONFIG_REQUEST:
        handle_config_request(client, data)

    elif msg.topic == TOPIC_ACCESS_REQUEST:
        handle_access_request(client, data)

    else:
        log.debug("Bilinmeyen topic: %s", msg.topic)


# ---------------------------------------------------------------------------
# MQTT Bağlantısı
# ---------------------------------------------------------------------------

def create_mqtt_client() -> mqtt.Client:
    """
    WSS (WebSocket over TLS) üzerinden çalışan MQTT istemcisini oluşturur.
    """
    client = mqtt.Client(
        client_id  = "rfid-backend",
        transport  = "websockets",
        protocol   = mqtt.MQTTv311,
    )
    client.ws_set_options(
        path    = "/",
        headers = {
            "Host":   MQTT_BROKER,
            "Origin": f"http://{MQTT_BROKER}",
        },
    )

    # TLS — prod ortamda sertifika doğrulaması aktif edilmeli
    tls_ctx = ssl.create_default_context()
    tls_ctx.check_hostname = False
    tls_ctx.verify_mode    = ssl.CERT_NONE  # TODO: prod'da sertifika ekle
    client.tls_set_context(tls_ctx)

    client.username_pw_set(MQTT_USER, MQTT_PASS)
    client.on_connect    = on_connect
    client.on_disconnect = on_disconnect
    client.on_message    = on_message

    return client


def connect_mqtt(client: mqtt.Client) -> None:
    """
    Yeniden deneme mantığı ile MQTT broker'a bağlanır.
    """
    log.info("MQTT broker'a bağlanılıyor: %s:%d", MQTT_BROKER, MQTT_PORT)

    while True:
        try:
            client.connect(MQTT_BROKER, MQTT_PORT, keepalive=60)
            return
        except Exception as e:
            log.error("MQTT bağlantı hatası: %s — 3 sn sonra tekrar deneniyor...", e)
            time.sleep(3)


# ---------------------------------------------------------------------------
# Giriş Noktası
# ---------------------------------------------------------------------------

if __name__ == "__main__":
    log.info("RFID Backend başlatılıyor...")

    # 1. DB bağlantı havuzu
    init_db_pool()

    # 2. Şema ve test verileri
    init_schema()

    # 3. MQTT istemcisi
    mqtt_client = create_mqtt_client()
    connect_mqtt(mqtt_client)

    log.info("Sistem hazır. Mesajlar dinleniyor...")

    # Engelleyici döngü — SIGTERM/SIGINT ile temiz kapanır
    try:
        mqtt_client.loop_forever()
    except KeyboardInterrupt:
        log.info("Kullanıcı tarafından durduruldu.")
    finally:
        mqtt_client.disconnect()
        if _db_pool:
            _db_pool.closeall()
        log.info("Backend kapatıldı.")