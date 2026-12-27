#include <WiFi.h>
#include <HTTPClient.h>
#include <esp_now.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <SPI.h>
#include <MFRC522.h>
#include <ESP32Servo.h>

// ===== CAU HINH WIFI & BACKEND =====
const char* WIFI_SSID = "Linh";
const char* WIFI_PASS = "Linhxinh";
const char* API_BASE  = "http://172.20.10.2:8000";

// ===== PINOUT ESP32 #1: CUM CONG RA / VAO (NHAN NUT + SLOT QUA ESP-NOW) =====
#define LCD_SDA         21
#define LCD_SCL         22

// SPI dung chung cho 2 dau doc RFID RC522 (SCK=18, MISO=19, MOSI=23)
#define SPI_SCK         18
#define SPI_MISO        19
#define SPI_MOSI        23

#define SS_IN_PIN        5   // SDA RFID VAO -> D5
#define RST_IN_PIN       4   // RST RFID VAO -> D4
#define SS_OUT_PIN      13   // SDA RFID RA  -> D13
#define RST_OUT_PIN     14   // RST RFID RA  -> D14

// 2 Servo barie MG90S
#define SERVO_IN_PIN    26   // Barie VAO -> D26
#define SERVO_OUT_PIN   27   // Barie RA  -> D27

// 2 cam bien IR cong vao/ra (LOW = co xe, HIGH = trong)
#define IR_GATE_IN      32
#define IR_GATE_OUT     33

// Coi buzzer (tuy chon)
#define BUZZER_PIN       2

const bool PASSIVE_BUZZER = false;
const int ANGLE_CLOSE = 10;
const int ANGLE_OPEN  = 120;
const int TOTAL_SLOTS = 4;

// Goi tin ESP-NOW nhan tu ESP32 #2
typedef struct __attribute__((packed)) {
  uint8_t magic;       // 0xA5
  uint8_t cmd;         // 0 = chi cap nhat slot, 1 = LEN, 2 = XUONG, 3 = OK
  uint8_t slots[5];    // 1 = co xe, 0 = trong
} ParkingPacket;

volatile uint8_t pendingCmd = 0;
volatile bool hasNewSlots = false;
volatile uint8_t rxSlots[TOTAL_SLOTS] = {0, 0, 0, 0};

bool slotOccupied[TOTAL_SLOTS] = {false, false, false, false};

// 3 loai ve
const char* PLAN_CODES[3]  = {"HOURLY", "DAILY", "MONTHLY"};
const char* PLAN_LABELS[3] = {"VE LUOT (5k/h)", "VE NGAY (20k)", "VE THANG (0d)"};
int selectedPlan = 0;
int cursorPlan   = 0;

// Menu chinh 3 muc
const int MENU_COUNT = 3;
const char* MENU_ITEMS[MENU_COUNT] = {
  "1.THONG TIN NHOM",
  "2.XEM 4 CHO DO",
  "3.CHON LOAI VE"
};
int menuCursor = 0;

// Thong tin thanh vien Nhom 12
const char* MEMBERS[][2] = {
  {"NHOM 12",          "HE THONG DO XE"},
  {"THANH VIEN (1/4)", "Pham Hoang Duy"},
  {"THANH VIEN (2/4)", "Le Phuong Linh"},
  {"THANH VIEN (3/4)", "Nguyen Mai Nhat"},
  {"THANH VIEN (4/4)", "Nguyen Van Minh"}
};
const int MEMBER_COUNT = sizeof(MEMBERS) / sizeof(MEMBERS[0]);
int memberIdx = 0;
int slotPage = 0;

LiquidCrystal_I2C lcd(0x27, 16, 2);
MFRC522 rfidIn(SS_IN_PIN, RST_IN_PIN);
MFRC522 rfidOut(SS_OUT_PIN, RST_OUT_PIN);
Servo servoIn;
Servo servoOut;

enum AppState {
  STATE_MENU,
  STATE_INFO,
  STATE_SLOTS,
  STATE_PLAN,
  STATE_BARRIER_IN_OPEN,
  STATE_BARRIER_OUT_OPEN,
  STATE_MESSAGE
};

AppState state = STATE_MENU;
unsigned long stepTimerMs = 0;
unsigned long holdDurationMs = 0;

bool beepActive = false;
unsigned long beepEndMs = 0;
bool ledcReady = false;

// Callback ESP-NOW (ESP32 Arduino core 3.x / 4.x)
void onEspNowRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len != sizeof(ParkingPacket)) return;
  const ParkingPacket *pkt = (const ParkingPacket*)data;
  if (pkt->magic != 0xA5) return;
  for (int i = 0; i < TOTAL_SLOTS; i++) {
    rxSlots[i] = pkt->slots[i] ? 1 : 0;
  }
  hasNewSlots = true;
  if (pkt->cmd != 0) pendingCmd = pkt->cmd;
}

void initEspNow() {
  if (esp_now_init() != ESP_OK) {
    Serial.println("[ESP-NOW] Khoi tao THAT BAI!");
    return;
  }
  esp_now_register_recv_cb(onEspNowRecv);
  Serial.println("[ESP-NOW] Dang lang nghe nut bam + 5 slot tu ESP2...");
}

uint8_t detectI2CAddress() {
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) return addr;
  }
  return 0x27;
}

void initBuzzer() {
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  if (PASSIVE_BUZZER && !ledcReady) {
    ledcAttach(BUZZER_PIN, 2000, 8);
    ledcWrite(BUZZER_PIN, 0);
    ledcReady = true;
  }
}

void startBeep(unsigned long ms, int freq = 2000) {
  beepActive = true;
  beepEndMs = millis() + ms;
  if (PASSIVE_BUZZER) {
    ledcWriteTone(BUZZER_PIN, freq);
    ledcWrite(BUZZER_PIN, 128);
  } else {
    digitalWrite(BUZZER_PIN, HIGH);
  }
}

void updateBeep() {
  if (beepActive && (long)(millis() - beepEndMs) >= 0) {
    beepActive = false;
    if (PASSIVE_BUZZER) ledcWrite(BUZZER_PIN, 0);
    else digitalWrite(BUZZER_PIN, LOW);
  }
}

void printLine(uint8_t row, const String &text) {
  lcd.setCursor(0, row);
  String padded = text;
  while (padded.length() < 16) padded += ' ';
  if (padded.length() > 16) padded = padded.substring(0, 16);
  lcd.print(padded);
}

int countOccupied() {
  int c = 0;
  for (int i = 0; i < TOTAL_SLOTS; i++) if (slotOccupied[i]) c++;
  return c;
}

void renderMenu() {
  state = STATE_MENU;
  int top = menuCursor;
  int bottom = (menuCursor + 1) % MENU_COUNT;
  printLine(0, ">" + String(MENU_ITEMS[top]));
  printLine(1, " " + String(MENU_ITEMS[bottom]));
}

void renderInfo() {
  state = STATE_INFO;
  printLine(0, MEMBERS[memberIdx][0]);
  printLine(1, MEMBERS[memberIdx][1]);
}

void renderSlots() {
  state = STATE_SLOTS;
  int used = countOccupied();
  int freeSlots = TOTAL_SLOTS - used;
  if (slotPage == 0) {
    String net = (WiFi.status() == WL_CONNECTED) ? " [W]" : " [N]";
    printLine(0, "TRONG:" + String(freeSlots) + "/" + String(TOTAL_SLOTS) + net);
    printLine(1, freeSlots == 0 ? "BAI XE DA DAY!  " : "LEN/XUONG:S1-S4 ");
  } else if (slotPage == 1) {
    String line = "S1:" + String(slotOccupied[0] ? "XE  " : "OK  ") +
                  "S2:" + String(slotOccupied[1] ? "XE" : "OK");
    printLine(0, "CHI TIET (1/2)  ");
    printLine(1, line);
  } else {
    String line = "S3:" + String(slotOccupied[2] ? "XE  " : "OK  ") +
                  "S4:" + String(slotOccupied[3] ? "XE" : "OK");
    printLine(0, "CHI TIET (2/2)  ");
    printLine(1, line);
  }
}

void renderPlan() {
  state = STATE_PLAN;
  printLine(0, "CHON LOAI VE:" + String(cursorPlan + 1) + "/3");
  printLine(1, ">" + String(PLAN_LABELS[cursorPlan]));
}

void showMessage(const String &line0, const String &line1, unsigned long ms = 1800) {
  state = STATE_MESSAGE;
  printLine(0, line0);
  printLine(1, line1);
  stepTimerMs = millis();
  holdDurationMs = ms;
}

String readUidSafe(MFRC522 &activeReader, MFRC522 &otherReader) {
  // Tat ang-ten dau doc kia de tranh nhieu song 13.56MHz
  otherReader.PCD_AntennaOff();
  activeReader.PCD_AntennaOn();
  delay(6);

  if (!activeReader.PICC_IsNewCardPresent() || !activeReader.PICC_ReadCardSerial()) {
    return "";
  }
  String uid = "";
  for (byte i = 0; i < activeReader.uid.size; i++) {
    if (activeReader.uid.uidByte[i] < 0x10) uid += "0";
    uid += String(activeReader.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();
  activeReader.PICC_HaltA();
  activeReader.PCD_StopCrypto1();
  return uid;
}

int sendCheckIn(const String &uid) {
  if (WiFi.status() != WL_CONNECTED) return 200;
  HTTPClient http;
  http.begin(String(API_BASE) + "/api/checkin");
  http.addHeader("Content-Type", "application/json");
  String payload = "{\"card_uid\":\"" + uid + "\",\"plan_type\":\"" + String(PLAN_CODES[selectedPlan]) + "\"}";
  int code = http.POST(payload);
  http.end();
  return code;
}

int sendCheckOut(const String &uid) {
  if (WiFi.status() != WL_CONNECTED) return 200;
  HTTPClient http;
  http.begin(String(API_BASE) + "/api/checkout");
  http.addHeader("Content-Type", "application/json");
  String payload = "{\"card_uid\":\"" + uid + "\"}";
  int code = http.POST(payload);
  http.end();
  return code;
}

void handleMenuCmd(uint8_t cmd) {
  bool pressedUp   = (cmd == 1);
  bool pressedDown = (cmd == 2);
  bool pressedOk   = (cmd == 3);
  if (!pressedUp && !pressedDown && !pressedOk) return;

  startBeep(60);
  Serial.printf("[ESP-NOW CMD] %s\n", pressedUp ? "LEN" : (pressedDown ? "XUONG" : "OK"));

  if (state == STATE_MENU) {
    if (pressedUp) {
      menuCursor = (menuCursor - 1 + MENU_COUNT) % MENU_COUNT;
      renderMenu();
    } else if (pressedDown) {
      menuCursor = (menuCursor + 1) % MENU_COUNT;
      renderMenu();
    } else if (pressedOk) {
      if (menuCursor == 0) {
        memberIdx = 0;
        renderInfo();
      } else if (menuCursor == 1) {
        slotPage = 0;
        renderSlots();
      } else {
        cursorPlan = selectedPlan;
        renderPlan();
      }
    }
  } else if (state == STATE_INFO) {
    if (pressedUp) {
      memberIdx = (memberIdx - 1 + MEMBER_COUNT) % MEMBER_COUNT;
      renderInfo();
    } else if (pressedDown) {
      memberIdx = (memberIdx + 1) % MEMBER_COUNT;
      renderInfo();
    } else if (pressedOk) {
      renderMenu();
    }
  } else if (state == STATE_SLOTS) {
    if (pressedUp) {
      slotPage = (slotPage - 1 + 3) % 3;
      renderSlots();
    } else if (pressedDown) {
      slotPage = (slotPage + 1) % 3;
      renderSlots();
    } else if (pressedOk) {
      renderMenu();
    }
  } else if (state == STATE_PLAN) {
    if (pressedUp) {
      cursorPlan = (cursorPlan - 1 + 3) % 3;
      renderPlan();
    } else if (pressedDown) {
      cursorPlan = (cursorPlan + 1) % 3;
      renderPlan();
    } else if (pressedOk) {
      selectedPlan = cursorPlan;
      Serial.printf("[PLAN] Da chon goi ve: %s\n", PLAN_CODES[selectedPlan]);
      showMessage("DA CHON GOI VE: ", PLAN_LABELS[selectedPlan], 1600);
    }
  } else if (state == STATE_MESSAGE) {
    renderMenu();
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(IR_GATE_IN, INPUT_PULLUP);
  pinMode(IR_GATE_OUT, INPUT_PULLUP);
  initBuzzer();

  Wire.begin(LCD_SDA, LCD_SCL);
  uint8_t addr = detectI2CAddress();
  lcd = LiquidCrystal_I2C(addr, 16, 2);
  lcd.init();
  lcd.backlight();
  printLine(0, "NHOM 12 - CONG  ");
  printLine(1, "KHOI DONG...    ");

  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  servoIn.setPeriodHertz(50);
  servoOut.setPeriodHertz(50);
  servoIn.attach(SERVO_IN_PIN, 500, 2400);
  servoOut.attach(SERVO_OUT_PIN, 500, 2400);
  servoIn.write(ANGLE_CLOSE);
  servoOut.write(ANGLE_CLOSE);

  pinMode(SS_IN_PIN, OUTPUT);
  pinMode(SS_OUT_PIN, OUTPUT);
  pinMode(RST_IN_PIN, OUTPUT);
  pinMode(RST_OUT_PIN, OUTPUT);
  digitalWrite(SS_IN_PIN, HIGH);
  digitalWrite(SS_OUT_PIN, HIGH);

  SPI.begin(SPI_SCK, SPI_MISO, SPI_MOSI);
  rfidIn.PCD_Init();
  delay(60);
  rfidOut.PCD_Init();
  delay(60);

  byte verIn  = rfidIn.PCD_ReadRegister(MFRC522::VersionReg);
  byte verOut = rfidOut.PCD_ReadRegister(MFRC522::VersionReg);
  Serial.printf("RFID IN  (SS=%d, RST=%d)  VersionReg = 0x%02X %s\n",
                SS_IN_PIN, RST_IN_PIN, verIn,
                (verIn == 0x91 || verIn == 0x92) ? "[OK]" : "[LOI DAY SPI/SS/RST!]");
  Serial.printf("RFID OUT (SS=%d, RST=%d) VersionReg = 0x%02X %s\n",
                SS_OUT_PIN, RST_OUT_PIN, verOut,
                (verOut == 0x91 || verOut == 0x92) ? "[OK]" : "[LOI DAY SPI/SS/RST!]");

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
  renderMenu();
  startBeep(80);
}

void loop() {
  updateBeep();
  unsigned long now = millis();

  // 1. Cap nhat trang thai 5 cho do nhan tu ESP2 qua ESP-NOW
  if (hasNewSlots) {
    hasNewSlots = false;
    bool changed = false;
    for (int i = 0; i < TOTAL_SLOTS; i++) {
      bool occ = (rxSlots[i] == 1);
      if (occ != slotOccupied[i]) {
        slotOccupied[i] = occ;
        changed = true;
      }
    }
    if (changed && state == STATE_SLOTS) renderSlots();
  }

  // 2. Xu ly nut bam LEN / XUONG / OK nhan tu ESP2 qua ESP-NOW
  if (pendingCmd != 0) {
    uint8_t cmd = pendingCmd;
    pendingCmd = 0;
    handleMenuCmd(cmd);
  }

  // 3. Quet the RFID CONG VAO (tu mo barie + gui dung goi ve da chon)
  if (state != STATE_BARRIER_IN_OPEN && state != STATE_BARRIER_OUT_OPEN) {
    String uid = readUidSafe(rfidIn, rfidOut);
    if (uid.length() > 0) {
      int code = sendCheckIn(uid);
      if (code == 200) {
        startBeep(120);
        printLine(0, "VAO:" + String(PLAN_CODES[selectedPlan]));
        printLine(1, "UID:" + uid);
        servoIn.write(ANGLE_OPEN);
        state = STATE_BARRIER_IN_OPEN;
        stepTimerMs = now;
        holdDurationMs = 2500;
      } else if (code == 400) {
        startBeep(300);
        showMessage("BAI XE DA DAY!  ", "KHONG THE VAO   ", 2000);
      } else {
        startBeep(300);
        showMessage("THE DA O TRONG! ", "UID:" + uid, 2000);
      }
    }
  }

  // 4. Quet the RFID CONG RA (tu mo barie RA)
  if (state != STATE_BARRIER_IN_OPEN && state != STATE_BARRIER_OUT_OPEN) {
    String uid = readUidSafe(rfidOut, rfidIn);
    if (uid.length() > 0) {
      int code = sendCheckOut(uid);
      if (code == 200) {
        startBeep(120);
        printLine(0, "CONG RA: MO     ");
        printLine(1, "UID:" + uid);
        servoOut.write(ANGLE_OPEN);
        state = STATE_BARRIER_OUT_OPEN;
        stepTimerMs = now;
        holdDurationMs = 2500;
      } else {
        startBeep(300);
        showMessage("KHONG THAY VAO! ", "UID:" + uid, 2000);
      }
    }
  }

  // 5. Tu dong dong barie (neu cam bien IR cong thay xe chua qua thi giu mo)
  if (state == STATE_BARRIER_IN_OPEN && (now - stepTimerMs >= holdDurationMs)) {
    if (digitalRead(IR_GATE_IN) == HIGH) {
      servoIn.write(ANGLE_CLOSE);
      renderMenu();
    }
  } else if (state == STATE_BARRIER_OUT_OPEN && (now - stepTimerMs >= holdDurationMs)) {
    if (digitalRead(IR_GATE_OUT) == HIGH) {
      servoOut.write(ANGLE_CLOSE);
      renderMenu();
    }
  } else if (state == STATE_MESSAGE && (now - stepTimerMs >= holdDurationMs)) {
    renderMenu();
  }
}
