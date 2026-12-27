/*
 * CODE TEST ESP32 #2 (U2) - QUAN LY 4 SLOT DO + 4 NUT BAM + LCD I2C + 4 LED
 * Khop 100% voi so do proteus_2esp32_schematic.svg/.png
 *
 * Thu vien can cai trong Arduino IDE:
 * - LiquidCrystal I2C (Frank de Brabander)
 */

#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ===== PINOUT ESP32 #2 (U2) =====
const int IR_SLOTS[4]  = {34, 35, 36, 39}; // Input-only (LOW = co xe)
const int LED_SLOTS[4] = {18, 19, 23, 5};  // LED bao trang thai slot

#define BTN_MENU  14
#define BTN_UP    27
#define BTN_DOWN  26
#define BTN_OK    25

#define LCD_SDA   21
#define LCD_SCL   22

#define UART2_RX  16  // Noi TX2 (GPIO 17) cua ESP32 #1
#define UART2_TX  17  // Noi RX2 (GPIO 16) cua ESP32 #1

LiquidCrystal_I2C lcd(0x27, 16, 2);
const char* PLANS[3] = {"THEO LUOT", "THEO NGAY", "THEO THANG"};
int planIdx = 0;

bool lastSlot[4] = {false, false, false, false};
unsigned long lastMsgMs = 0;
bool showingRemoteMsg = false;

uint8_t detectLcdAddress() {
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) return addr;
  }
  return 0x27;
}

void showLcd(const String &l0, const String &l1) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(l0.substring(0, 16));
  lcd.setCursor(0, 1);
  lcd.print(l1.substring(0, 16));
}

void showHome() {
  int freeCount = 0;
  String s = "S:";
  for (int i = 0; i < 4; i++) {
    if (!lastSlot[i]) freeCount++;
    s += lastSlot[i] ? "X" : "_";
  }
  showLcd(s + " TRONG:" + String(freeCount) + "/4", "GOI: " + String(PLANS[planIdx]));
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, UART2_RX, UART2_TX);

  for (int i = 0; i < 4; i++) {
    pinMode(IR_SLOTS[i], INPUT);
    pinMode(LED_SLOTS[i], OUTPUT);
    digitalWrite(LED_SLOTS[i], LOW);
  }

  pinMode(BTN_MENU, INPUT_PULLUP);
  pinMode(BTN_UP,   INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(BTN_OK,   INPUT_PULLUP);

  Wire.begin(LCD_SDA, LCD_SCL);
  lcd = LiquidCrystal_I2C(detectLcdAddress(), 16, 2);
  lcd.init();
  lcd.backlight();

  showLcd("ESP2: 4 SLOT DO", "SAN SANG...");
  delay(800);
  showHome();
}

void loop() {
  // 1. Doc 4 cam bien IR slot + bat/tat LED tuong ung
  bool changed = false;
  int freeCount = 0;
  for (int i = 0; i < 4; i++) {
    bool occ = (digitalRead(IR_SLOTS[i]) == LOW);
    digitalWrite(LED_SLOTS[i], occ ? HIGH : LOW);
    if (occ != lastSlot[i]) {
      lastSlot[i] = occ;
      changed = true;
    }
    if (!occ) freeCount++;
  }

  // 2. Doc 4 nut bam (Active LOW)
  if (digitalRead(BTN_UP) == LOW) {
    planIdx = (planIdx + 1) % 3;
    changed = true;
    delay(200);
  } else if (digitalRead(BTN_DOWN) == LOW) {
    planIdx = (planIdx + 2) % 3;
    changed = true;
    delay(200);
  } else if (digitalRead(BTN_MENU) == LOW) {
    showLcd("NHOM 12 - DO XE", "4 SLOT + 2 ESP32");
    showingRemoteMsg = true;
    lastMsgMs = millis();
    delay(200);
  } else if (digitalRead(BTN_OK) == LOW) {
    Serial2.printf("SLOTS:%d,%d,%d,%d;FREE:%d;PLAN:%s\n",
                   lastSlot[0], lastSlot[1], lastSlot[2], lastSlot[3],
                   freeCount, PLANS[planIdx]);
    showLcd("DA DONG BO ESP1", "TRONG: " + String(freeCount) + "/4");
    showingRemoteMsg = true;
    lastMsgMs = millis();
    delay(200);
  }

  if (changed) {
    Serial2.printf("SLOTS:%d,%d,%d,%d;FREE:%d;PLAN:%s\n",
                   lastSlot[0], lastSlot[1], lastSlot[2], lastSlot[3],
                   freeCount, PLANS[planIdx]);
    if (!showingRemoteMsg) showHome();
  }

  // 3. Nhan lenh hien thi LCD tu ESP32 #1 qua UART2
  if (Serial2.available()) {
    String msg = Serial2.readStringUntil('\n');
    msg.trim();
    if (msg.startsWith("LCD:")) {
      String body = msg.substring(4);
      int sep = body.indexOf('|');
      String l0 = (sep >= 0) ? body.substring(0, sep) : body;
      String l1 = (sep >= 0) ? body.substring(sep + 1) : "";
      showLcd(l0, l1);
      showingRemoteMsg = true;
      lastMsgMs = millis();
    }
  }

  if (showingRemoteMsg && millis() - lastMsgMs > 2500) {
    showingRemoteMsg = false;
    showHome();
  }

  delay(20);
}
