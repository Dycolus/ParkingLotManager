# Hệ thống Đỗ xe Tự động — Nhóm 12

**Thành viên Nhóm 12:**
- Phạm Hoàng Duy
- Lê Phương Linh
- Nguyễn Mai Nhật Hà
- Nguyễn Văn Minh

## Cấu trúc thư mục
- `backend/`: Server Python (**FastAPI + SQLite**) phục vụ Web Dashboard, lưu ảnh vào/ra và quản lý vé lượt/ngày/tháng.
  - `app/main.py`, `app/database.py`: REST API & SQLite.
  - `static/index.html`: Giao diện Web Dashboard real-time.
  - `proteus_bridge.py`: Cầu nối Serial (`COMPIM`) từ mô phỏng Proteus sang FastAPI.
  - `tests/test_api.py`: Bộ kiểm thử tự động API bằng `pytest`.
- `firmware/esp32_main/esp32_main.ino`: Code ESP32 trung tâm (LCD 16x2 I2C, 4 nút bấm, 2x RFID RC522, 6x IR, 2x Servo, Buzzer).
- `firmware/esp32_cam/esp32_cam.ino`: Code ESP32-CAM chụp ảnh gửi về Backend.

## 1. Chạy Backend & Web Dashboard (Laptop/PC)
```powershell
cd d:\EmbedSystem\backend
python -m venv .venv
.venv\Scripts\Activate.ps1
pip install -r requirements.txt
uvicorn app.main:app --host 0.0.0.0 --port 8000 --reload
```
Mở trình duyệt tại `http://127.0.0.1:8000`.

## 2. Chạy kiểm thử tự động (Pytest)
```powershell
cd d:\EmbedSystem\backend
pytest -v
```

## 3. Nạp Firmware ESP32 & ESP32-CAM (Arduino IDE)
Cài các thư viện qua Library Manager:
- `LiquidCrystal I2C` (Frank de Brabander)
- `MFRC522` (GithubCommunity)
- `ESP32Servo` (Kevin Harrington)

Cập nhật `WIFI_SSID`, `WIFI_PASS`, `API_BASE` (IP LAN của Laptop), `CAM_IN_URL`, `CAM_OUT_URL` trước khi nạp.

## 4. Phân chia công việc Nhóm 12
| Thành viên | Vai trò & Nhiệm vụ chính |
| :--- | :--- |
| **Phạm Hoàng Duy** | Nhóm trưởng, lập trình `esp32_main.ino` (FSM, LCD, RFID, Servo, HTTP), ghép nối phần cứng trung tâm & xử lý lỗi. |
| **Lê Phương Linh** | Xây dựng Backend FastAPI + SQLite (`backend/app/`), Web Dashboard (`static/index.html`), kiểm thử `pytest` & cầu nối `proteus_bridge.py`. |
| **Nguyễn Mai Nhật Hà** | Lắp ráp mô hình sa bàn 4 ô, gá cảm biến IR/Servo/RFID, thiết kế nguồn 5V/3.3V và nạp/cân chỉnh `esp32_cam.ino`. |
| **Nguyễn Văn Minh** | Vẽ & chạy mô phỏng Proteus 8 (tổng thể & từng giai đoạn), thực hiện kiểm thử kịch bản End-to-End, viết báo cáo & làm slide bảo vệ. |

## 4. Mô phỏng Proteus 8 với `COMPIM`
1. Vẽ mạch với `ARDUINO MEGA 2560` (hoặc `UNO`), `LM016L` + `PCF8574`, `DS1307`, `MOTOR-PWMSERVO`, `BUTTON`, `LOGICSTATE`, `VIRTUAL TERMINAL` (giả lập RFID), và `COMPIM`.
2. Tạo cặp cổng COM ảo `COM1 <-> COM2`.
3. Chạy `python proteus_bridge.py --port COM2 --baud 9600 --api http://127.0.0.1:8000` để đồng bộ trực tiếp mô phỏng Proteus lên Web Dashboard.
