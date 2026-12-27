"""External USB Webcam Live Streamer & License Plate Gate Checker.

Usage:
    # 1 external webcam (used for Exit plate check + live stream on Dashboard):
    python webcam_gate.py --port COM3 --cam 1 --api http://127.0.0.1:8000

    # Or 2 webcams (Cam In = 0, Cam Out = 1):
    python webcam_gate.py --port COM3 --cam-in 0 --cam-out 1 --api http://127.0.0.1:8000
"""

from __future__ import annotations

import argparse
import re
import threading
import time
from typing import Optional

import cv2
import httpx
import serial

try:
    import easyocr  # type: ignore

    _OCR_READER: Optional[object] = easyocr.Reader(["en"], gpu=False)
except Exception:
    _OCR_READER = None


def normalize_plate(text: str) -> str:
    return "".join(ch for ch in text.upper() if ch.isalnum())


def extract_plate_from_frame(frame) -> str:
    """Attempt automatic OCR on the captured frame; return empty string if unavailable."""
    if _OCR_READER is None:
        return ""
    results = _OCR_READER.readtext(frame, detail=0)  # type: ignore[attr-defined]
    candidates = []
    for raw in results:
        cleaned = normalize_plate(str(raw))
        if 6 <= len(cleaned) <= 10 and re.search(r"\d", cleaned) and re.search(r"[A-Z]", cleaned):
            candidates.append(cleaned)
    return candidates[0] if candidates else ""


def open_webcam(preferred_index: int) -> cv2.VideoCapture:
    """Try preferred camera index first (with warmup for USB webcams), then scan 0..4."""
    indices = [preferred_index] + [i for i in range(5) if i != preferred_index]
    for idx in indices:
        for backend in (cv2.CAP_DSHOW, cv2.CAP_ANY):
            cap = cv2.VideoCapture(idx, backend)
            if cap.isOpened():
                time.sleep(0.35)  # Cho webcam USB ngoai khoi dong cam bien
                ret = False
                for _ in range(5):
                    ret, _ = cap.read()
                    if ret:
                        break
                    time.sleep(0.08)
                if ret:
                    tag = "CAP_DSHOW" if backend == cv2.CAP_DSHOW else "DEFAULT"
                    print(f"[CAM] Da mo thanh cong webcam index={idx} ({tag})")
                    return cap
                cap.release()
        if idx == preferred_index:
            print(f"[WARN] Khong mo duoc webcam index={preferred_index}, dang thu index khac...")
    raise RuntimeError(
        "Khong tim thay webcam nao! Kiem tra cap USB webcam hoac dong app khac dang chiem camera (Zoom/OBS/Camera)."
    )


def send_esp_cmd(ser: Optional[serial.Serial], cmd: str) -> None:
    if ser is not None and ser.is_open:
        ser.write((cmd.strip() + "\n").encode("utf-8"))
        ser.flush()


def push_frame_async(api_base: str, gate: str, jpg_bytes: bytes) -> None:
    try:
        httpx.post(
            f"{api_base}/api/stream/frame/{gate}",
            content=jpg_bytes,
            headers={"Content-Type": "image/jpeg"},
            timeout=1.0,
        )
    except Exception:
        pass


def verify_exit(
    client: httpx.Client,
    api_base: str,
    card_uid: str,
    frame,
    ser: Optional[serial.Serial],
) -> None:
    plate = extract_plate_from_frame(frame)
    if plate:
        print(f"[OCR] Nhan dien bien so: {plate}")
    else:
        print("[OCR] Chua doc duoc tu dong (hoac chua cai easyocr).")
        plate = normalize_plate(input(f"Nhap bien so xe cho the {card_uid}: "))

    ok, buf = cv2.imencode(".jpg", frame)
    if ok:
        try:
            client.post(
                f"{api_base}/api/upload-image",
                data={"card_uid": card_uid, "action": "OUT"},
                files={"file": (f"{card_uid}_OUT.jpg", buf.tobytes(), "image/jpeg")},
                timeout=5.0,
            )
        except Exception as exc:
            print(f"[WARN] Khong upload duoc anh ra: {exc}")

    try:
        resp = client.post(
            f"{api_base}/api/checkout",
            json={"card_uid": card_uid, "plate_number": plate, "verify_plate": True},
            timeout=5.0,
        )
        if resp.status_code == 200:
            data = resp.json()
            print(f"[HOP LE] The {card_uid} | Bien so {data.get('plate_number')} | Phi: {data.get('fee')} VND -> MO CONG RA")
            send_esp_cmd(ser, "ALLOW_OUT")
        else:
            detail = resp.json().get("detail", resp.text)
            print(f"[TU CHOI] {detail} -> KHONG MO CONG RA!")
            send_esp_cmd(ser, "DENY_OUT")
    except Exception as exc:
        print(f"[ERROR] Loi ket noi backend: {exc}")
        send_esp_cmd(ser, "DENY_OUT")


def main() -> None:
    parser = argparse.ArgumentParser(description="Webcam Live Stream + License Plate Gate Checker")
    parser.add_argument("--port", default="", help="Serial port noi voi ESP32 #1 (vd: COM3)")
    parser.add_argument("--baud", type=int, default=115200, help="Baudrate Serial ESP32 #1")
    parser.add_argument("--cam", type=int, default=1, help="Index webcam ngoai (mac dinh 1)")
    parser.add_argument("--cam-in", type=int, default=-1, help="Index webcam cong vao (tuy chon)")
    parser.add_argument("--cam-out", type=int, default=-1, help="Index webcam cong ra (tuy chon)")
    parser.add_argument("--api", default="http://127.0.0.1:8000", help="URL FastAPI backend")
    args = parser.parse_args()

    api_base = args.api.rstrip("/")
    ser: Optional[serial.Serial] = None
    if args.port:
        ser = serial.Serial(args.port, args.baud, timeout=0.05)
        print(f"[SERIAL] Da ket noi ESP32 #1 tai {args.port} ({args.baud} baud)")
    else:
        print("[SERIAL] Chay che do khong Serial (chi stream + test API)")

    out_idx = args.cam_out if args.cam_out >= 0 else args.cam
    cap_out = open_webcam(out_idx)
    cap_in: Optional[cv2.VideoCapture] = None
    if args.cam_in >= 0 and args.cam_in != out_idx:
        cap_in = cv2.VideoCapture(args.cam_in)
        if not cap_in.isOpened():
            print(f"[WARN] Khong mo duoc cam vao {args.cam_in}, dung chung frame voi cam ra")
            cap_in = None

    client = httpx.Client()
    last_push = 0.0
    print("[READY] Dang stream real-time len Dashboard! Nhan SPACE de test check bien so | Q de thoat")

    try:
        while True:
            ret_out, frame_out = cap_out.read()
            if not ret_out:
                time.sleep(0.05)
                continue

            frame_in = frame_out
            if cap_in is not None:
                ret_in, tmp_in = cap_in.read()
                if ret_in:
                    frame_in = tmp_in

            now = time.time()
            if now - last_push >= 0.1:  # ~10 FPS day len Web Dashboard
                last_push = now
                ok_out, buf_out = cv2.imencode(".jpg", frame_out, [int(cv2.IMWRITE_JPEG_QUALITY), 70])
                if ok_out:
                    threading.Thread(
                        target=push_frame_async,
                        args=(api_base, "OUT", buf_out.tobytes()),
                        daemon=True,
                    ).start()
                if cap_in is not None:
                    ok_in, buf_in = cv2.imencode(".jpg", frame_in, [int(cv2.IMWRITE_JPEG_QUALITY), 70])
                    if ok_in:
                        threading.Thread(
                            target=push_frame_async,
                            args=(api_base, "IN", buf_in.tobytes()),
                            daemon=True,
                        ).start()
                elif ok_out:
                    # Neu chi co 1 webcam, hien thi cung stream cho ca 2 khung Cam Vao/Ra
                    threading.Thread(
                        target=push_frame_async,
                        args=(api_base, "IN", buf_out.tobytes()),
                        daemon=True,
                    ).start()

            overlay = frame_out.copy()
            cv2.putText(
                overlay,
                "WEBCAM CONG RA - [SPACE]: Check bien so | [Q]: Thoat",
                (15, 30),
                cv2.FONT_HERSHEY_SIMPLEX,
                0.65,
                (0, 255, 0),
                2,
            )
            cv2.imshow("Smart Parking - Exit Webcam", overlay)

            if ser is not None and ser.in_waiting:
                line = ser.readline().decode("utf-8", errors="ignore").strip()
                if line:
                    print(f"[ESP1] {line}")
                if line.startswith("REQ_EXIT:"):
                    uid = line.split(":", 1)[1].strip().upper()
                    verify_exit(client, api_base, uid, frame_out, ser)

            key = cv2.waitKey(1) & 0xFF
            if key == ord("q") or key == ord("Q"):
                break
            elif key == ord(" "):
                uid = input("Nhap Card UID de test check ra: ").strip().upper()
                if uid:
                    verify_exit(client, api_base, uid, frame_out, ser)
    finally:
        cap_out.release()
        if cap_in is not None:
            cap_in.release()
        cv2.destroyAllWindows()
        client.close()
        if ser is not None and ser.is_open:
            ser.close()


if __name__ == "__main__":
    main()
