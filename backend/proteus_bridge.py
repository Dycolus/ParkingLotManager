"""Serial-to-HTTP bridge for Proteus COMPIM simulation.

Usage:
    python proteus_bridge.py --port COM2 --baud 9600 --api http://127.0.0.1:8000
"""

from __future__ import annotations

import argparse
import json

import httpx
import serial


def run_bridge(port: str, baud: int, api_base: str) -> None:
    print(f"[Proteus Bridge] Listening on {port} @ {baud} -> {api_base}")
    with serial.Serial(port, baud, timeout=1) as ser, httpx.Client(timeout=5.0) as client:
        while True:
            raw = ser.readline().decode("utf-8", errors="ignore").strip()
            if not raw:
                continue
            print(f"[RX] {raw}")
            try:
                msg = json.loads(raw)
                event = msg.get("event")
                if event == "slots":
                    client.post(f"{api_base}/api/slots", json={"slots": msg["slots"]})
                elif event == "checkin":
                    res = client.post(
                        f"{api_base}/api/checkin",
                        json={"card_uid": msg["uid"], "plan_type": msg.get("plan", "HOURLY")},
                    )
                    ser.write((res.text + "\n").encode("utf-8"))
                elif event == "checkout":
                    res = client.post(f"{api_base}/api/checkout", json={"card_uid": msg["uid"]})
                    ser.write((res.text + "\n").encode("utf-8"))
            except Exception as exc:
                print(f"[ERR] {exc}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="COM2")
    parser.add_argument("--baud", type=int, default=9600)
    parser.add_argument("--api", default="http://127.0.0.1:8000")
    args = parser.parse_args()
    run_bridge(args.port, args.baud, args.api)
