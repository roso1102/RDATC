# ARES — current interactive demonstration

**Aerial Reconnaissance Emergency Support System:** a camera node and a laptop ground station that tell responders whether a person is present. An ESP32-S3 with an OV7670 camera detects people on the chip itself (edge AI) and streams images over Wi-Fi; a 24 GHz radar reports presence and distance over Bluetooth; the laptop runs a second detector, fuses camera and radar, and shows everything on a web dashboard.

**Pilot results (one participant, one room, 5 min):** on-device ESP32 F1 0.836 (58 ms per inference, 300 KB model) vs laptop YOLOX-Nano F1 0.860, 92% agreement (κ 0.844); fused F1 0.878, and 98% recall during a 30 s camera outage where camera-only fell to 0%. Full report: [docs/results/pilot-trial-2026-10-31.md](docs/results/pilot-trial-2026-10-31.md), figures in [docs/results/figures](docs/results/figures).

## What is in this repository

| Folder | Contents |
|---|---|
| [firmware/ares_node](firmware/ares_node) | ESP32-S3 firmware (C++/Arduino, `ares-node-0.4`): camera capture, on-device TFLite Micro person detection, JPEG web server (`/capture`, `/health`, `/colorbar`), mDNS `ares.local`, Wi-Fi self-recovery |
| [ground_station](ground_station) | Laptop backend (Python/FastAPI): camera ingestion, YOLOX-Nano detection, radar BLE, fusion with six condition profiles, recording, guided trial, analysis and figure tools, 52 tests |
| [web](web) | Dashboard (React/TypeScript): live camera with boxes, ESP32 vs laptop results, radar view, condition picker, illustrative 3D scene |
| [docs](docs) | Results, validation evidence per component, hardware notes, setup |
| [benchmarks](benchmarks) | Trial analyses and pipeline measurements (raw recordings with camera images are not committed) |

## Models (both pre-trained, not trained by us)

| Where | Model | Size | Output | Runs with |
|---|---|---|---|---|
| ESP32-S3 | TensorFlow Lite Micro `person_detect` (MobileNet-style, int8, 96×96 grayscale) | 300 KB | person score per frame | TFLite Micro + ESP-NN (C++), 58 ms |
| Laptop | YOLOX-Nano (COCO, person class) | 3.7 MB | boxes and count | ONNX Runtime (Python), ~19 ms |

Fusion is a rule-based weighted index (not a learned model); weights are provisional or literature priors and uncalibrated. The IR sensor is not working, so temperature values are synthetic, clearly labelled, and have zero weight in every result.

## Run it

1. **Firmware:** copy [wifi_secrets.example.h](firmware/ares_node/wifi_secrets.example.h) to `wifi_secrets.h`, set the 2.4 GHz hotspot, then compile/upload with the board settings in [docs/hardware/board-config.md](docs/hardware/board-config.md) (needs the `ESP_TF` 2.1.1 Arduino library; [CLI setup](docs/setup/arduino-cli.md)). The WROOM-1U needs its external antenna.
2. **Backend and dashboard:** follow [ground_station/README.md](ground_station/README.md) (Python venv, `npm ci && npm run build` in `web/`, then `start-backend.cmd`) and open http://127.0.0.1:8000.
3. **Trial and results:** `python -m ares.trial`, `python -m ares.analyse_trial`, `python -m ares.figures` (commands in the ground-station README).

Status, phases and open items: [ACTION_PLAN.md](ACTION_PLAN.md). Background and decision history: [TEAM_HANDOFF.md](TEAM_HANDOFF.md), [PLAN.md](PLAN.md), [IMPLEMENTATION_PLAN.md](IMPLEMENTATION_PLAN.md).

**Limitations:** pilot data only; the radar never reported an empty scene at factory sensitivity; energy figures are datasheet estimates; disaster profiles were exercised in a lab, not real disasters; the 3D view is illustrative, not a measured position. The [circuit image](docs/hardware/wiring-2026-10-31.png) is historical (includes excluded LoRa/radar wiring).

## Historical simulation material

The existing `app.py`, `files/`, `output_figures/` and `ARES_Firmware/` material is retained as prior work. The simulation description below uses earlier component assumptions and synthetic results; it does not establish the current hardware's detection accuracy or deployment performance. Its old Streamlit viewer is not the planned React interface.

---

# Design of a Rapidly Deployable All-Terrain Communication and Human-Presence Detection System for Disaster Response
## Simulation & Testing Suite

**NMIT | Dept. of EEE | Guide: Ms. Smitha B**
**Authors:**
- ROHIT SONI - 1NT23EE044
- ROUNAK VYAS - 1NT23EE045
- SAMARTH G - 1NT23EE046
- JAYATEERTH P. - 1NT23EE022

---

## Overview

Since the physical prototype is in Phase-1 (proof-of-concept), this simulation suite
mathematically models all subsystems using real engineering formulas, producing plots
that directly back each test case in the project report.

---

## File Structure

```
project/
├── simulation.py             ← Main simulation (run this)
├── math_and_logic.md         ← All formulas, derivations, parameter justifications
├── implementation_notes.md   ← How to connect to real hardware in Phase-2
├── README.md                 ← This file
└── output_figures/
    ├── TC1_communication_link.png
    ├── TC2A_thermal_sensor.png
    ├── TC2B_acoustic_sensor.png
    ├── TC2C_rf_sensor.png
    ├── TC3_alert_fusion.png
    ├── Latency_pipeline.png
    └── Limitations_analysis.png
```

---

## Quick Start

```bash
# Install dependencies (one-time)
pip install numpy matplotlib scipy

# Run all simulations
python simulation.py
```

Output figures are saved to `./output_figures/`.

---

## What Each Simulation Does

### TC1 — Communication Link (FR1)
Models the LoRa radio link between the aerial node and ground station.
- **Plot 1:** Received signal power (dBm) vs horizontal distance at 4 altitudes.
  Shows where link is maintained and where it drops below the sensitivity floor.
- **Plot 2:** Link margin heatmap over altitude × distance space.
  Green = healthy link; red contour = link boundary.

### TC2-A — Thermal Sensor (FR2)
Models the MLX90640 IR sensor detecting human body heat.
- Inverse-square law propagation of 100W human heat emission.
- Detection using the 3σ rule over ambient IR background.
- **Plot 1:** Signal vs background with threshold line.
- **Plot 2:** SNR vs distance showing detection zone.

### TC2-B — Acoustic Sensor (FR2)
Models MEMS microphone detecting human voice in outdoor noise.
- SPL formula with geometric spreading.
- Background noise floor + required SNR margin.
- **Plot 1:** SPL vs distance with noise floor.
- **Plot 2:** SNR margin and detection zone.

### TC2-C — RF Signal Sensor (FR2)
Models Wi-Fi RSSI-based device scanning (detecting survivor's mobile phone).
- Log-distance path loss for open air vs disaster rubble environments.
- Sigmoid detection probability model.
- **Plot 1:** RSSI vs distance in two environments.
- **Plot 2:** Detection probability vs distance.

### TC3 — Alert Fusion & Logic (FR3)
Simulates 60 seconds of multi-sensor operation with a "person present" window.
- Weighted majority voting fusion (Thermal 40%, Acoustic 30%, RF 30%).
- Four alert levels: None / LOW / MEDIUM / HIGH.
- **Plot 1:** Per-second sensor flags.
- **Plot 2:** Fusion confidence score timeline.
- **Plot 3:** Alert level bar chart.
- **Plot 4:** Confusion matrix — Precision and Recall computed.

### Latency Pipeline
End-to-end delay from sensor trigger to ground station alert.
- Breaks down all 5 pipeline stages.
- Shows total latency vs LoRa Spreading Factor.
- All SF values (SF7–SF12) remain below the 500ms life-critical threshold.

### Limitations Analysis
Three engineering tradeoff analyses:
1. **Battery life** — tethered balloon vs drone platform.
2. **Detection accuracy** — degradation under environmental noise.
3. **Communication range** — terrain obstruction, mitigated by altitude.

---

## Dependencies

| Package    | Version  | Purpose                        |
|------------|----------|--------------------------------|
| numpy      | ≥ 1.21   | Numerical computation          |
| matplotlib | ≥ 3.5    | All plotting and visualisation |
| scipy      | ≥ 1.7    | (Available for Phase-2 extensions) |

---

## Notes for Phase-2

In Phase-2, replace the simulated data arrays with live sensor readings:
- `T_flag` ← MLX90640 frame data via I2C
- `A_flag` ← MEMS microphone via ADC/PDM on ESP32-S3
- `RF_flag` ← Wi-Fi scan RSSI via `esp_wifi_sta_get_ap_info()`
- LoRa transmission ← SX1276 via SPI

See `implementation_notes.md` for hardware-to-code mapping.
