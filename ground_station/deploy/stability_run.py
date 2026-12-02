"""Whole-system stability run on the Pi (PLAN 8.6 + 11.5): S3 camera + C6 sensor hub over LoRa + Pi backend.

    python3 stability_run.py --minutes 30

Records a session (labelled as a system test), samples /api/state once per second, then checks the recording
against what the live backend saw. Prints one JSON summary at the end. Uses only the standard library.
"""
import argparse
import json
import pathlib
import subprocess
import time
import urllib.request

BASE = "http://127.0.0.1:8000"
SESSIONS = pathlib.Path.home() / "ares" / "benchmarks" / "sessions"


def get(path):
    return json.load(urllib.request.urlopen(BASE + path, timeout=3))


def post(path):
    return json.load(urllib.request.urlopen(urllib.request.Request(BASE + path, b"", method="POST"), timeout=3))


def vc(*args):
    return subprocess.run(["vcgencmd", *args], capture_output=True, text=True).stdout.strip()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--minutes", type=float, default=30)
    args = parser.parse_args()
    start_state = get("/api/state")
    lora0 = start_state["lora"]["counts"]
    session = post("/api/recording/start")["session_id"]
    started = time.time()
    s = {"samples": 0, "lora_stale_s": 0, "camera_unavailable_s": 0, "c6_restarts": 0, "s3_restarts": 0,
         "radar_ok": 0, "mic_ok": 0, "devices_ok": 0, "lora_msgs_seen": 0, "events": 0, "voice": 0, "knock": 0,
         "max_temp_c": 0.0, "throttled_flags": set(), "seq_first": None, "seq_last": None, "seq_sent_total": 0,
         "camera_frames_first": None, "camera_frames_last": None, "min_mem_available_mb": None}
    last_seq = last_uptime = None
    try:
        while time.time() - started < args.minutes * 60:
            state = get("/api/state")
            s["samples"] += 1
            lora, camera = state["lora"], state["camera"]
            if lora["status"] != "RECEIVING":
                s["lora_stale_s"] += 1
            message = lora["message"]
            if message and message["node_id"] == 1 and message["seq"] != last_seq:
                if last_seq is None:
                    s["seq_sent_total"] += 1  # the first message seen counts as sent
                else:
                    if message["seq"] < last_seq:
                        s["c6_restarts"] += 1
                        s["seq_sent_total"] += message["seq"]
                    else:
                        s["seq_sent_total"] += message["seq"] - last_seq
                last_seq = message["seq"]
                s["seq_first"] = s["seq_first"] or message["seq"]
                s["seq_last"] = message["seq"]
                s["lora_msgs_seen"] += 1
                s["radar_ok"] += message["radar"] is not None
                s["mic_ok"] += message["mic"] is not None
                s["devices_ok"] += message["devices"] is not None
                s["events"] += message["event_triggered"]
                s["voice"] += bool((message["mic"] or {}).get("voice"))
                s["knock"] += bool((message["mic"] or {}).get("knock"))
            if not camera["available"]:
                s["camera_unavailable_s"] += 1
            frame = camera["frame"] or {}
            uptime = frame.get("node_uptime_ms")
            if uptime is not None:
                if last_uptime is not None and uptime < last_uptime:
                    s["s3_restarts"] += 1
                last_uptime = uptime
            seq = frame.get("frame_id")
            if seq:
                s["camera_frames_first"] = s["camera_frames_first"] or seq
                s["camera_frames_last"] = seq
            temp = float(vc("measure_temp").split("=")[1].split("'")[0])
            s["max_temp_c"] = max(s["max_temp_c"], temp)
            s["throttled_flags"].add(vc("get_throttled").split("=")[1])
            with open("/proc/meminfo") as meminfo:
                available = next(int(line.split()[1]) for line in meminfo if line.startswith("MemAvailable")) // 1024
            s["min_mem_available_mb"] = min(s["min_mem_available_mb"] or available, available)
            time.sleep(max(0.0, 1 - (time.time() - started) % 1))
    finally:
        stopped = post("/api/recording/stop")
    end_state = get("/api/state")
    lora1 = end_state["lora"]["counts"]
    first = int(s["camera_frames_first"].rsplit("-", 1)[1]) if s["camera_frames_first"] else 0
    last = int(s["camera_frames_last"].rsplit("-", 1)[1]) if s["camera_frames_last"] else 0
    kinds = {}
    for line in (SESSIONS / session / "events.jsonl").read_text().splitlines():
        kind = json.loads(line)["kind"]
        kinds[kind] = kinds.get(kind, 0) + 1
    duration = time.time() - started
    received = lora1["received"] - lora0["received"]
    summary = {
        "label": "SYSTEM TEST (not study data)", "session_id": session, "duration_min": round(duration / 60, 1),
        "lora": {"c6_sent_by_seq": s["seq_sent_total"], "pi_received": received,
                 "lost": lora1["lost"] - lora0["lost"],
                 "corrupted": (lora1["rejected"] + lora1["radio_crc_errors"]) - (lora0["rejected"] + lora0["radio_crc_errors"]),
                 "delivery": round(received / s["seq_sent_total"], 4) if s["seq_sent_total"] else None,
                 "stale_seconds": s["lora_stale_s"], "c6_restarts": s["c6_restarts"],
                 "messages_sampled": s["lora_msgs_seen"],
                 "radar_ok_share": round(s["radar_ok"] / max(1, s["lora_msgs_seen"]), 4),
                 "mic_ok_share": round(s["mic_ok"] / max(1, s["lora_msgs_seen"]), 4),
                 "devices_ok_share": round(s["devices_ok"] / max(1, s["lora_msgs_seen"]), 4),
                 "events_sampled": s["events"], "voice": s["voice"], "knock": s["knock"]},
        "camera": {"frames_fetched": last - first + 1 if last else 0,
                   "fps": round((last - first + 1) / duration, 2) if last else 0,
                   "unavailable_seconds": s["camera_unavailable_s"], "s3_restarts": s["s3_restarts"]},
        "recording": {"events_by_kind": kinds, "frames_in_manifest": stopped.get("frames"),
                      "lora_messages_recorded": kinds.get("lora_message", 0)},
        "pi": {"max_temp_c": s["max_temp_c"], "throttled": sorted(s["throttled_flags"]),
               "min_mem_available_mb": s["min_mem_available_mb"]},
    }
    print(json.dumps(summary, indent=1))


if __name__ == "__main__":
    main()
