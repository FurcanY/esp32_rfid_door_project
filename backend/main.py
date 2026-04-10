import os
import json
import time
import ssl
import psycopg2
import paho.mqtt.client as mqtt

# --- AYARLAR ---
MQTT_BROKER = os.getenv("MQTT_BROKER", "mqtt.furkanio.xyz")
MQTT_PORT   = int(os.getenv("MQTT_PORT", 443))
MQTT_USER   = os.getenv("MQTT_USER", "admin") # Web sitendeki kullanıcı
MQTT_PASS   = os.getenv("MQTT_PASS", "12345678")

MQTT_TOPIC_REQ = "rfid/access/request"
MQTT_TOPIC_RES = "rfid/access/response"

DB_HOST = os.getenv("DB_HOST", "db")
DB_NAME = os.getenv("DB_NAME", "rfid_db")
DB_USER = os.getenv("DB_USER", "rfid_user")
DB_PASS = os.getenv("DB_PASSWORD", "rfid_password")

# --- VERİTABANI (2 TABLO - ESKİ USUL) ---

def get_db_connection():
    try:
        return psycopg2.connect(host=DB_HOST, database=DB_NAME, user=DB_USER, password=DB_PASS)
    except Exception as e:
        print(f"[DB] Hata: {e}", flush=True)
        return None

def init_db():
    print("[SYSTEM] DB başlatılıyor...", flush=True)
    time.sleep(5) # DB'nin ayağa kalkması için bekle
    conn = get_db_connection()
    if not conn: return
    cur = conn.cursor()
    
    # 1. Cards
    cur.execute('''CREATE TABLE IF NOT EXISTS cards (
        card_id VARCHAR PRIMARY KEY, owner_name VARCHAR, is_active INTEGER DEFAULT 1)''')
    # 2. Logs
    cur.execute('''CREATE TABLE IF NOT EXISTS logs (
        id SERIAL PRIMARY KEY, device_id VARCHAR, card_id VARCHAR, 
        timestamp BIGINT, direction INTEGER DEFAULT 0, 
        access_result VARCHAR, created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP)''')
    
    cur.execute('SELECT COUNT(*) FROM cards')
    if cur.fetchone()[0] == 0:
        cur.execute("INSERT INTO cards (card_id, owner_name) VALUES ('46C6D5B8', 'furkan_test')")
    
    conn.commit()
    cur.close()
    conn.close()
    print("[SYSTEM] DB hazır", flush=True)

# --- MQTT HANDLERS ---

def on_connect(client, userdata, flags, rc):
    if rc == 0:
        print("[MQTT] BAĞLANDI!", flush=True)
        client.subscribe(MQTT_TOPIC_REQ)
    else:
        print(f"[MQTT] Bağlantı reddedildi: {rc}", flush=True)

def on_message(client, userdata, msg):
    try:
        data = json.loads(msg.payload.decode())
        card_id = data.get("card_id", "")
        device_id = data.get("device_id", "unknown")
        ts = data.get("timestamp", 0)
        direction = data.get("direction", 0)

        conn = get_db_connection()
        cur = conn.cursor()
        cur.execute("SELECT is_active FROM cards WHERE card_id = %s", (card_id,))
        row = cur.fetchone()
        
        is_granted = (row and row[0] == 1)
        res_str = "GRANTED" if is_granted else "DENIED"

        cur.execute("INSERT INTO logs (device_id, card_id, timestamp, access_result, direction) VALUES (%s, %s, %s, %s, %s)",
                   (device_id, card_id, ts, res_str, direction))
        conn.commit()
        cur.close()
        conn.close()

        client.publish(MQTT_TOPIC_RES, json.dumps({"card_id": card_id, "access": res_str}))
        print(f"[ACCESS] {card_id} -> {res_str}", flush=True)
    except Exception as e:
        print(f"[ERR] Mesaj hatası: {e}", flush=True)

# --- MAIN ---

if __name__ == "__main__":
    init_db()

    # SENİN VERDİĞİN "BAĞLANAN" AYARLARIN BİREBİR AYNISI
    client = mqtt.Client(
        client_id="rfid-backend-clean",
        transport="websockets",
        protocol=mqtt.MQTTv311
    )

    client.ws_set_options(
        path="/", # Senin örneğindeki yol
        headers={
            "Host": MQTT_BROKER,
            "Origin": f"http://{MQTT_BROKER}",
            "User-Agent": "PythonMQTTBackend"
        }
    )

    # Senin örneğindeki SSL bypass ayarları
    client.tls_set(cert_reqs=ssl.CERT_NONE)
    client.tls_insecure_set(True)

    client.username_pw_set(MQTT_USER, MQTT_PASS)
    client.on_connect = on_connect
    client.on_message = on_message
    client.on_log = lambda c, u, l, b: print(f"[DEBUG] {b}", flush=True)

    print(f"[SYSTEM] {MQTT_BROKER} bağlanılıyor...", flush=True)
    while True:
        try:
            client.connect(MQTT_BROKER, MQTT_PORT, 60)
            break
        except Exception as e:
            print(f"[MQTT] Hata: {e}", flush=True)
            time.sleep(2)

    client.loop_forever()