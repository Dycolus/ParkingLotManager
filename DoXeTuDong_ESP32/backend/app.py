from __future__ import annotations

import math
import sqlite3
from contextlib import contextmanager
from datetime import datetime
from pathlib import Path
from typing import Literal

from fastapi import FastAPI, HTTPException, Request
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import FileResponse
from pydantic import BaseModel, Field

BASE_DIR = Path(__file__).resolve().parent
DB_PATH = BASE_DIR / "parking.db"
STATIC_DIR = BASE_DIR / "static"
UPLOAD_DIR = BASE_DIR / "uploads"
UPLOAD_DIR.mkdir(parents=True, exist_ok=True)
LATEST_IMAGE_PATH = UPLOAD_DIR / "latest.jpg"

HOURLY_RATE = 5000
DAILY_RATE = 20000
TOTAL_SLOTS = 4


@contextmanager
def get_db():
    conn = sqlite3.connect(DB_PATH)
    conn.row_factory = sqlite3.Row
    try:
        yield conn
        conn.commit()
    finally:
        conn.close()


def init_db() -> None:
    with get_db() as conn:
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS slots (
                slot_id TEXT PRIMARY KEY,
                occupied INTEGER NOT NULL DEFAULT 0,
                updated_at TEXT NOT NULL
            )
            """
        )
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS records (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                card_uid TEXT NOT NULL,
                plan_type TEXT NOT NULL,
                time_in TEXT NOT NULL,
                time_out TEXT,
                fee INTEGER,
                status TEXT NOT NULL
            )
            """
        )
        now = datetime.now().isoformat(timespec="seconds")
        for i in range(1, TOTAL_SLOTS + 1):
            conn.execute(
                "INSERT OR IGNORE INTO slots (slot_id, occupied, updated_at) VALUES (?, 0, ?)",
                (f"S{i}", now),
            )


class SlotsPayload(BaseModel):
    slots: dict[str, bool]


class CheckInPayload(BaseModel):
    card_uid: str = Field(..., min_length=1)
    plan_type: Literal["HOURLY", "DAILY", "MONTHLY"] = "HOURLY"


class CheckOutPayload(BaseModel):
    card_uid: str = Field(..., min_length=1)


def calc_fee(plan_type: str, time_in: str, time_out: str) -> int:
    if plan_type == "MONTHLY":
        return 0
    dt_in = datetime.fromisoformat(time_in)
    dt_out = datetime.fromisoformat(time_out)
    seconds = max((dt_out - dt_in).total_seconds(), 1)
    if plan_type == "DAILY":
        return max(1, math.ceil(seconds / 86400)) * DAILY_RATE
    return max(1, math.ceil(seconds / 3600)) * HOURLY_RATE


init_db()
app = FastAPI(title="Hệ Thống Đỗ Xe Tự Động - ESP32")
app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_methods=["*"],
    allow_headers=["*"],
)


@app.get("/")
def index():
    return FileResponse(str(STATIC_DIR / "index.html"))


@app.get("/api/state")
def get_state():
    with get_db() as conn:
        slot_rows = conn.execute(
            "SELECT slot_id, occupied, updated_at FROM slots ORDER BY slot_id"
        ).fetchall()
        active_rows = conn.execute(
            "SELECT id, card_uid, plan_type, time_in FROM records WHERE status='IN' ORDER BY id DESC"
        ).fetchall()
        log_rows = conn.execute(
            "SELECT id, card_uid, plan_type, time_in, time_out, fee, status FROM records ORDER BY id DESC LIMIT 20"
        ).fetchall()
        rev = conn.execute(
            "SELECT COALESCE(SUM(fee), 0) AS total FROM records WHERE status='OUT'"
        ).fetchone()["total"]

    slots = [dict(r) for r in slot_rows]
    free_slots = sum(1 for s in slots if s["occupied"] == 0)
    latest_image_at = (
        datetime.fromtimestamp(LATEST_IMAGE_PATH.stat().st_mtime).isoformat(timespec="seconds")
        if LATEST_IMAGE_PATH.exists()
        else None
    )
    return {
        "total_slots": len(slots),
        "free_slots": free_slots,
        "occupied_slots": len(slots) - free_slots,
        "slots": slots,
        "active": [dict(r) for r in active_rows],
        "logs": [dict(r) for r in log_rows],
        "revenue": rev,
        "latest_image_at": latest_image_at,
    }


@app.post("/api/upload")
async def upload_image(request: Request):
    data = await request.body()
    if not data:
        raise HTTPException(status_code=400, detail="Không có dữ liệu ảnh!")
    LATEST_IMAGE_PATH.write_bytes(data)
    stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    (UPLOAD_DIR / f"cam_{stamp}.jpg").write_bytes(data)
    return {"ok": True, "size": len(data), "url": "/api/latest-image"}


@app.get("/api/latest-image")
def get_latest_image():
    if not LATEST_IMAGE_PATH.exists():
        raise HTTPException(status_code=404, detail="Chưa có ảnh từ camera!")
    return FileResponse(str(LATEST_IMAGE_PATH), media_type="image/jpeg")


@app.post("/api/slots")
def update_slots(payload: SlotsPayload):
    now = datetime.now().isoformat(timespec="seconds")
    with get_db() as conn:
        for slot_id, occupied in payload.slots.items():
            conn.execute(
                """
                INSERT INTO slots (slot_id, occupied, updated_at)
                VALUES (?, ?, ?)
                ON CONFLICT(slot_id) DO UPDATE SET
                    occupied = excluded.occupied,
                    updated_at = excluded.updated_at
                """,
                (slot_id, 1 if occupied else 0, now),
            )
    return {"ok": True}


@app.post("/api/checkin")
def checkin(payload: CheckInPayload):
    uid = payload.card_uid.strip().upper()
    now = datetime.now().isoformat(timespec="seconds")
    with get_db() as conn:
        free_slots = conn.execute(
            "SELECT COUNT(*) AS c FROM slots WHERE occupied = 0"
        ).fetchone()["c"]
        if free_slots == 0:
            raise HTTPException(status_code=400, detail="Bãi xe đã đầy!")
        existing = conn.execute(
            "SELECT id FROM records WHERE card_uid = ? AND status = 'IN'", (uid,)
        ).fetchone()
        if existing:
            raise HTTPException(status_code=409, detail="Thẻ này đang ở trong bãi!")
        conn.execute(
            "INSERT INTO records (card_uid, plan_type, time_in, status) VALUES (?, ?, ?, 'IN')",
            (uid, payload.plan_type, now),
        )
    return {"ok": True, "card_uid": uid, "plan_type": payload.plan_type, "time_in": now}


@app.post("/api/checkout")
def checkout(payload: CheckOutPayload):
    uid = payload.card_uid.strip().upper()
    now = datetime.now().isoformat(timespec="seconds")
    with get_db() as conn:
        row = conn.execute(
            "SELECT id, plan_type, time_in FROM records WHERE card_uid = ? AND status = 'IN' ORDER BY id DESC LIMIT 1",
            (uid,),
        ).fetchone()
        if not row:
            raise HTTPException(status_code=404, detail="Không tìm thấy lượt vào của thẻ này!")
        fee = calc_fee(row["plan_type"], row["time_in"], now)
        conn.execute(
            "UPDATE records SET time_out = ?, fee = ?, status = 'OUT' WHERE id = ?",
            (now, fee, row["id"]),
        )
    return {"ok": True, "card_uid": uid, "plan_type": row["plan_type"], "fee": fee, "time_out": now}
