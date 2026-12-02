# YOLOX-Nano on the Raspberry Pi 4 — 2 December 2026 (MEASURED)

Plan step 2.6. Replaces the earlier "Pi-5 emulated on laptop" figure, which was never a Pi measurement.

## Setup
- Raspberry Pi 4 Model B, 8 GB, Bookworm 64-bit, Python 3.12, ONNX Runtime 1.31.1 (CPU provider).
- Model `ground_station/models/yolox_nano.onnx`, 416×416 input; detector profile `pi4` (4 inference threads, location label `PI4`).
- Input: one real 320×240 JPEG from the S3 camera (20,470 bytes).
- 20 warm-up runs, then 200 timed runs of `YoloxPersonDetector.detect()`.

## Results

| Condition | Stage | Median | p95 | Min | Max | Rate at median |
|---|---|---|---|---|---|---|
| Backend stopped (detector alone) | Inference + decode | 135.0 ms | 233.5 ms | 134.3 ms | 303.8 ms | 7.4 fps |
| Backend stopped (detector alone) | Incl. JPEG decode + letterbox | 145.9 ms | 254.3 ms | 145.2 ms | 325.1 ms | 6.9 fps |
| Live backend also running its detector | Inference + decode | 264.3 ms | 541.8 ms | 132.7 ms | 645.0 ms | 3.8 fps |
| Live backend also running its detector | Incl. JPEG decode + letterbox | 284.8 ms | 571.6 ms | 143.7 ms | 675.9 ms | 3.5 fps |

CPU temperature 43.3 → 49.6 °C; `vcgencmd get_throttled` = 0x0 (no undervoltage or throttling).

## Notes
- The "backend stopped" row is the detector's own speed on the Pi 4. The second pair shows what happens when two detectors share the 4 cores; in normal operation only the backend's detector runs.
- One frame, one session, no heatsink information recorded. Repeat under a long run (step 11.5) before quoting as sustained throughput.
- Laptop reference (31 Oct): median 21.4 ms, p95 42.3 ms — the Pi 4 is about 6× slower.
