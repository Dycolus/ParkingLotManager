"""FastAPI backend for Smart Parking System (Nhóm 12)."""

from __future__ import annotations

import asyncio
import math
import time
from datetime import datetime
from pathlib import Path
from typing import Literal

from fastapi import FastAPI, File, Form, HTTPException, Request, UploadFile
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import FileResponse, Response, StreamingResponse
from fastapi.staticfiles import StaticFiles
from pydantic import BaseModel, Field

from app.database import BASE_DIR, DEFAULT_DB_PATH, db_session, init_db

UPLOAD_DIR = BASE_DIR / "uploads"
STATIC_DIR = BASE_DIR / "static"

HOURLY_RATE = 5000
DAILY_RATE = 20000


class SlotsPayload(BaseModel):
    slots: dict[str, bool] = Field(
        ...,
        description="Mapping of slot_id (S1..S4) to occupied state (True=occupied, False=free).",
    )


class CheckInPayload(BaseModel):
    card_uid: str = Field(..., min_length=1)
    plan_type: Literal["HOURLY", "DAILY", "MONTHLY"] = "HOURLY"
    plate_number: str = ""


class CheckOutPayload(BaseModel):
    card_uid: str = Field(..., min_length=1)
    plate_number: str = ""
    verify_plate: bool = False


def normalize_plate(plate: str) -> str:
    """Normalize license plate for comparison (uppercase alphanumeric only)."""
    return "".join(ch for ch in plate.upper() if ch.isalnum())


class MonthlyCardPayload(BaseModel):
    card_uid: str = Field(..., min_length=1)
    owner_name: str = Field(..., min_length=1)
    plate_number: str = ""
    expire_date: str = Field(..., description="ISO date YYYY-MM-DD")


def calculate_fee(
    plan_type: str,
    time_in_iso: str,
    time_out_iso: str,
    monthly_valid: bool,
) -> int:
    """Compute parking fee in VND based on plan type and duration."""
    if plan_type == "MONTHLY" and monthly_valid:
        return 0

    t_in = datetime.fromisoformat(time_in_iso)
    t_out = datetime.fromisoformat(time_out_iso)
    elapsed_seconds = max((t_out - t_in).total_seconds(), 1)

    if plan_type == "DAILY":
        days = max(1, math.ceil(elapsed_seconds / 86400))
        return days * DAILY_RATE

    hours = max(1, math.ceil(elapsed_seconds / 3600))
    return hours * HOURLY_RATE


def create_app(
    db_path: Path = DEFAULT_DB_PATH,
    upload_dir: Path = UPLOAD_DIR,
) -> FastAPI:
    """Application factory for testability and production serving."""
    init_db(db_path)
    upload_dir.mkdir(parents=True, exist_ok=True)
    STATIC_DIR.mkdir(parents=True, exist_ok=True)

    app = FastAPI(title="Smart Parking System - Nhóm 12", version="1.0.0")
    app.add_middleware(
        CORSMiddleware,
        allow_origins=["*"],
        allow_methods=["*"],
        allow_headers=["*"],
    )
    app.mount("/uploads", StaticFiles(directory=str(upload_dir)), name="uploads")

    live_frames: dict[str, bytes] = {}
    live_timestamps: dict[str, float] = {}

    @app.post("/api/stream/frame/{gate}")
    async def push_stream_frame(gate: str, request: Request) -> dict[str, str]:
        g = gate.strip().upper()
        if g not in ("IN", "OUT"):
            raise HTTPException(status_code=400, detail="Gate must be IN or OUT")
        content = await request.body()
        if not content:
            raise HTTPException(status_code=400, detail="Empty frame")
        live_frames[g] = content
        live_timestamps[g] = time.time()
        return {"status": "ok", "gate": g}

    @app.get("/api/stream/{gate}/latest.jpg")
    def get_latest_frame(gate: str) -> Response:
        g = gate.strip().upper()
        frame = live_frames.get(g)
        if not frame:
            raise HTTPException(status_code=404, detail="No live frame yet")
        return Response(content=frame, media_type="image/jpeg")

    @app.get("/api/stream/{gate}")
    async def stream_camera(gate: str) -> StreamingResponse:
        g = gate.strip().upper()
        if g not in ("IN", "OUT"):
            raise HTTPException(status_code=400, detail="Gate must be IN or OUT")

        async def frame_generator():
            last_sent = 0.0
            while True:
                ts = live_timestamps.get(g, 0.0)
                frame = live_frames.get(g)
                if frame and ts > last_sent:
                    last_sent = ts
                    yield (
                        b"--frame\r\n"
                        b"Content-Type: image/jpeg\r\n\r\n" + frame + b"\r\n"
                    )
                await asyncio.sleep(0.08)

        return StreamingResponse(
            frame_generator(),
            media_type="multipart/x-mixed-replace; boundary=frame",
        )

    @app.get("/")
    def serve_dashboard() -> FileResponse:
        index_file = STATIC_DIR / "index.html"
        if not index_file.exists():
            raise HTTPException(status_code=404, detail="Dashboard not found")
        return FileResponse(str(index_file))

    @app.get("/api/health")
    def health() -> dict[str, str]:
        return {"status": "ok", "team": "Nhom 12"}

    @app.post("/api/slots")
    def update_slots(payload: SlotsPayload) -> dict[str, object]:
        now = datetime.now().isoformat(timespec="seconds")
        with db_session(db_path) as conn:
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
            rows = conn.execute("SELECT slot_id, occupied FROM slots ORDER BY slot_id").fetchall()
        free_slots = sum(1 for r in rows if r["occupied"] == 0)
        return {"total_slots": len(rows), "free_slots": free_slots}

    @app.post("/api/checkin")
    def checkin(payload: CheckInPayload) -> dict[str, object]:
        uid = payload.card_uid.strip().upper()
        now = datetime.now().isoformat(timespec="seconds")

        with db_session(db_path) as conn:
            slots = conn.execute("SELECT occupied FROM slots").fetchall()
            free_slots = sum(1 for s in slots if s["occupied"] == 0)
            if free_slots <= 0:
                raise HTTPException(status_code=409, detail="Bãi đỗ xe đã đầy")

            existing = conn.execute(
                "SELECT id FROM tickets WHERE card_uid = ? AND status = 'ACTIVE'",
                (uid,),
            ).fetchone()
            if existing:
                raise HTTPException(status_code=409, detail="Thẻ này đang ở trong bãi")

            plan = payload.plan_type
            plate = normalize_plate(payload.plate_number)
            card = conn.execute(
                "SELECT expire_date, plate_number FROM monthly_cards WHERE card_uid = ?",
                (uid,),
            ).fetchone()
            if card and card["expire_date"] >= now[:10]:
                plan = "MONTHLY"
            if not plate and card and card["plate_number"]:
                plate = normalize_plate(card["plate_number"])

            cur = conn.execute(
                """
                INSERT INTO tickets (card_uid, plate_number, plan_type, time_in, status)
                VALUES (?, ?, ?, ?, 'ACTIVE')
                """,
                (uid, plate, plan, now),
            )
            ticket_id = cur.lastrowid

        return {
            "ticket_id": ticket_id,
            "card_uid": uid,
            "plate_number": plate,
            "plan_type": plan,
            "time_in": now,
            "free_slots": free_slots,
        }

    @app.post("/api/checkout")
    def checkout(payload: CheckOutPayload) -> dict[str, object]:
        uid = payload.card_uid.strip().upper()
        now = datetime.now().isoformat(timespec="seconds")

        with db_session(db_path) as conn:
            ticket = conn.execute(
                """
                SELECT * FROM tickets
                WHERE card_uid = ? AND status = 'ACTIVE'
                ORDER BY id DESC LIMIT 1
                """,
                (uid,),
            ).fetchone()
            if not ticket:
                raise HTTPException(status_code=404, detail="Không tìm thấy lượt gửi đang hoạt động")

            card = conn.execute(
                "SELECT expire_date, plate_number FROM monthly_cards WHERE card_uid = ?",
                (uid,),
            ).fetchone()
            expected_plate = normalize_plate(ticket["plate_number"] or "")
            if not expected_plate and card and card["plate_number"]:
                expected_plate = normalize_plate(card["plate_number"])

            exit_plate = normalize_plate(payload.plate_number)
            if payload.verify_plate or exit_plate:
                if not exit_plate:
                    raise HTTPException(
                        status_code=403,
                        detail="Không nhận diện được biển số xe! Không được phép ra",
                    )
                if not expected_plate:
                    raise HTTPException(
                        status_code=403,
                        detail="Xe chưa có biển số lúc vào! Không được phép ra",
                    )
                if exit_plate != expected_plate:
                    raise HTTPException(
                        status_code=403,
                        detail=f"Biển số không khớp ({exit_plate} != {expected_plate})! Không được phép ra",
                    )

            monthly_valid = bool(card and card["expire_date"] >= now[:10])
            fee = calculate_fee(ticket["plan_type"], ticket["time_in"], now, monthly_valid)

            conn.execute(
                """
                UPDATE tickets
                SET time_out = ?, fee = ?, status = 'COMPLETED'
                WHERE id = ?
                """,
                (now, fee, ticket["id"]),
            )

        return {
            "ticket_id": ticket["id"],
            "card_uid": uid,
            "plate_number": expected_plate or exit_plate,
            "plan_type": ticket["plan_type"],
            "time_in": ticket["time_in"],
            "time_out": now,
            "fee": fee,
            "monthly_valid": monthly_valid,
        }

    @app.post("/api/upload-image")
    async def upload_image(
        request: Request,
        card_uid: str = Form(default=""),
        action: Literal["IN", "OUT"] = Form(default="IN"),
        file: UploadFile | None = File(default=None),
    ) -> dict[str, str]:
        uid = (card_uid or request.headers.get("X-Card-UID", "UNKNOWN")).strip().upper()
        act = (request.headers.get("X-Action", action) or "IN").strip().upper()
        if act not in ("IN", "OUT"):
            act = "IN"

        if file is not None:
            content = await file.read()
        else:
            content = await request.body()

        if not content:
            raise HTTPException(status_code=400, detail="Empty image payload")

        stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
        filename = f"{uid}_{act}_{stamp}.jpg"
        dest = upload_dir / filename
        dest.write_bytes(content)
        rel_url = f"/uploads/{filename}"

        col = "image_in_path" if act == "IN" else "image_out_path"
        with db_session(db_path) as conn:
            row = conn.execute(
                "SELECT id FROM tickets WHERE card_uid = ? ORDER BY id DESC LIMIT 1",
                (uid,),
            ).fetchone()
            if row:
                conn.execute(f"UPDATE tickets SET {col} = ? WHERE id = ?", (rel_url, row["id"]))

        return {"status": "saved", "image_url": rel_url, "card_uid": uid, "action": act}

    @app.get("/api/monthly-cards")
    def list_monthly_cards() -> list[dict[str, object]]:
        with db_session(db_path) as conn:
            rows = conn.execute(
                "SELECT * FROM monthly_cards ORDER BY created_at DESC"
            ).fetchall()
        return [dict(r) for r in rows]

    @app.post("/api/monthly-cards")
    def upsert_monthly_card(payload: MonthlyCardPayload) -> dict[str, object]:
        uid = payload.card_uid.strip().upper()
        now = datetime.now().isoformat(timespec="seconds")
        with db_session(db_path) as conn:
            conn.execute(
                """
                INSERT INTO monthly_cards (card_uid, owner_name, plate_number, plan_type, expire_date, created_at)
                VALUES (?, ?, ?, 'MONTHLY', ?, ?)
                ON CONFLICT(card_uid) DO UPDATE SET
                    owner_name = excluded.owner_name,
                    plate_number = excluded.plate_number,
                    expire_date = excluded.expire_date
                """,
                (uid, payload.owner_name.strip(), payload.plate_number.strip(), payload.expire_date, now),
            )
        return {"status": "ok", "card_uid": uid, "expire_date": payload.expire_date}

    @app.get("/api/dashboard")
    def get_dashboard() -> dict[str, object]:
        with db_session(db_path) as conn:
            slots = [
                dict(r)
                for r in conn.execute("SELECT * FROM slots ORDER BY slot_id").fetchall()
            ]
            tickets = [
                dict(r)
                for r in conn.execute(
                    "SELECT * FROM tickets ORDER BY id DESC LIMIT 30"
                ).fetchall()
            ]
            revenue_row = conn.execute(
                "SELECT COALESCE(SUM(fee), 0) AS total_fee FROM tickets WHERE status = 'COMPLETED'"
            ).fetchone()
            active_row = conn.execute(
                "SELECT COUNT(*) AS cnt FROM tickets WHERE status = 'ACTIVE'"
            ).fetchone()
            monthly_cards = [
                dict(r)
                for r in conn.execute("SELECT * FROM monthly_cards ORDER BY created_at DESC").fetchall()
            ]

        free_slots = sum(1 for s in slots if s["occupied"] == 0)
        return {
            "total_slots": len(slots),
            "free_slots": free_slots,
            "active_vehicles": active_row["cnt"],
            "total_revenue": revenue_row["total_fee"],
            "slots": slots,
            "tickets": tickets,
            "monthly_cards": monthly_cards,
        }

    return app


app = create_app()
