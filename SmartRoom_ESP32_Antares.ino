#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <Keypad.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

/* ================= OLED ================= */
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);
bool oledOK = false;

/* ================= WIFI & ANTARES ================= */
const char* ssid = "ANTARES";
const char* password = "labiot2018";
const String origin = "a2cd8e3fc02e4b76:1d83b42cd013b445";

const String antares_get_control = "https://platform.antares.id:8443/~/antares-cse/antares-id/projek_smartroom/room_control/la";
const String antares_get_door    = "https://platform.antares.id:8443/~/antares-cse/antares-id/projek_smartroom/room_door/la";
const String antares_post_dht    = "https://platform.antares.id:8443/~/antares-cse/antares-id/projek_smartroom/room_monitoring?ty=4";
const String antares_post_door   = "https://platform.antares.id:8443/~/antares-cse/antares-id/projek_smartroom/room_door?ty=4";

/* ================= SENSOR & RELAY ================= */
#define DHTPIN 14
#define DHTTYPE DHT11
DHT dht(DHTPIN, DHTTYPE);

#define RELAY1 25
#define RELAY2 18
#define RELAY3 23

int r1State = 0, r2State = 0, r3State = 1; 
float suhuDisplay = 0, lembDisplay = 0;

/* ================= KEYPAD ================= */
const byte ROWS = 4;
const byte COLS = 3;
char keys[ROWS][COLS] = {{'1','2','3'},{'4','5','6'},{'7','8','9'},{'*','0','#'}};
byte rowPins[ROWS] = {13, 12, 32, 17};
byte colPins[COLS] = {26, 16, 33};
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

String correctPIN = "1234";
String inputPIN = "";
bool keypadActive = false;
unsigned long keypadLastInput = 0;
const unsigned long keypadTimeout = 5000;

/* ================= DISPLAY & TIMER ================= */
String oledMessage = "";
unsigned long oledMessageUntil = 0;
int screenPage = 0;
bool sendDoorFlag = false;

void showOLEDMessage(String msg, unsigned long duration = 2000) {
  oledMessage = msg;
  oledMessageUntil = millis() + duration;
}

/* ================= TASK 1: KEYPAD & OLED (CORE 1) ================= */
void TaskKeypad(void * pvParameters) {
  unsigned long lastPageSwitch = 0;
  for (;;) {
    char key = keypad.getKey();
    if (key != NO_KEY) {
      keypadActive = true;
      keypadLastInput = millis();
      
      if (key == '*') {
        inputPIN = "";
        showOLEDMessage("PIN DIHAPUS", 1500);
      } else if (key == '#') {
        if (inputPIN == correctPIN) {
          r3State = 0;
          digitalWrite(RELAY3, HIGH);
          showOLEDMessage("PINTU TERBUKA", 3000);
          sendDoorFlag = true; 
        } else {
          showOLEDMessage("PIN SALAH", 3000);
        }
        inputPIN = "";
        keypadActive = false;
      } else {
        inputPIN += key;
        String mask = "";
        for (int i = 0; i < inputPIN.length(); i++) mask += "*";
        showOLEDMessage("PIN : " + mask, 3000);
      }
    }

    // Timeout Keypad
    if (keypadActive && (millis() - keypadLastInput > keypadTimeout)) {
      keypadActive = false;
      inputPIN = "";
      showOLEDMessage("INPUT DIBATALKAN", 2000);
    }

    // Switch Page setiap 3 detik (Hanya jika keypad tidak aktif)
    if (!keypadActive && (millis() - lastPageSwitch > 3000)) {
      screenPage = !screenPage;
      lastPageSwitch = millis();
    }

    updateOLED();
    vTaskDelay(50 / portTICK_PERIOD_MS);
  }
}

/* ================= TASK 2: ANTARES & SENSOR (CORE 0) ================= */
void TaskAntares(void * pvParameters) {
  unsigned long lastPostDHT = 0;
  unsigned long lastGet = 0;

  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      if (sendDoorFlag) {
        sendDoorStatus(0);
        sendDoorFlag = false;
      }

      if (!keypadActive && (millis() - lastGet > 4000)) {
        getRelayControl();
        getDoorControl();
        lastGet = millis();
      }
      
      if (millis() - lastPostDHT > 20000) {
        sendDHT();
        lastPostDHT = millis();
      }
    }
    vTaskDelay(200 / portTICK_PERIOD_MS); 
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY1, OUTPUT);
  pinMode(RELAY2, OUTPUT);
  pinMode(RELAY3, OUTPUT);
  digitalWrite(RELAY1, LOW);
  digitalWrite(RELAY2, LOW);
  digitalWrite(RELAY3, LOW);

  dht.begin();
  if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    oledOK = true;
    display.clearDisplay();
    display.display();
  }

  WiFi.begin(ssid, password);
  showOLEDMessage("SMART ROOM READY", 2000);

  xTaskCreatePinnedToCore(TaskKeypad, "TaskKeypad", 4096, NULL, 3, NULL, 1);
  xTaskCreatePinnedToCore(TaskAntares, "TaskAntares", 8192, NULL, 1, NULL, 0);
}

void loop() { vTaskDelete(NULL); }

/* ================= FUNGSI HTTP ================= */

void getRelayControl() {
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http;
  if (http.begin(client, antares_get_control)) {
    http.setTimeout(1000);
    http.addHeader("X-M2M-Origin", origin);
    if (http.GET() > 0) {
      StaticJsonDocument<1024> doc;
      deserializeJson(doc, http.getString());
      StaticJsonDocument<256> d;
      deserializeJson(d, doc["m2m:cin"]["con"].as<String>());
      r1State = d["relay1"];
      r2State = d["relay2"];
      digitalWrite(RELAY1, r1State ? HIGH : LOW);
      digitalWrite(RELAY2, r2State ? HIGH : LOW);
    }
    http.end();
  }
}

void getDoorControl() {
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http;
  if (http.begin(client, antares_get_door)) {
    http.setTimeout(1000);
    http.addHeader("X-M2M-Origin", origin);
    if (http.GET() > 0) {
      StaticJsonDocument<1024> doc;
      deserializeJson(doc, http.getString());
      StaticJsonDocument<128> d;
      deserializeJson(d, doc["m2m:cin"]["con"].as<String>());
      r3State = d["relay3"];
      digitalWrite(RELAY3, r3State == 0 ? HIGH : LOW);
    }
    http.end();
  }
}

void sendDHT() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (isnan(t) || isnan(h)) return;
  suhuDisplay = t; lembDisplay = h;
  
  String con = "{\"suhu\":" + String(t) + ",\"kelembapan\":" + String(h) + "}";
  String payload = "{\"m2m:cin\":{\"con\":\"" + con + "\"}}";
  
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http;
  if (http.begin(client, antares_post_dht)) {
    http.setTimeout(1500);
    http.addHeader("X-M2M-Origin", origin);
    http.addHeader("Content-Type", "application/json;ty=4");
    http.POST(payload);
    http.end();
  }
}

void sendDoorStatus(int status) {
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http;
  String con = "{\\\"relay3\\\":" + String(status) + "}";
  String payload = "{\"m2m:cin\":{\"con\":\"" + con + "\"}}";
  if (http.begin(client, antares_post_door)) {
    http.setTimeout(1500);
    http.addHeader("X-M2M-Origin", origin);
    http.addHeader("Content-Type", "application/json;ty=4");
    http.POST(payload);
    http.end();
  }
}

/* ================= OLED (TAMPILAN PERSIS REQUEST) ================= */
void updateOLED() {
  if (!oledOK) return;
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  if (oledMessage != "" && millis() < oledMessageUntil) {
    display.setCursor(18, 28);
    display.print(oledMessage);
    display.display();
    return;
  }

  oledMessage = ""; 

  display.setCursor(8, 0);
  display.print(screenPage == 0 ? "SMART ROOM MONITOR" : "SMART ROOM CONTROL");
  display.drawLine(0, 10, 127, 10, SSD1306_WHITE);

  if (screenPage == 0) {
    display.setCursor(0, 26);
    display.print("Suhu : "); display.print(suhuDisplay, 1);
    display.setCursor(0, 40);
    display.print("Lemb : "); display.print(lembDisplay, 1);
  } else {
    display.setCursor(0, 26);
    display.print("Lampu : "); display.print(r1State ? "ON" : "OFF");
    display.setCursor(0, 40);
    display.print("AC    : "); display.print(r2State ? "ON" : "OFF");
    display.setCursor(0, 52);
    display.print("Pintu : "); display.print(r3State == 0 ? "OPEN" : "LOCK");
  }

  display.display();
}
