/*
 * CODE TEST ESP32 #1 (U1) - QUAN LY CONG VAO / CONG RA + LCD + BUZZER
 * Khop 100% voi so do proteus_2esp32_schematic.svg/.png
 *
 * Thu vien can cai trong Arduino IDE:
 * - MFRC522 (GithubCommunity)
 * - ESP32Servo (Kevin Harrington)
 * - LiquidCrystal I2C (Frank de Brabander)
 */

#include <SPI.h>
#include <Wire.h>
#include <MFRC522.h>
#include <ESP32Servo.h>
#include <LiquidCrystal_I2C.h>

// ===== PINOUT ESP32 #1 (U1) =====
#define SPI_SCK       18
#define SPI_MISO      19
#define SPI_MOSI      23

#define SS_IN_PIN     5
#define RST_IN_PIN    4
#define SS_OUT_PIN    13
#define RST_OUT_PIN   14

#define SERVO_IN_PIN  26
#define SERVO_OUT_PIN 27

#define IR_GATE_IN    32
#define IR_GATE_OUT   33   // Input-only
#define BUZZER_PIN    2

#define LCD_SDA       21   // Tuy chon cam LCD I2C truc tiep vao ESP1 de test doc lap
#define LCD_SCL       22

#define UART2_RX      16   // Noi TX2 (GPIO 17) cua ESP32 #2
#define UART2_TX      17   // Noi RX2 (GPIO 16) cua ESP32 #2

const int ANGLE_CLOSE = 0;
const int ANGLE_OPEN  = 90;

MFRC522 rfidIn(SS_IN_PIN, RST_IN_PIN);
MFRC522 rfidOut(SS_OUT_PIN, RST_OUT_PIN);
Servo servoIn;
Servo servoOut;
LiquidCrystal_I2C lcd(0x27, 16, 2);
bool hasLcd = false;

int lastIrIn  = -1;
int lastIrOut = -1;

uint8_t detectLcdAddress() {
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) return addr;
  }
  return 0;
}

void showLcd(const String &line0, const String &line1) {
  if (!hasLcd) return;
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(line0.substring(0, 16));
  lcd.setCursor(0, 1);
  lcd.print(line1.substring(0, 16));
}

void showIdleLcd() {
  showLcd("ESP1: CONG VAO/RA", "SAN SANG QUET...");
}

void beep(int times, int durationMs = 100) {
  for (int i = 0; i < times; i++) {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(durationMs);
    digitalWrite(BUZZER_PIN, LOW);
    if (i + 1 < times) delay(70);
  }
}

String readUid(MFRC522 &activeReader, MFRC522 &otherReader) {
  // Tat ang-ten dau doc kia de tranh nhieu song 13.56MHz khi 2 RC522 dat sat nhau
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

void openGate(Servo &srv, int irPin, const char* gateName, const String &uid) {
  Serial.printf("[%s] MO BARIE | UID: %s\n", gateName, uid.c_str());
  // Gui lenh hien thi LCD sang ESP32 #2 qua UART2
  Serial2.printf("LCD:%s MO|UID:%s\n", gateName, uid.c_str());
  // Dong thoi hien thi len LCD neu dang cam truc tiep vao ESP32 #1
  showLcd(String(gateName) + ": MO", "UID:" + uid);

  beep(1, 120); // Tieng bip bao mo cong
  srv.write(ANGLE_OPEN);

  // Cho toi thieu 2.5s de xe di chuyen; neu IR van thay xe (LOW) thi GIU MO BARIE
  unsigned long openStart = millis();
  unsigned long clearSince = 0;
  bool warnedHold = false;

  while (true) {
    bool carPresent = (digitalRead(irPin) == LOW);
    unsigned long now = millis();

    if (carPresent) {
      // Con xe o cong -> reset bo dem cho trong, tuyet doi KHONG dong barie
      clearSince = 0;
      if (!warnedHold && (now - openStart > 2500)) {
        warnedHold = true;
        Serial.printf("[%s] XE CHUA QUA KHOI CONG -> GIU MO BARIE!\n", gateName);
        showLcd(String(gateName) + ": CHO XE", "DANG QUA CONG...");
        Serial2.printf("LCD:%s: CHO XE|DANG QUA CONG...\n", gateName);
      }
    } else {
      if (clearSince == 0) clearSince = now;
      // Chi dong khi da mo it nhat 2.5s VA cam bien IR trong lien tuc >= 800ms
      if ((now - openStart >= 2500) && (now - clearSince >= 800)) {
        break;
      }
    }
    delay(30);
  }

  srv.write(ANGLE_CLOSE);
  beep(2, 60);  // Tieng bip ngan bao dong cong
  Serial.printf("[%s] XE DA QUA -> DONG BARIE\n", gateName);
  showIdleLcd();
}

void printStatus() {
  int irIn  = digitalRead(IR_GATE_IN);
  int irOut = digitalRead(IR_GATE_OUT);
  Serial.println("===== TRANG THAI ESP32 #1 =====");
  Serial.printf("LCD I2C     : %s\n", hasLcd ? "DA KET NOI" : "KHONG TIM THAY (gui qua UART2)");
  Serial.printf("IR_GATE_IN  (GPIO %d): %s\n", IR_GATE_IN,  irIn == LOW ? "CO XE (LOW)" : "TRONG (HIGH)");
  Serial.printf("IR_GATE_OUT (GPIO %d): %s\n", IR_GATE_OUT, irOut == LOW ? "CO XE (LOW)" : "TRONG (HIGH)");
  Serial.println("Lenh test Serial: IN | OUT | BEEP | UART | STATUS");
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, UART2_RX, UART2_TX);
  delay(300);

  Serial.println("\n=== TEST ESP32 #1: CONG VAO / CONG RA ===");

  // 1. Buzzer & IR Sensors
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  pinMode(IR_GATE_IN, INPUT_PULLUP);
  pinMode(IR_GATE_OUT, INPUT_PULLUP);

  // 2. Do LCD I2C (neu cam truc tiep vao ESP1 de test)
  Wire.begin(LCD_SDA, LCD_SCL);
  uint8_t lcdAddr = detectLcdAddress();
  if (lcdAddr != 0) {
    hasLcd = true;
    lcd = LiquidCrystal_I2C(lcdAddr, 16, 2);
    lcd.init();
    lcd.backlight();
    Serial.printf("Tim thay LCD I2C tai 0x%02X\n", lcdAddr);
    showLcd("KHOI TAO ESP1...", "TEST SERVO+RFID");
  }

  // 3. Test Servo khi khoi dong
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  servoIn.setPeriodHertz(50);
  servoOut.setPeriodHertz(50);
  servoIn.attach(SERVO_IN_PIN, 500, 2400);
  servoOut.attach(SERVO_OUT_PIN, 500, 2400);

  servoIn.write(ANGLE_OPEN);
  servoOut.write(ANGLE_OPEN);
  delay(700);
  servoIn.write(ANGLE_CLOSE);
  servoOut.write(ANGLE_CLOSE);

  // 4. Khoi tao 2x RFID RC522 (VSPI)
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

  beep(2, 80); // 2 tieng bip bao san sang
  showIdleLcd();
  printStatus();
}

void loop() {
  // 1. Kiem tra thay doi cam bien IR cong vao/ra
  int irIn  = digitalRead(IR_GATE_IN);
  int irOut = digitalRead(IR_GATE_OUT);
  if (irIn != lastIrIn) {
    lastIrIn = irIn;
    Serial.printf("[IR] CONG VAO: %s\n", irIn == LOW ? "CO XE" : "TRONG");
    if (irIn == LOW) {
      beep(1, 50);
      showLcd("CO XE CONG VAO", "MOI QUET THE...");
    } else {
      showIdleLcd();
    }
  }
  if (irOut != lastIrOut) {
    lastIrOut = irOut;
    Serial.printf("[IR] CONG RA : %s\n", irOut == LOW ? "CO XE" : "TRONG");
    if (irOut == LOW) {
      beep(1, 50);
      showLcd("CO XE CONG RA", "MOI QUET THE...");
    } else {
      showIdleLcd();
    }
  }

  // 2. Quet the RFID cong vao
  String uidIn = readUid(rfidIn, rfidOut);
  if (uidIn.length() > 0) {
    openGate(servoIn, IR_GATE_IN, "CONG VAO", uidIn);
  }

  // 3. Quet the RFID cong ra -> Gui yeu cau check bien so len Laptop (webcam_gate.py)
  String uidOut = readUid(rfidOut, rfidIn);
  if (uidOut.length() > 0) {
    Serial.printf("REQ_EXIT:%s\n", uidOut.c_str());
    Serial2.printf("LCD:CHO CHECK BIEN|UID:%s\n", uidOut.c_str());
    showLcd("CHO CHECK BIEN", "UID:" + uidOut);
    beep(1, 50);
  }

  // 4. Nhan du lieu tu ESP32 #2 qua UART2
  if (Serial2.available()) {
    String msg = Serial2.readStringUntil('\n');
    msg.trim();
    if (msg.length() > 0) {
      Serial.printf("[UART2 <- ESP2] %s\n", msg.c_str());
    }
  }

  // 5. Lenh tu Laptop (webcam_gate.py) hoac test thu cong qua Serial Monitor
  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    cmd.toUpperCase();
    if (cmd == "IN") {
      openGate(servoIn, IR_GATE_IN, "CONG VAO", "TEST_CMD");
    } else if (cmd == "OUT" || cmd == "ALLOW_OUT") {
      openGate(servoOut, IR_GATE_OUT, "CONG RA", "BIEN HOP LE");
    } else if (cmd == "DENY_OUT") {
      Serial.println("[CONG RA] TU CHOI! BIEN SO KHONG HOP LE");
      Serial2.println("LCD:BIEN SO SAI!|KHONG DUOC RA");
      showLcd("BIEN SO SAI!", "KHONG DUOC RA");
      beep(3, 180);
      delay(2000);
      showIdleLcd();
    } else if (cmd == "BEEP") {
      Serial.println("[TEST] Buzzer 3 tieng");
      showLcd("TEST BUZZER", "BIP BIP BIP!");
      beep(3, 100);
      showIdleLcd();
    } else if (cmd == "UART") {
      Serial2.println("PING_FROM_ESP1");
      Serial.println("[UART2 -> ESP2] Da gui: PING_FROM_ESP1");
    } else if (cmd == "STATUS") {
      printStatus();
    }
  }

  delay(20);
}
