# ARES benchmark report — measured performance as of 3 December 2026

All numbers below were **measured on the ARES hardware** unless a row says otherwise. Each table states the
setup, the sample size and the limits. Lab conditions are proxies (an indoor room, not smoke or rubble), and
nothing here is a study result: the study protocol (PLAN.md step 5.1) is not frozen yet, so these are system
tests. Laptop timings are labelled as laptop and are never used as Pi timings.

Source records: `docs/validation/*-2026-12-02.md`, `docs/results/pilot-trial-2026-10-31.md`, the Pi service
logs (`journalctl -u ares-lora`) and the C6 console logs of 3 December. Figures 1 (data flow) and 3 (device-count
drift) are drawn in the shared doc version of this report.

## Key results

| Measure | Result | Conditions | Section |
|---|---|---|---|
| Camera frame rate at the Pi | **4.42 fps** (30 s run); **4.97 fps** (14-min run) | up from 1.25 fps before camera tuning | 3 |
| Person detection on the Pi 4 (YOLOX-Nano) | **135 ms** median, 234 ms p95 | detector alone, n = 200 | 2 |
| On-device person model (S3) | **9.99 runs/s**, 58–76 ms per inference | model on its own core | 4 |
| LoRa delivery | **179/179 (100%)** bench; 98.7% over 14 min | 38-byte message, 83 ms on air, SF7 | 5 |
| LoRa at about 5 m | 57/60 (95.0%), −78 dBm mean | before the radio fixes; not yet retested | 5 |
| Knock and voice | **3/3 knocks, 3/3 "help", 0 false events** | one person, 1 m, quiet room | 6.1 |
| Nearby devices | **15–33 → 0–2** after background filtering | drifts to 4–10 within 20 min | 6.2 |
| Empty scene | camera **0/391** frames; fused "no person" **98.1%** | 90 s, one easy scene | 7 |
| Sensor hub uptime | **29 min, 0 restarts** (fw 0.7), against about one restart every 6 min (fw 0.5) | console logged | 8 |
| Fusion in the earlier pilot | **F1 0.878**, against 0.836 on-device and 0.860 laptop | 31 Oct, previous setup, one participant | 9 |

## 1. System under test

| Part | Hardware | Software / firmware | Role |
|---|---|---|---|
| Vision node | ESP32-S3 (8 MB flash, 8 MB PSRAM) + OV7670 camera, 320×240 | `ares-node-0.6`: tuned OV7670 registers, TFLite Micro person model (int8, 96×96) in its own task on core 1, web server on core 0 | Sends JPEG frames + on-device person score to the Pi over Wi-Fi (2.4 GHz phone hotspot) |
| Sensor hub | ESP32-C6 + LD2410C 24 GHz radar (UART), INMP441 MEMS mic (I2S, 16 kHz), NEO-6M GPS, Indiesemic ISC-SX1262-B LoRa | `ares-hub-0.7` | Radar, voice/knock, nearby-device and GPS summary in one 38-byte LoRa message per second, sooner on events |
| Ground station | Raspberry Pi 4 Model B, 8 GB, Raspberry Pi OS Bookworm 64-bit + second ISC-SX1262-B on SPI | Python 3.12, FastAPI, ONNX Runtime 1.31.1 (CPU), YOLOX-Nano 416×416; LoRa receiver service | Person detection, fusion, explanation, dashboard |

LoRa settings: 866.0 MHz, SF7, 125 kHz bandwidth, coding rate 4/5, preamble 8, explicit header, CRC on, sync
word 0x1424, transmit power +14 dBm (25 mW), image calibration for 863–870 MHz on both radios.

Radar configuration as read from the unit (firmware V2.04.23022511): max moving gate 2 and max still gate 2
(0.75 m per gate, so about 2.25 m range); "no one" delay 5 s. Gate thresholds not yet tuned to an
empty-room survey.

## 2. Person detector on the Raspberry Pi 4

Setup: one real 320×240 JPEG from the S3 camera, 20 warm-up runs, then 200 timed runs of the detector
(`pi4` profile, 4 inference threads). 2 December 2026.

**Table 1 — YOLOX-Nano latency on the Pi 4 (n = 200 per row).**

| Condition | Stage | Median | p95 | Min | Max | Rate at median |
|---|---|---|---|---|---|---|
| Detector alone | Inference + decode | 135.0 ms | 233.5 ms | 134.3 ms | 303.8 ms | 7.4 fps |
| Detector alone | + JPEG decode and letterbox | 145.9 ms | 254.3 ms | 145.2 ms | 325.1 ms | 6.9 fps |
| Second detector running (contention test) | Inference + decode | 264.3 ms | 541.8 ms | 132.7 ms | 645.0 ms | 3.8 fps |
| Second detector running (contention test) | + JPEG decode and letterbox | 284.8 ms | 571.6 ms | 143.7 ms | 675.9 ms | 3.5 fps |

CPU temperature rose from 43.3 °C to 49.6 °C during the test; no undervoltage or throttling
(`get_throttled = 0x0`). On 3 December, after 3 h 54 min of continuous operation, the Pi read 54.5 °C,
still with no throttling.

Laptop reference (31 October, **laptop, not Pi**): median 21.4 ms, p95 42.3 ms. The Pi 4 is about 6× slower.

Limit: one frame, one session. The live pipeline figures in Table 2 are the better guide to sustained speed.

## 3. Camera pipeline (S3 → Wi-Fi → Pi)

Setup: Pi backend measuring tool (`ares.measure`), 30 s per run, no dashboard viewers.

**Table 2 — Frame rate and latency at the Pi.**

| Configuration | Camera fps | Fetch p50 / p95 | Frame age p50 / p95 | Pi detector p50 / p95 | Frames the detector ran on |
|---|---|---|---|---|---|
| Baseline: fw 0.4, 0.5 s polling interval | 1.25 | 315 / 365 ms | 408 / 790 ms | 145 / 267 ms | 100% |
| fw 0.5 (tuned camera), 0.01 s interval | 3.74 | 191 / 236 ms | 129 / 1001 ms | 145 / 335 ms | 94% |
| **fw 0.6 (on-device model in its own core)** | **4.42** | 174 / 245 ms | 116 / 1147 ms | 156 / 319 ms | 89% |
| fw 0.6, 14-minute run (2 Dec, evening) | **4.97** | — | no gap > 3 s | 155 ms median | 87.5% |

The frame rate went from 1.25 to 4.42–4.97 fps (3.5–4×). At this rate the Pi detector (about 150 ms per frame)
becomes the limit: it always takes the newest frame and skips 11–13% of them.

Vision node counters read on 3 December (`/health`): 3.64 h without a restart, 71,508 frames served,
**0 capture failures**, 1 Wi-Fi disconnect, Wi-Fi signal −41 to −44 dBm.

Image quality: writing the Linux `ov7670` register values (gamma on, gain ceiling 8× instead of 128×, simple
white balance) removed a strong blue/purple cast and reduced noise. This is a visual comparison only
(`docs/validation/camera-before-tuning-2026-12-02.jpg`, `camera-after-tuning-2026-12-02.jpg`); no accuracy
gain is claimed from it.

| Before tuning (fw 0.4, JPEG q80, 18.9 KB) | After tuning (fw 0.5, JPEG q60, 12.4 KB) |
|---|---|
| ![Camera frame before register tuning](../validation/camera-before-tuning-2026-12-02.jpg) | ![Camera frame after register tuning](../validation/camera-after-tuning-2026-12-02.jpg) |

**Figure 2 — OV7670 frames at 320×240, same desk, indoor light, not the same framing.** Visual comparison only.

## 4. On-device person model (ESP32-S3)

**Table 3 — TensorFlow Lite Micro person model on the S3.**

| Measure | fw 0.3 (31 Oct, model runs in the capture path) | fw 0.6 (2–3 Dec, model in its own task on core 1) |
|---|---|---|
| Inference time | p50 58 ms, p95 59 ms, max 60 ms | 68–76 ms (spot readings, not a distribution) |
| Pre-processing (crop, downscale, grayscale) | p50 24 ms, p95 25 ms | about 30 ms (spot reading) |
| Model runs per second | once per captured frame | **9.99/s average** (130,859 runs in 3.64 h) |
| Age of the scored frame when sent | — | about 87 ms (observed) |
| Model memory | 122,572 B tensor arena, internal SRAM | same |

## 5. LoRa link (C6 → Pi)

Each message is 38 bytes with a CRC-16, takes 82–83 ms on air (measured on the C6) and is sent once per
second plus on events (never closer than 300 ms), so the radio is busy about 8% of the time.

**Table 4 — Delivery.** "Delivered" means received and decoded by the Pi. In every run, all losses were
radio CRC errors, not missing packets.

| Run | Distance | Firmware / radio settings | Delivered | CRC errors | RSSI / SNR at the Pi |
|---|---|---|---|---|---|
| 60 s, 2 Dec | under 2 m, same desk | fw 0.2, +10 dBm via the +22 dBm amplifier setting | 58/60 (96.7%) | 2 | −44.8 dBm / 11.4 dB (mean) |
| 60 s, 2 Dec | about 5 m (wall not recorded) | fw 0.2 | 57/60 (95.0%) | 3 | −78.4 dBm mean, −99.0 weakest / 10.2 dB |
| 3 min, 2 Dec | bench | fw 0.3: datasheet +14 dBm setting + TX-clamp fix | 176/180 (97.8%) | 4 | SNR 8.5–9.3 dB on the failed ones |
| 3 min, 2 Dec | bench | **+ image calibration for 863–870 MHz, boosted receiver gain** | **179/179 (100%)** | 0 | −35.3 dBm / 11.5 dB |
| 14.3 min, 2 Dec evening | bench | same | 1051/1065 (98.7%) | 14 | −35 dBm |
| 4.1 min, 3 Dec | bench | same, C6 fw 0.7 | 242/243 (99.6%) | 1 | −56 dBm median (−76 weakest) / 11.5 dB median |

Root cause of the early losses: after reset the SX1262 is calibrated for 902–928 MHz; the datasheet requires
an image calibration for the band in use. A noise survey found no outside interference on 866.0 MHz.

Limits: bench and about 5 m only. Range, through-wall performance and the 5 m test with the final settings
are **not measured yet**. The end-to-end delay from an event to the dashboard is not measured (needs a shared
time reference).

## 6. Sensor hub detectors

### 6.1 Voice and knock (microphone)
Rule: 16 ms frames at 16 kHz. A knock is a frame at least 18 dB above the learned background with a 12 dB jump,
that falls 15 dB below its own peak within 160 ms. Voice is speech-band (300–3000 Hz) energy at least 10 dB above
background in 10 of the last 25 frames, not within 500 ms of a knock.

**Table 5 — Development test (one person about 1 m from the mic, quiet room, background about −42 dBFS,
45 s per round).** Rounds 1–2 were earlier versions of the rule; round 3 is the current rule.

| Round | 3 knocks | "help" ×3 | 1 clap | False events in silence |
|---|---|---|---|---|
| 1 (onset only) | 3 knocks | heard as knocks; voice never | knock | none |
| 2 (decay to background) | 2 knocks + 2 false voice | voice | voice | none |
| **3 (current)** | **3 knocks** | **voice (8 messages)** | **knock** | **none** |

A clap counts as a knock (both are short, sharp sounds a person makes). One person, one room, three rounds:
the thresholds are tuning values, not a measured hit rate. Voice and knock events reached the Pi as separate
messages 0.3–0.5 s apart.

### 6.2 Nearby devices (Bluetooth and Wi-Fi probe requests)
Addresses are hashed on the C6 (SHA-256 with a new random salt at every boot) and never stored or sent raw;
only counts, types and the strongest signal go over LoRa.

**Table 6 — Device count in the same room, no new person arriving.**

| Firmware | Counting rule | Devices reported |
|---|---|---|
| 0.4–0.6 | every device at −85 dBm or stronger, seen in the last 15 s | 15–33 (strongest −29 to −38 dBm) |
| **0.7** | only −70 dBm or stronger; devices heard in the first 30 s after start are background and ignored | **27 learned as background; then 0–2 for the first minutes, rising to 4–10 within 10–20 min (median 5, max 15 over 29 min)** |

Team phones were nearby and not in airplane mode in all rows. Phones change their Bluetooth address about
every 15 minutes, so background phones can return as new devices; the 29-minute run shows this drift, so the background is re-learned (BOOT button) shortly before use.
Per-minute median count (Figure 3): 1 for the first 3 minutes, 3–6 from 4 to 15 minutes, 9–10 from 16 to 20 minutes
(peak 10 at 17 min, max 15), then 4–5 to the end. The dashboard shows the count as a range
("none", "1", "2–5", "6–20", "20+") and labels it "devices, not people". The planned phone-state test (screen
on, idle, airplane mode, powered off; PLAN 8.5) is **not done yet**.

## 7. Empty-scene check (false alarms)

Setup: 2 December, 90 s. Camera pointed down at a pile of objects with no person in the frame (dark, nearly
featureless). A cable lay over the radar and the operator was in the room.

**Table 7 — Empty scene, 90 s.**

| Source | Result |
|---|---|
| Camera (Pi YOLOX-Nano) | 0 of 391 frames said "person" (highest score 0.00) |
| Radar (via LoRa) | "presence" in 90 of 90 messages (100%) |
| Fused decision (Clear profile: camera 0.70, radar 0.30) | "no person" 98.1% of the time |

One easy scene. This is not a false-alarm rate for cluttered scenes. The radar cannot clear a scene on its own
in this room; its gate thresholds are still at the values shown in Section 1.

## 8. Reliability

**Table 8 — Running without restarts.**

| Unit | Run | Restarts / freezes | Notes |
|---|---|---|---|
| S3 vision node, fw 0.6 | 3.64 h (2–3 Dec) | 0 | 0 capture failures, 1 Wi-Fi disconnect |
| Pi ground station | 3 h 54 min | 0 | no throttling |
| C6 sensor hub, fw 0.4 | 14.3 min | 2 restarts (about 11 s silent each) | cause unknown at the time |
| C6 sensor hub, fw 0.5 | 60 min of Pi logs, 3 Dec | 10 gaps of 10–19 s (consistent with restarts; one confirmed by the message counter restarting), then **1 freeze** that needed a manual reset | see below |
| C6 sensor hub, fw 0.6 | 10 min, console logged | 0 | short run |
| C6 sensor hub, fw 0.7 | 29 min, console logged (3 Dec, 00:46–01:15) | 0 restarts, 0 silent periods, 0 failed sends (2,131 messages logged) | |

Root cause found for fw 0.4–0.5 (from the Bluetooth library source): the library kept a list of every device it
heard, and the main loop cleared that list while the Bluetooth task was adding to it. This can corrupt memory,
which can cause a restart or a freeze. fw 0.6 reads Bluetooth adverts directly (no shared list), adds a 5 s
watchdog that turns any future freeze into a restart, and reports the reason for the last restart in every LoRa
message. Since then, fw 0.6 and 0.7 ran 10 and 29 logged minutes without a restart; these are short runs, and a multi-hour run is still to do. The 29-minute log ended when the laptop lost both boards' USB connections at once (an external disconnect, not a C6 restart).

## 9. Earlier pilot (31 October 2026, previous configuration)

This is the only detection-accuracy data so far. It used the **previous setup**: a laptop ground station, a
Bluetooth radar, camera firmware 0.3 before tuning. One participant followed ten 30 s steps (300 s). It is a
pilot, not study data. Full record: `docs/results/pilot-trial-2026-10-31.md`.

**Table 9 — Per-observation detection performance in the pilot.**

| Source | n | Precision | Recall | F1 | Specificity | ROC-AUC |
|---|---|---|---|---|---|---|
| ESP32 on-device (TFLM, 96×96) | 257 frames | 0.969 | 0.735 | 0.836 | 0.954 | 0.837 |
| Laptop YOLOX-Nano | 257 frames | 0.964 | 0.776 | 0.860 | 0.943 | 0.879 |
| Radar presence flag | 2,481 reports | 0.702 | 1.000 | 0.825 | 0.000 | — |
| Fused decision, live (camera 0.70 / radar 0.30) | 248 ticks | 0.966 | 0.805 | **0.878** | 0.932 | — |

During a 29.7 s camera outage in the same pilot, camera-only recall fell to 0.00, while fusion kept 0.98
(49 ticks), because a missing sensor is left out rather than counted as "no person".
The on-device and laptop detectors agreed on 92.2% of frames (Cohen's κ = 0.844).

## 10. Not measured yet

- Detection accuracy of the **current** system (Pi detector, tuned camera, LoRa sensor hub): needs the frozen
  study protocol (step 5.1) and the study sessions.
- Top-view camera mode (step 4.3b), detection by condition (smoke, rubble proxies), and the fusion weights:
  all weights are priors, not calibrated.
- LoRa range beyond about 5 m, through walls, and with the final radio settings at distance.
- End-to-end delay from an event at the node to the dashboard.
- Radar empty-room survey and gate tuning.
- Phone-state device test (step 8.5), battery life, GPS fix outdoors (indoors there is no fix, so the position
  is entered by hand).

## 11. How to reproduce

| Measurement | Tool |
|---|---|
| Pi detector latency | one-off timing script (not in the repo); method in `docs/validation/pi4-detector-2026-12-02.md`: 20 warm-up + 200 timed calls of `YoloxPersonDetector.detect()`, `pi4` profile |
| Camera pipeline | `python -m ares.measure` on the Pi (30 s) |
| Stability run | `ground_station/deploy/stability_run.py` |
| LoRa delivery, RSSI, SNR | `journalctl -u ares-lora` and `/api/state` counters on the Pi |
| LoRa noise | `ground_station/deploy/lora_noise_survey.py` |
| C6 restarts | C6 console log on its USB port; restart reason in the LoRa `errors` byte (fw 0.6+) |
