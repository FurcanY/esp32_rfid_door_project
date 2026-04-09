import os
import json
import time
import psycopg2
import paho.mqtt.client as mqtt
from datetime import datetime

# MQTT Config (Can be overridden by env vars)
MQTT_BROKER = os.getenv("MQTT_BROKER", "mqtt.furkanio.xyz")
MQTT_PORT = int(os.getenv("MQTT_PORT", 443))
MQTT_USER = os.getenv("MQTT_USER", "furkan_test")
MQTT_PASS = os.getenv("MQTT_PASS", "12345678")
MQTT_TOPIC_REQ = "rfid/access/request"
MQTT_TOPIC_RES = "rfid/access/response"

# Postgres Config
DB_HOST = os.getenv("DB_HOST", "db")
DB_PORT = os.getenv("DB_PORT", "5432")
DB_USER = os.getenv("DB_USER", "rfid_user")
DB_PASSWORD = os.getenv("DB_PASSWORD", "rfid_password")
DB_NAME = os.getenv("DB_NAME", "rfid_db")

def get_db_connection():
    return psycopg2.connect(
        host=DB_HOST,
        port=DB_PORT,
        user=DB_USER,
        password=DB_PASSWORD,
        dbname=DB_NAME
    )

def init_db():
    retries = 5
    while retries > 0:
        try:
            conn = get_db_connection()
            cursor = conn.cursor()
            
            # Cards Tablosu
            cursor.execute('''
                CREATE TABLE IF NOT EXISTS cards (
                    card_id VARCHAR PRIMARY KEY,
                    owner_name VARCHAR,
                    is_active INTEGER DEFAULT 1
                )
            ''')
            
            # Logs Tablosu (direction sütunu eklendi)
            cursor.execute('''
                CREATE TABLE IF NOT EXISTS logs (
                    id SERIAL PRIMARY KEY,
                    device_id VARCHAR,
                    card_id VARCHAR,
                    timestamp BIGINT,
                    direction INTEGER DEFAULT 0, -- 0: Giriş, 1: Çıkış
                    access_result VARCHAR,
                    created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
                )
            ''')
            
            # Mock data kontrolü
            cursor.execute('SELECT COUNT(*) FROM cards')
            if cursor.fetchone()[0] == 0:
                print("No cards found, inserting default test card '46C6D5B8' (furkan_test)", flush=True)
                cursor.execute("INSERT INTO cards (card_id, owner_name) VALUES ('46C6D5B8', 'furkan_test')")
            
            conn.commit()
            cursor.close()
            conn.close()
            print("Database initialized successfully with 'direction' support.", flush=True)
            return
        except psycopg2.OperationalError as e:
            print(f"Database not ready yet, retrying... ({e})", flush=True)
            time.sleep(2)
            retries -= 1

def log_request(device_id, card_id, req_timestamp, result, direction):
    try:
        conn = get_db_connection()
        cursor = conn.cursor()
        # SQL sorgusuna direction eklendi
        cursor.execute(
            "INSERT INTO logs (device_id, card_id, timestamp, access_result, direction) VALUES (%s, %s, %s, %s, %s)",
            (device_id, card_id, req_timestamp, result, direction)
        )
        conn.commit()
        cursor.close()
        conn.close()
    except Exception as e:
        print(f"Error logging request: {e}", flush=True)



def check_access(card_id):
    try:
        conn = get_db_connection()
        cursor = conn.cursor()
        cursor.execute("SELECT is_active FROM cards WHERE card_id = %s", (card_id,))
        row = cursor.fetchone()
        cursor.close()
        conn.close()
        
        if row and row[0] == 1:
            return True
    except Exception as e:
        print(f"Error checking access: {e}", flush=True)
    return False

def on_connect(client, userdata, flags, rc):
    if rc == 0:
        print(f"Connected to MQTT Broker {MQTT_BROKER}:{MQTT_PORT}!", flush=True)
        client.subscribe(MQTT_TOPIC_REQ)
        print(f"Subscribed to topic: {MQTT_TOPIC_REQ}", flush=True)
    else:
        print(f"Failed to connect, return code {rc}", flush=True)


def on_message(client, userdata, msg):
    try:
        data = json.loads(msg.payload.decode('utf-8'))
        device_id = data.get("device_id", "unknown")
        card_id = data.get("card_id", "")
        req_timestamp = data.get("timestamp", 0)
        direction = data.get("direction", 0) # Eğer gelmezse varsayılan 0 (giriş)
        
        is_granted = check_access(card_id)
        result_str = "GRANTED" if is_granted else "DENIED"
        
        # Loglama fonksiyonuna direction gönderiyoruz
        log_request(device_id, card_id, req_timestamp, result_str, direction)
        
        response = {"card_id": card_id, "access": result_str}
        client.publish(MQTT_TOPIC_RES, json.dumps(response))
        
    except Exception as e:
        print(f"Error: {e}", flush=True)



def main():
    init_db()
    
    # Use WebSockets for Port 443 wss:// connection
    client = mqtt.Client(transport="websockets")
    
    # Set TLS (Required for port 443 / WSS)
    client.tls_set()
    
    client.username_pw_set(MQTT_USER, MQTT_PASS)
    client.on_connect = on_connect
    client.on_message = on_message
    
    print(f"Connecting to {MQTT_BROKER}:{MQTT_PORT}...", flush=True)
    try:
        client.connect(MQTT_BROKER, MQTT_PORT, 60)
        client.loop_forever()
    except Exception as e:
        print(f"MQTT Connection error: {e}", flush=True)

if __name__ == "__main__":
    main()
