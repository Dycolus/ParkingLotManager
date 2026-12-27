"""Automated API tests for the Smart Parking System backend."""

from __future__ import annotations

from pathlib import Path

from fastapi.testclient import TestClient

from app.main import create_app


def make_client(tmp_path: Path) -> TestClient:
    app = create_app(db_path=tmp_path / "test.db", upload_dir=tmp_path / "uploads")
    return TestClient(app)


def test_health_and_initial_slots(tmp_path: Path) -> None:
    client = make_client(tmp_path)
    res = client.get("/api/health")
    assert res.status_code == 200
    assert res.json()["status"] == "ok"

    dash = client.get("/api/dashboard").json()
    assert dash["total_slots"] == 4
    assert dash["free_slots"] == 4


def test_hourly_checkin_checkout_and_image_upload(tmp_path: Path) -> None:
    client = make_client(tmp_path)

    res_in = client.post("/api/checkin", json={"card_uid": "a1b2c3d4", "plan_type": "HOURLY"})
    assert res_in.status_code == 200
    assert res_in.json()["card_uid"] == "A1B2C3D4"

    img_in = client.post(
        "/api/upload-image",
        data={"card_uid": "A1B2C3D4", "action": "IN"},
        files={"file": ("in.jpg", b"fake-jpeg-bytes", "image/jpeg")},
    )
    assert img_in.status_code == 200
    assert img_in.json()["image_url"].startswith("/uploads/A1B2C3D4_IN_")

    res_out = client.post("/api/checkout", json={"card_uid": "A1B2C3D4"})
    assert res_out.status_code == 200
    assert res_out.json()["fee"] == 5000

    dash = client.get("/api/dashboard").json()
    assert dash["total_revenue"] == 5000
    assert dash["tickets"][0]["image_in_path"] != ""


def test_full_parking_rejects_checkin(tmp_path: Path) -> None:
    client = make_client(tmp_path)
    res_slots = client.post(
        "/api/slots",
        json={"slots": {"S1": True, "S2": True, "S3": True, "S4": True}},
    )
    assert res_slots.status_code == 200
    assert res_slots.json()["free_slots"] == 0

    res_in = client.post("/api/checkin", json={"card_uid": "CAFEBABE", "plan_type": "DAILY"})
    assert res_in.status_code == 409


def test_monthly_card_is_free_when_valid(tmp_path: Path) -> None:
    client = make_client(tmp_path)
    res_card = client.post(
        "/api/monthly-cards",
        json={
            "card_uid": "11223344",
            "owner_name": "Pham Hoang Duy",
            "plate_number": "29A-999.99",
            "expire_date": "2099-12-31",
        },
    )
    assert res_card.status_code == 200

    res_in = client.post("/api/checkin", json={"card_uid": "11223344", "plan_type": "HOURLY"})
    assert res_in.status_code == 200
    assert res_in.json()["plan_type"] == "MONTHLY"

    res_out = client.post("/api/checkout", json={"card_uid": "11223344"})
    assert res_out.status_code == 200
    assert res_out.json()["fee"] == 0
    assert res_out.json()["monthly_valid"] is True
