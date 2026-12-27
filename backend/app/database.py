"""SQLite database initialization and helper operations for the Smart Parking System."""

from __future__ import annotations

import sqlite3
from contextlib import contextmanager
from datetime import datetime
from pathlib import Path
from typing import Iterator

BASE_DIR = Path(__file__).resolve().parent.parent
DEFAULT_DB_PATH = BASE_DIR / "parking.db"


def get_connection(db_path: Path = DEFAULT_DB_PATH) -> sqlite3.Connection:
    """Create a SQLite connection with row_factory enabled."""
    conn = sqlite3.connect(str(db_path), check_same_thread=False)
    conn.row_factory = sqlite3.Row
    return conn


@contextmanager
def db_session(db_path: Path = DEFAULT_DB_PATH) -> Iterator[sqlite3.Connection]:
    """Context manager that commits on success and closes the connection."""
    conn = get_connection(db_path)
    try:
        yield conn
        conn.commit()
    finally:
        conn.close()


def init_db(db_path: Path = DEFAULT_DB_PATH) -> None:
    """Create tables and seed the 4 parking slots (S1-S4) if empty."""
    with db_session(db_path) as conn:
        conn.executescript(
            """
            CREATE TABLE IF NOT EXISTS slots (
                slot_id TEXT PRIMARY KEY,
                occupied INTEGER NOT NULL DEFAULT 0,
                updated_at TEXT NOT NULL
            );

            CREATE TABLE IF NOT EXISTS monthly_cards (
                card_uid TEXT PRIMARY KEY,
                owner_name TEXT NOT NULL,
                plate_number TEXT DEFAULT '',
                plan_type TEXT NOT NULL DEFAULT 'MONTHLY',
                expire_date TEXT NOT NULL,
                created_at TEXT NOT NULL
            );

            CREATE TABLE IF NOT EXISTS tickets (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                card_uid TEXT NOT NULL,
                plate_number TEXT DEFAULT '',
                plan_type TEXT NOT NULL,
                time_in TEXT NOT NULL,
                time_out TEXT,
                fee INTEGER NOT NULL DEFAULT 0,
                image_in_path TEXT DEFAULT '',
                image_out_path TEXT DEFAULT '',
                status TEXT NOT NULL DEFAULT 'ACTIVE'
            );
            """
        )

        # Safe migration for existing databases missing plate_number on tickets
        cols = {
            row["name"]
            for row in conn.execute("PRAGMA table_info(tickets)").fetchall()
        }
        if "plate_number" not in cols:
            conn.execute("ALTER TABLE tickets ADD COLUMN plate_number TEXT DEFAULT ''")

        now = datetime.now().isoformat(timespec="seconds")
        for slot in ("S1", "S2", "S3", "S4"):
            conn.execute(
                "INSERT OR IGNORE INTO slots (slot_id, occupied, updated_at) VALUES (?, 0, ?)",
                (slot, now),
            )
