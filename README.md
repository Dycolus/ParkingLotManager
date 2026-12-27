# Hệ Thống Đỗ Xe Tự Động — Nhóm 12 (ESP32)

## Thành viên nhóm
- Phạm Hoàng Duy
- Lê Phương Linh
- Nguyễn Mai Nhật Hà
- Nguyễn Văn Minh

## Cấu trúc thư mục
- `esp32_cum_cong/esp32_cum_cong.ino` — **ESP1** (`ESP32 Dev Module`): Cụm Cổng VÀO/RA + LCD 16x2 I2C + 2 RFID RC522 + 2 Servo MG90S + 2 IR cổng + Buzzer + nhận ESP-NOW từ ESP2.
- `esp32_bai_do/esp32_bai_do.ino` — **ESP2** (`ESP32 Dev Module`): Cụm Bãi đỗ 5 ô (`S1–S5`) + 3 nút Menu (`LÊN`, `XUỐNG`, `OK`) gửi ESP-NOW sang ESP1 và HTTP lên Web.
- `esp32_cam/esp32_cam.ino` — **ESP32-CAM** (`AI Thinker ESP32-CAM`): Chụp ảnh gửi về Web Dashboard & xem trực tiếp tại `http://<IP-CAM>/`.
- `backend/` — Server Web Dashboard FastAPI (`app.py`, `static/index.html`, `requirements.txt`).

## Sơ đồ chân

### ESP1 (`esp32_cum_cong.ino`)
- **LCD 16x2 I2C:** `SDA=D21`, `SCL=D22`, `VCC=5V`, `GND=GND`
- **SPI chung 2 RFID (chỉ dùng `3.3V`!):** `SCK=D18`, `MISO=D19`, `MOSI=D23`, `3.3V=3V3`, `GND=GND`
- **RFID Cổng VÀO:** `SDA=D5`, `RST=D4`
- **RFID Cổng RA:** `SDA=D13`, `RST=D14`
- **Servo Cổng VÀO:** `D26` (`5V`, `GND`)
- **Servo Cổng RA:** `D27` (`5V`, `GND`)
- **IR Cổng VÀO:** `D32` (`LOW = có xe`)
- **IR Cổng RA:** `D33` (`LOW = có xe`)
- **Buzzer:** `D2`

### ESP2 (`esp32_bai_do.ino`)
- **5 cảm biến IR (`S1–S5`):** `S1=RX2 (16)`, `S2=TX2 (17)`, `S3=D18`, `S4=D19`, `S5=D5` (`VCC=3V3`, `GND=GND`)
- **3 nút bấm Menu (kéo xuống `GND`):** `LÊN=D15`, `XUỐNG=D4`, `OK=D23`

## Cách chạy Web Dashboard
```powershell
cd backend
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
.\.venv\Scripts\python.exe -m uvicorn app:app --host 0.0.0.0 --port 8000
```
Mở trình duyệt tại `http://127.0.0.1:8000`.
*(Đảm bảo sửa `WIFI_SSID`, `WIFI_PASS`, `API_BASE` giống nhau trong cả 3 file `.ino` theo mạng Wi-Fi 2.4GHz đang dùng.)*
