#include <WiFi.h>
#include <HTTPClient.h>
#include <esp_now.h>

// ===== CAU HINH WIFI & BACKEND =====
const char* WIFI_SSID = "Vnpt";
const char* WIFI_PASS = "12345678";
const char* API_BASE  = "http://172.20.10.2:8000";

// ===== PINOUT ESP32 #2: CUM BAI DO (4 O S1..S4) + 3 NUT MENU (TOAN BO BEN HANG TRAI) =====
const int TOTAL_SLOTS = 4;
const uint8_t IR_PINS[TOTAL_SLOTS] = {
  16,  // S1 -> RX2 (D16)
  17,  // S2 -> TX2 (D17)
  18,  // S3 -> D18
  19   // S4 -> D19
};

// 3 nut bam MENU gui khong day ESP-NOW sang ESP32 #1 (deu nam ben HANG TRAI)
#define BTN_UP_PIN    15   // Nut LEN   -> D15
#define BTN_DOWN_PIN   4   // Nut XUONG -> D4
#define BTN_OK_PIN    23   // Nut OK    -> D23

// Goi tin ESP-NOW (gui broadcast khong can nhap dia chi MAC)
typedef struct __attribute__((packed)) {
  uint8_t magic;       // 0xA5 de nhan dien dung goi tin Nhom 12
  uint8_t cmd;         // 0 = chi cap nhat slot, 1 = LEN, 2 = XUONG, 3 = OK
  uint8_t slots[5];    // 1 = co xe, 0 = trong
} ParkingPacket;

uint8_t broadcastAddr[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

bool slotOccupied[TOTAL_SLOTS] = {false, false, false, false};
bool lastRaw[TOTAL_SLOTS]      = {HIGH, HIGH, HIGH, HIGH};
unsigned long lastChangeMs[TOTAL_SLOTS] = {0, 0, 0, 0};
unsigned long lastPeriodicSendMs = 0;

struct ButtonEdge {
  uint8_t pin;
  bool lastStable;
  bool lastReading;
  unsigned long lastChangeMs;
};

ButtonEdge btnUp   = {BTN_UP_PIN, HIGH, HIGH, 0};
ButtonEdge btnDown = {BTN_DOWN_PIN, HIGH, HIGH, 0};
ButtonEdge btnOk   = {BTN_OK_PIN, HIGH, HIGH, 0};

bool pollButtonPressed(ButtonEdge &btn, unsigned long debounceMs = 120) {
  bool reading = digitalRead(btn.pin);
  unsigned long now = millis();
  if (reading != btn.lastReading) {
    btn.lastChangeMs = now;
    btn.lastReading = reading;
  }
  if ((now - btn.lastChangeMs) >= debounceMs && reading != btn.lastStable) {
    btn.lastStable = reading;
    if (btn.lastStable == LOW) return true;
  }
  return false;
}

void sendEspNow(uint8_t cmd) {
  ParkingPacket pkt;
  pkt.magic = 0xA5;
  pkt.cmd = cmd;
  for (int i = 0; i < TOTAL_SLOTS; i++) {
    pkt.slots[i] = slotOccupied[i] ? 1 : 0;
  }
  esp_err_t res = esp_now_send(broadcastAddr, (uint8_t*)&pkt, sizeof(pkt));
  Serial.printf("[ESP-NOW] cmd=%u -> %s\n", cmd, res == ESP_OK ? "OK" : "LOI");
}

void initEspNow() {
  if (esp_now_init() != ESP_OK) {
    Serial.println("[ESP-NOW] Khoi tao THAT BAI!");
    return;
  }
  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, broadcastAddr, 6);
  peerInfo.channel = 0;      // Dung cung kenh Wi-Fi hien tai
  peerInfo.encrypt = false;
  if (esp_now_add_peer(&peerInfo) != ESP_OK) {
    Serial.println("[ESP-NOW] Them broadcast peer THAT BAI!");
    return;
  }
  Serial.println("[ESP-NOW] San sang gui nut bam + 5 slot sang ESP1!");
}

void sendSlotsToServer() {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient http;
  http.begin(String(API_BASE) + "/api/slots");
  http.addHeader("Content-Type", "application/json");
  String payload = "{\"slots\":{";
  for (int i = 0; i < TOTAL_SLOTS; i++) {
    payload += "\"S" + String(i + 1) + "\":" + (slotOccupied[i] ? "true" : "false");
    if (i < TOTAL_SLOTS - 1) payload += ",";
  }
  payload += "}}";
  int code = http.POST(payload);
  Serial.printf("[HTTP SLOTS] %s -> %d\n", payload.c_str(), code);
  http.end();
}

void setup() {
  Serial.begin(115200);
  for (int i = 0; i < TOTAL_SLOTS; i++) {
    pinMode(IR_PINS[i], INPUT_PULLUP);
    lastRaw[i] = digitalRead(IR_PINS[i]);
    slotOccupied[i] = (lastRaw[i] == LOW);
  }
  pinMode(BTN_UP_PIN, INPUT_PULLUP);
  pinMode(BTN_DOWN_PIN, INPUT_PULLUP);
  pinMode(BTN_OK_PIN, INPUT_PULLUP);

  Serial.println("\n=== ESP32 #2: BAI DO (S1-S5) + 3 NUT ESP-NOW ===");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  int retry = 0;
  while (WiFi.status() != WL_CONNECTED && retry < 12) {
    delay(400);
    Serial.print(".");
    retry++;
  }
  Serial.println(WiFi.status() == WL_CONNECTED ? "\nWiFi OK!" : "\nChay ESP-NOW Offline.");

  initEspNow();
  sendEspNow(0);
  sendSlotsToServer();
}

void loop() {
  unsigned long now = millis();

  // 1. Doc 3 nut bam MENU va ban ESP-NOW ngay lap tuc sang ESP1
  if (pollButtonPressed(btnUp)) {
    Serial.println("[BTN] LEN -> gui ESP-NOW");
    sendEspNow(1);
  }
  if (pollButtonPressed(btnDown)) {
    Serial.println("[BTN] XUONG -> gui ESP-NOW");
    sendEspNow(2);
  }
  if (pollButtonPressed(btnOk)) {
    Serial.println("[BTN] OK -> gui ESP-NOW");
    sendEspNow(3);
  }

  // 2. Doc 5 cam bien IR (S1..S5)
  bool anyChanged = false;
  for (int i = 0; i < TOTAL_SLOTS; i++) {
    bool raw = digitalRead(IR_PINS[i]);
    if (raw != lastRaw[i] && (now - lastChangeMs[i]) >= 150) {
      lastChangeMs[i] = now;
      lastRaw[i] = raw;
      bool occ = (raw == LOW);
      if (occ != slotOccupied[i]) {
        slotOccupied[i] = occ;
        anyChanged = true;
        Serial.printf("[IR] O S%d: %s\n", i + 1, occ ? "CO XE" : "TRONG");
      }
    }
  }

  if (anyChanged || (now - lastPeriodicSendMs) >= 5000) {
    lastPeriodicSendMs = now;
    sendEspNow(0);
    sendSlotsToServer();
  }
}
