/*
 * He thong Do xe Tu dong - Nhom 12
 * Thanh vien: Pham Hoang Duy, Le Phuong Linh, Nguyen Mai Nhat Ha, Nguyen Van Minh
 * Phan cung: ESP32 DevKit V1 + LCD 16x2 I2C + 2x RFID RC522 + 2x Servo + 6x IR + Buzzer
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <SPI.h>
#include <MFRC522.h>
#include <LiquidCrystal_I2C.h>
#include <ESP32Servo.h>

// ===== CAU HINH WI-FI & SERVER =====
const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";
const char* API_BASE  = "http://192.168.1.100:8000"; // IP Laptop chay FastAPI
const char* CAM_IN_URL  = "http://192.168.1.101";    // IP ESP32-CAM cong vao
const char* CAM_OUT_URL = "http://192.168.1.102";    // IP ESP32-CAM cong ra (hoac dung chung)

// ===== SO DO CHAN (PINOUT) =====
#define SS_IN_PIN   5
#define RST_IN_PIN  15
#define SS_OUT_PIN  32
#define RST_OUT_PIN 33

#define BTN_MENU    14
#define BTN_UP      27
#define BTN_DOWN    26
#define BTN_OK      25

const int IR_SLOTS[4] = {34, 35, 36, 39};
#define IR_GATE_IN  4
#define IR_GATE_OUT 16

#define SERVO_IN_PIN  13
#define SERVO_OUT_PIN 17
#define BUZZER_PIN    2

// ===== DOI TUONG NGOAI VI =====
LiquidCrystal_I2C lcd(0x27, 16, 2);
MFRC522 rfidIn(SS_IN_PIN, RST_IN_PIN);
MFRC522 rfidOut(SS_OUT_PIN, RST_OUT_PIN);
Servo servoIn;
Servo servoOut;

enum PlanType { PLAN_HOURLY = 0, PLAN_DAILY = 1, PLAN_MONTHLY = 2 };
const char* PLAN_NAMES[] = {"HOURLY", "DAILY", "MONTHLY"};
const char* PLAN_LABELS[] = {"THEO LUOT", "THEO NGAY", "THEO THANG"};

enum ScreenMode { MODE_HOME = 0, MODE_MENU = 1, MODE_TEAM = 2 };
ScreenMode currentMode = MODE_HOME;
int selectedPlan = PLAN_HOURLY;
int teamPage = 0;

bool slotOccupied[4] = {false, false, false, false};
int freeSlots = 4;
unsigned long lastSlotSyncMs = 0;
unsigned long lastTeamScrollMs = 0;
unsigned long lastBtnMs = 0;

void beep(int times, int durationMs = 80) {
  for (int i = 0; i < times; i++) {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(durationMs);
    digitalWrite(BUZZER_PIN, LOW);
    if (i + 1 < times) delay(60);
  }
}

void showLcd(const String& line1, const String& line2) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(line1.substring(0, 16));
  lcd.setCursor(0, 1);
  lcd.print(line2.substring(0, 16));
}

void showTeamPage(int page) {
  switch (page % 3) {
    case 0: showLcd("NHOM 12 - DO XE", "1.Pham Hoang Duy"); break;
    case 1: showLcd("2.Le Phuong Linh", "3.Ng Mai Nhat Ha"); break;
    case 2: showLcd("4.Ng Van Minh",    "San sang hoat dong"); break;
  }
}

void showHomeScreen() {
  if (freeSlots == 0) {
    showLcd("BAI DA DAY (0/4)", PLAN_LABELS[selectedPlan]);
  } else {
    showLcd("TRONG: " + String(freeSlots) + "/4 CHO", "GOI: " + String(PLAN_LABELS[selectedPlan]));
  }
}

String readRfidUid(MFRC522& reader) {
  if (!reader.PICC_IsNewCardPresent() || !reader.PICC_ReadCardSerial()) return "";
  String uid = "";
  for (byte i = 0; i < reader.uid.size; i++) {
    if (reader.uid.uidByte[i] < 0x10) uid += "0";
    uid += String(reader.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();
  reader.PICC_HaltA();
  reader.PCD_StopCrypto1();
  return uid;
}

void triggerCamera(const char* camBaseUrl, const String& uid, const char* action) {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient http;
  String url = String(camBaseUrl) + "/capture?uid=" + uid + "&action=" + action;
  http.setTimeout(2500);
  http.begin(url);
  http.GET();
  http.end();
}

void syncSlotsToServer() {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient http;
  http.begin(String(API_BASE) + "/api/slots");
  http.addHeader("Content-Type", "application/json");
  String body = "{\"slots\":{\"S1\":" + String(slotOccupied[0] ? "true" : "false") +
                ",\"S2\":" + String(slotOccupied[1] ? "true" : "false") +
                ",\"S3\":" + String(slotOccupied[2] ? "true" : "false") +
                ",\"S4\":" + String(slotOccupied[3] ? "true" : "false") + "}}";
  http.POST(body);
  http.end();
}

void openBarrier(Servo& srv, int irGatePin) {
  srv.write(90);
  unsigned long startWait = millis();
  // Cho xe di qua cong (toi da 5s)
  while (millis() - startWait < 5000) {
    if (digitalRead(irGatePin) == LOW) {
      delay(600);
    }
    delay(50);
  }
  srv.write(0);
}

void handleCheckIn(const String& uid) {
  if (freeSlots <= 0) {
    beep(3, 120);
    showLcd("BAI DA DAY!", "KHONG THE VAO");
    delay(1500);
    showHomeScreen();
    return;
  }

  beep(1, 80);
  showLcd("XE VAO: " + uid, PLAN_LABELS[selectedPlan]);

  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    http.begin(String(API_BASE) + "/api/checkin");
    http.addHeader("Content-Type", "application/json");
    String body = "{\"card_uid\":\"" + uid + "\",\"plan_type\":\"" + PLAN_NAMES[selectedPlan] + "\"}";
    int code = http.POST(body);
    http.end();
    if (code == 409) {
      beep(2, 150);
      showLcd("LOI CHECK-IN", "THE DANG TRONG BAI");
      delay(1500);
      showHomeScreen();
      return;
    }
  }

  triggerCamera(CAM_IN_URL, uid, "IN");
  openBarrier(servoIn, IR_GATE_IN);
  showHomeScreen();
}

void handleCheckOut(const String& uid) {
  beep(1, 80);
  showLcd("XE RA: " + uid, "DANG XU LY...");
  triggerCamera(CAM_OUT_URL, uid, "OUT");

  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    http.begin(String(API_BASE) + "/api/checkout");
    http.addHeader("Content-Type", "application/json");
    String body = "{\"card_uid\":\"" + uid + "\"}";
    int code = http.POST(body);
    String resp = http.getString();
    http.end();
    if (code == 200) {
      showLcd("MO CONG RA", "CAM ON QUY KHACH");
    } else {
      beep(2, 150);
      showLcd("THE KHONG HOP LE", "KIEM TRA LAI");
      delay(1500);
      showHomeScreen();
      return;
    }
  }

  openBarrier(servoOut, IR_GATE_OUT);
  showHomeScreen();
}

void setup() {
  Serial.begin(115200);
  Wire.begin(21, 22);
  lcd.init();
  lcd.backlight();

  pinMode(BTN_MENU, INPUT_PULLUP);
  pinMode(BTN_UP,   INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(BTN_OK,   INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);

  for (int i = 0; i < 4; i++) pinMode(IR_SLOTS[i], INPUT);
  pinMode(IR_GATE_IN, INPUT);
  pinMode(IR_GATE_OUT, INPUT);

  servoIn.attach(SERVO_IN_PIN);
  servoOut.attach(SERVO_OUT_PIN);
  servoIn.write(0);
  servoOut.write(0);

  SPI.begin();
  rfidIn.PCD_Init();
  rfidOut.PCD_Init();

  // Hien thi man hinh chao Nhom 12
  for (int p = 0; p < 3; p++) {
    showTeamPage(p);
    delay(1500);
  }

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  showLcd("Dang ket noi", "WiFi...");
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 8000) {
    delay(300);
  }
  showHomeScreen();
}

void loop() {
  // 1. Doc cam bien 4 o do (IR LOW = co xe)
  int occupiedCount = 0;
  bool changed = false;
  for (int i = 0; i < 4; i++) {
    bool occ = (digitalRead(IR_SLOTS[i]) == LOW);
    if (occ != slotOccupied[i]) {
      slotOccupied[i] = occ;
      changed = true;
    }
    if (occ) occupiedCount++;
  }
  freeSlots = 4 - occupiedCount;

  if (changed || millis() - lastSlotSyncMs > 3000) {
    if (changed && currentMode == MODE_HOME) showHomeScreen();
    syncSlotsToServer();
    lastSlotSyncMs = millis();
  }

  // 2. Xu ly nut bam (Debounce 220ms)
  if (millis() - lastBtnMs > 220) {
    if (digitalRead(BTN_MENU) == LOW) {
      lastBtnMs = millis();
      currentMode = (ScreenMode)((currentMode + 1) % 3);
      if (currentMode == MODE_HOME) showHomeScreen();
      else if (currentMode == MODE_MENU) showLcd("CHON GOI GUI XE:", PLAN_LABELS[selectedPlan]);
      else showTeamPage(teamPage);
    } else if (digitalRead(BTN_UP) == LOW && currentMode == MODE_MENU) {
      lastBtnMs = millis();
      selectedPlan = (selectedPlan + 1) % 3;
      showLcd("CHON GOI GUI XE:", PLAN_LABELS[selectedPlan]);
    } else if (digitalRead(BTN_DOWN) == LOW && currentMode == MODE_MENU) {
      lastBtnMs = millis();
      selectedPlan = (selectedPlan + 2) % 3;
      showLcd("CHON GOI GUI XE:", PLAN_LABELS[selectedPlan]);
    } else if (digitalRead(BTN_OK) == LOW) {
      lastBtnMs = millis();
      currentMode = MODE_HOME;
      showHomeScreen();
    }
  }

  if (currentMode == MODE_TEAM && millis() - lastTeamScrollMs > 2000) {
    teamPage++;
    showTeamPage(teamPage);
    lastTeamScrollMs = millis();
  }

  // 3. Doc 2 dau doc RFID cong Vao / cong Ra
  String uidIn = readRfidUid(rfidIn);
  if (uidIn.length() > 0) {
    handleCheckIn(uidIn);
  }

  String uidOut = readRfidUid(rfidOut);
  if (uidOut.length() > 0) {
    handleCheckOut(uidOut);
  }
}
