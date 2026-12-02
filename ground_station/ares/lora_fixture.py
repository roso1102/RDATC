"""Fake C6 sensor hub: posts FIXTURE LoRa messages to the local backend, for testing without radios (PLAN 11.4).

Run on the same machine as the backend (the packet endpoint only accepts localhost):
    python -m ares.lora_fixture --seconds 60

Every message is clearly fake (node_id 250). Never use fixture sessions as measured data.
"""

import argparse
import time

import httpx

from . import lora_message

FIXTURE_NODE = 250


def message(seq: int, present: bool) -> bytes:
    flags = sum(lora_message.FLAGS[name] for name in ("radar_ok", "mic_ok", "devices_ok"))
    return lora_message.encode(
        node_id=FIXTURE_NODE, flags=flags, seq=seq % 65536, radar_state=3 if present else 0,
        moving_cm=180 if present else 0, moving_energy=55 if present else 3,
        still_cm=210 if present else 0, still_energy=40 if present else 2,
        mic_dbfs=-30 if present else -62, mic_events=lora_message.MIC_EVENTS["voice"] if present and seq % 7 == 0 else 0,
        devices=1 if present else 0, device_types=lora_message.DEVICE_TYPES["phone"] if present else 0,
        device_rssi_max=-60 if present else 0, battery_mv=4000)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--base", default="http://127.0.0.1:8000")
    parser.add_argument("--seconds", type=float, default=60)
    parser.add_argument("--toggle-s", type=float, default=10, help="switch person present/absent this often")
    parser.add_argument("--drop-every", type=int, default=0, help="skip every Nth message to exercise loss counting")
    args = parser.parse_args(argv)
    start, seq = time.monotonic(), 0
    with httpx.Client(timeout=3, trust_env=False) as client:
        while time.monotonic() - start < args.seconds:
            seq += 1
            present = int((time.monotonic() - start) // args.toggle_s) % 2 == 1
            if not (args.drop_every and seq % args.drop_every == 0):
                response = client.post(f"{args.base}/api/lora/packet", json={
                    "hex": message(seq, present).hex(), "rssi_dbm": -70.0, "snr_db": 9.0})
                print(f"seq {seq} present={present} -> {response.status_code}", flush=True)
            time.sleep(1)


if __name__ == "__main__":
    main()
