# ARES — Restart Plan (v2)

Created: 2 December 2026. Updated 2 December 2026 with the final component set (S3 + C6 + LoRa + GPS; no IR, no CSI).
Replaces the 31 October plan (moved to `docs/archive/PLAN-2026-10-31.md`).
`ACTION_PLAN.md`, `IMPLEMENTATION_PLAN.md` and `TEAM_HANDOFF.md` describe the old laptop demo and are kept for reference only.

**ARES: Aerial Reconnaissance Emergency Support System.** Low-cost sensing to detect people in a disaster area, with a ground station that fuses the evidence and shows it to an operator.

---

## 1. Constraints and decisions

- **No new purchases.** We work with the hardware in section 2.
- **Two boards on the node:** ESP32-S3 = vision (camera), ESP32-C6 = sensor hub (radar, mic, GPS, device detection).
- **Camera frames go over Wi-Fi** (assumed always available). **Everything else goes over LoRa.**
- **LoRa only on 865–867 MHz** (India); our modules are the 868 band.
- **Removed:** IR (MLX90614) and Wi-Fi CSI through-wall sensing.
- **Raspberry Pi 4 is the ground station.** The laptop is the development machine and fallback ground station (same code).
- **Research first.** The study protocol is written and frozen before data collection.
- **Restart = new research design, reuse code where it fits.**
- **No fixed deadline.** Work is ordered by phase gates; a conference is chosen once results exist.

## 2. Hardware

| Part | Role | Status |
|---|---|---|
| ESP32-S3-WROOM-1U (**vision node**) | OV7670 camera, on-device person model (TFLite Micro), frames over Wi-Fi | Works; camera D2/D4 wiring to check |
| OV7670 camera | 320×240 frames | Images corrupted on 31 Oct (D2/D4 stuck low) |
| ESP32-C6 (**sensor hub**) | Reads radar, mic, GPS; scans for nearby devices; sends everything over LoRa | New firmware needed |
| LD2410C 24 GHz radar | Presence, moving/still distance and energy, per-gate energies; UART to the C6 | Worked over Bluetooth to the laptop; moving to UART |
| INMP441 MEMS microphone | Voices, calls for help, knocking; I2S to the C6 | Not wired yet |
| NEO-6M GPS (GY-NEO6MV2-style) | Node position and UTC time; UART to the C6 | Not wired yet |
| 2× Indiesemic ISC-SX1262-B (868 band) | #1 on the C6 sends, #2 on the Pi receives | SMD-16 modules; need breakout/soldering |
| Raspberry Pi 4, 8 GB | Ground station: backend, detection, fusion, recording, dashboard | Running: service `ares`, dashboard at `http://pi.local:8000` |
| Phone hotspot (main, 2.4 GHz) | Main Wi-Fi network for the Pi, S3 and laptop; a second phone hotspot is the Pi's fallback | Saved on the Pi and in the S3 firmware settings |

Pin tables and the connection diagram: [docs/hardware/wiring-v2.md](docs/hardware/wiring-v2.md).

## 3. System design and data flow

```
 FIELD NODE                                          RASPBERRY PI 4 (one backend program)
┌───────────────────────┐                           ┌───────────────────────────────────────────┐
│ ESP32-S3  (vision)    │  Wi-Fi (hotspot)          │ ① Camera worker: fetch frame, stamp Pi    │
│  camera → JPEG        │ ───────────────────────► │    time, YOLOX person detection           │
│  + on-device score    │  ~30 KB/frame             │                                           │
└───────────────────────┘                           │ ② LoRa worker (SX1262 #2 on SPI): receive,│
┌───────────────────────┐                           │    check, stamp Pi time, decode           │
│ ESP32-C6  (sensors)   │  LoRa 865–867 MHz         │                                           │
│  radar (UART)         │ ───────────────────────► │ ③ Latest-state store (newest + its age)   │
│  mic   (I2S)          │  ~40 B, 1/s + on events   │ ④ Fusion every 0.5 s → decision           │
│  GPS   (UART)         │                           │ ⑤ Dashboard   ⑥ Recorder (both streams)   │
│  BLE + Wi-Fi probes   │                           └───────────────────────────────────────────┘
│  → SX1262 #1 sends    │                                  │ Wi-Fi → laptop/phone browser
└───────────────────────┘
```

### LoRa message (C6 → Pi), v1 draft
Sent once per second, plus immediately when something changes (person-like radar target appears, knock/voice heard, new device seen). About 40 bytes, ~80 ms on air at SF7 (under 10% airtime).

| Field | Content |
|---|---|
| Header | Node ID, message number, message version |
| Time | GPS UTC time (or "no fix") |
| Position | Latitude, longitude, fix quality |
| Radar | Target state, moving/still distance, moving/still energy |
| Mic | Loudness, voice flag, knock flag |
| Devices | Distinct devices nearby, "new device" flag, device types (phone / watch / Find My beacon), strongest signal |
| Health | Battery/voltage, error flags |

The exact byte layout is fixed in step 9.3 as one shared definition used by the C6 firmware and the Pi decoder.

### Time and freshness
- **One clock:** every frame and LoRa message is stamped with its arrival time on the Pi.
- Each LoRa message carries a **message number** (detects losses) and **GPS send time** (measures LoRa delay). Indoors without a fix, message number + Pi time are enough.
- **Freshness limits:** camera ~1.5 s, LoRa ~2.5 s. A stale source is dropped from fusion, never read as "nobody here".

### When a link fails
| Situation | Pi behaviour |
|---|---|
| Wi-Fi or camera drops | Fusion continues on LoRa sensors; decision marked "partial coverage" |
| One LoRa packet lost | Next arrives ~1 s later; gap logged from message numbers |
| LoRa link down | Camera-only decision, "partial coverage" |
| Both down | "Insufficient evidence", never "no person" |

## 4. Detection modes

The operator selects the mode in the dashboard. Each recording stores the mode.

| Mode | Setup | Detector |
|---|---|---|
| **Front** | Camera at laptop-screen height, facing the person | Current YOLOX-Nano (COCO, front/side views) |
| **Top** | Demo: the person bows their head toward the camera. Test data: also the camera on a shelf/door frame ~2 m up, pointing down | YOLOX-Nano fine-tuned on our own head-down / overhead frames |

Mic and device detection do not depend on the view. The radar does depend on how it is mounted: overhead, its range gates mean distance from the ceiling, so its hit/false-alarm rates are kept per **mount** (front rig vs overhead), recorded separately from the view mode. The head-bowed demo (front rig) and the 2 m overhead test are different mounts.

**How the mode changes the camera score:** camera evidence must hold for 2 of the last 3 frames in both modes. In Top, until the top-view measurement (step 6.3), the camera is positive-only: a detection counts, a miss is "no information". After that, per-mode calibration (step 4.2).

**Experiment (one camera, no purchase):** "before" = front-trained detectors (YOLOX on the Pi, TFLite Micro on the S3) on top-view frames; "after" = YOLOX fine-tuned on top-view frames, tested on people it was not trained on.

## 5. What each sensor can and cannot do

| Sensor | Good at | Blind to | Through a wall |
|---|---|---|---|
| Camera | Shape, count, rough position, posture | Dark, smoke, blocked view | No |
| Radar | Movement; a still person's small motion (weak); distance | Telling people from fans/curtains; direction | Partly (drywall, wood, doors); not concrete |
| Microphone | People who make sound (calls, knocks) | Silent people | Yes |
| Device detection (BLE + Wi-Fi probes) | Phones, watches, earbuds nearby; iPhones and Pixel 8+ keep sending Find My Bluetooth beacons for hours after power-off (forum/press tests: ~24 h iPhone, ~13 h Pixel; not official) | People without devices; devices left alone; random addresses make counting unreliable; idle phones probe rarely; 2.4 GHz only | Yes |
| GPS | Node position (~2.5 m outdoors) and UTC time | Indoors (usually no fix); it locates the node, not the person | — |

**Not possible with our hardware (checked):** catching cellular signals (ESP32 is 2.4 GHz Wi-Fi/Bluetooth only), and catching a phone "distress signal" (phones do not broadcast one; satellite SOS goes up to satellites on L-band and is user/crash-triggered).

**Positive-only sensors.** The mic and device detection only give evidence *for* a person. Silence or no device means "no information", never "nobody here".

## 6. Methodology

**Design Science Research Methodology (DSRM, Peffers et al. 2007):** identify the problem → define objectives (measurable requirements) → design and build → demonstrate → evaluate → communicate (paper).

**Rules:**
- **Frozen study protocol** before any data collection: research questions, hypotheses, metrics, splits, analysis plan.
- **Phase gates:** a phase starts only when the previous one passes its check.
- **Requirement → test:** every requirement has a test that proves it.
- Lab conditions are always called **proxies** (a sheet is not smoke; cardboard is not rubble).
- Report only measured numbers; keep MEASURED and ESTIMATED values apart.

## 7. Research questions and hypotheses (draft)

**Primary task:** is at least one person in the marked zone during this 1-second window? Counting and position are secondary.

| RQ | Question | Hypothesis |
|---|---|---|
| RQ1 | How well does each sensor detect a person under each test condition? | H1: camera leads in clear light; radar and mic keep recall when vision is blocked |
| RQ2 | Does a detector trained on front views fail on top views, and does fine-tuning on our own top-view frames fix it? | H2: large drop before, clear recovery after |
| RQ3 | Through a wall, which sensors still work? | H3: radar (partly), mic and device detection respond; camera does not |
| RQ4 | Does fusion with per-condition weights derived from data beat the best single sensor and one global weight set? | H4: higher recall at the same false-alert rate; the wrong profile costs recall |
| RQ5 | Does treating mic and device detection as positive-only reduce missed silent, still people? | H5: fewer misses with no extra false alerts |
| RQ6 | Dual-link reporting: how reliable and fast is LoRa for the non-image evidence compared with Wi-Fi? | Measured delivery rate, delay, airtime and range |
| RQ7 (optional) | On-device (S3) vs Pi detection: latency and bandwidth | Measured trade-off |

## 8. Sensor weights (fusion v2)

Weights come from **our own test results per condition**, not hand-picked numbers.

For sensor *i* in condition *c*, from labelled 1-second windows (Laplace-smoothed):
- TPR = (TP+1)/(P+2), FPR = (FP+1)/(N+2)
- Radar says present: LLR = ln(TPR/FPR); radar says absent: LLR = ln((1−TPR)/(1−FPR))
- Camera score: calibrate per condition (Platt scaling), then LLR = logit p − logit(base rate)
- Mic and device detection: positive LLR when they fire, **0 when silent/none**; the boost fades over ~30–60 s
- Combine: logit P(present) = logit(prior) + Σ LLR of available sensors. A missing or stale sensor adds 0.

**Baselines:** each sensor alone; equal weights; one global weight set; per-condition weights; per-condition logistic regression; mic/devices allowed to vote "absent" (tests H5).
**Wrong-profile matrix:** apply each profile's weights to every condition's test data.

## 9. Test sessions and events

### Terms
| Term | Meaning |
|---|---|
| Session | One continuous recording (~12 min), fixed setup: one condition, one site, one participant, one mode |
| Segment | A scripted stretch, e.g. "lying still at spot C, 90 s" |
| Event | A ground-truth moment with timestamp: enter, exit, lie down, call out, knock, phone placed |
| Window | The 1-second unit metrics are computed on |

### Conditions (lab proxies)
| Code | Condition | How |
|---|---|---|
| C0 | Clear | Normal room light |
| C1 | Low light | Lights off |
| C2 | Obscured view ("smoke") | Frosted/translucent sheet over the camera only |
| C3 | Occluded person ("rubble") | Under a table, or behind cardboard/blanket |
| C4 | Through a wall | Sensors on the other side of a partition (record its material) |
| C5 | Background noise | 60–70 dB noise from a speaker |
| C6 | Decoys only, no person | Fan running, curtain moving, phone left alone, speaker playing a voice |

**Other factors:** activity (empty, walking, standing still, sitting, lying still, lying with small movements, calling "help", knocking 3×3); device carried or not; floor spots A–E (centre, 1 m, 2 m, edge); 0, 1 or 2 people; mode Front or Top.

### Session script (~12 min, read aloud by `ares.trial`)
| Time | Segment |
|---|---|
| 0:00 | Sync clap with phone flash (camera, mic and radar all see it) |
| 0:10–1:30 | Empty room baseline |
| 1:30 | Participant enters, walks a set loop |
| 2:30 | Stands still at A, 60 s |
| 3:30 | Sits at B, 60 s |
| 4:30 | Lies still at C, 90 s (silent, phone in pocket) |
| 6:00 | Operator calls out, then 20 s silence (call-out-and-listen) |
| 6:20 | Participant calls "help" ×3, then knocks 3×3 |
| 7:00 | Lies with small hand movements, 60 s |
| 8:00 | Leaves phone at D and exits |
| 8:10–9:40 | Empty with only the phone (device decoy) |
| 9:40 | Speaker plays a voice, nobody present (mic decoy) |
| 10:20–12:00 | Empty room, final baseline |

Top-mode camera sessions add: head bowed toward the camera 60 s; head up 60 s; repeat at two distances.

### Device-detection tests
Phone states, each ~2 min near the node and at 2–3 distances: screen on; idle/screen off; Wi-Fi off; airplane mode; **powered off** (iPhone, Pixel 8+ if available); smartwatch alone; earbuds alone. Record which phone models were used.

### LoRa link tests
- Delivery rate and delay (GPS send time vs Pi arrival) at fixed distances indoors and outdoors, line of sight and through walls.
- Event-triggered vs once-per-second: delay from event to Pi, airtime used.
- Spreading factor SF7 vs higher SF: range vs delay.

### GPS tests
Fix time and position spread outdoors (10 min static). Indoors: record that there is no fix and use a manually entered position.

### Session rules
- **Team phones in airplane mode with Bluetooth off, or in a metal tin away from the rig.** Their random addresses cannot be allow-listed.
- The hotspot phone is fixed and filtered by its hotspot address; it is never the device decoy.
- Write down node, phone and antenna positions in every session.

### Ground truth
1. Planned script times, plus the operator presses a key at each actual event.
2. A separate phone video from the side as independent reference.
3. Two people label each session; report their agreement.

### Amount of data
- 6–8 participants (different heights, clothing, hair).
- ~42 sessions (7 conditions × 6 participants), about 8.5 hours.
- Target: 30+ present events and 30+ empty segments per condition.
- Top-view camera set: 300–500 labelled frames for training, from people not in the test set.

### Splits and metrics
- Training/validation: 4–6 participants, leave-one-participant-out.
- **Final test: 2 participants recorded last, used once.**
- Never split by random frame.
- Metrics: event recall and precision; false alerts per empty hour; detection delay; recall for "lying still and silent" separately; calibration (Brier); Wilson or bootstrap-by-participant confidence intervals. LoRa: delivery rate, delay, airtime.

### Privacy
Device addresses are personal data (India DPDP Act 2023). They are hashed **on the C6** with a new salt each session and never stored raw. Raw audio is kept only for labelling. All participants sign a consent form; check whether the college needs ethics approval.

## 10. Frame rate (S3 → Pi over Wi-Fi)

Today: 1.2 fps (measured). Cause: the backend fetches a frame, then sleeps 0.5 s.

| Step | Change | Expected | Effort |
|---|---|---|---|
| 1 | `ARES_CAMERA_INTERVAL=0.01`; recorder does not block the next fetch | ~3.5 fps | Minutes |
| 2 | Firmware `WiFi.setSleep(false)` | Smoother latency | 1 line |
| 3 | On-device model on its own core, off the frame path (saves 82 ms/frame) | ~4.5–5 fps | ~40 lines |
| 4 | MJPEG `/stream` with one long-lived connection | ~6–8 fps | ~100 lines |
| 5 | Faster JPEG encoder (`esp_new_jpeg`); XCLK 8 → 16–20 MHz after the wiring fix | ~10–15 fps | Moderate |

Pi 4 detection measured at ~7 fps (135 ms median, step 2.6), so the detector keeps up with up to ~7 camera frames per second. All values above step 1 are estimates.

## 11. Team roles

| Role | Owns |
|---|---|
| Research methodologist | Protocol, splits, sample size, statistics |
| Search-and-rescue advisor | Realistic scenarios (still/silent victims, call-out-and-listen) |
| Sensor-fusion researcher | LLR weights, positive-only handling, baselines |
| Edge AI engineer | Detectors, fine-tuning, on-device vs Pi |
| Embedded firmware engineer | S3 and C6 firmware, wiring, pins |
| RF / LoRa link owner | SX1262 wiring at both ends, message format, link tests |
| Python/backend engineer | Pi service, LoRa worker, recorder, time handling, tests |
| Hardware/mechanical | Rig, mounts, floor grid, through-wall setup, antennas |
| Ethics/privacy | Consent, hashed device addresses, audio retention, college approval |

Names to be filled in by the team.

## 12. Code: keep, change, drop

**Keep:** FastAPI backend skeleton; camera worker; recorder; YOLOX detector; React dashboard and 3D scene; radar report parser (`radar_protocol.py`, same frames over UART); guided-trial, analysis and figure tools; S3 firmware.
**Change:** radar Bluetooth worker becomes a fallback (radar data now arrives over LoRa); fusion becomes v2.
**Add:** C6 firmware (`firmware/ares_sensor_hub/`); shared LoRa message definition; Pi LoRa worker and decoder; dashboard tiles for mic, GPS map, devices and link health; Front/Top mode; `pi4` detector profile.
**Drop:** synthetic IR (simulator, API, dashboard, fusion input); CSI; hand-picked literature weights as the method (kept only as a baseline).

## 13. Open decisions

1. Are the two ISC-SX1262-B modules on breakout boards (or the EVK), or bare? Bare modules must be soldered first.
2. Confirm the C6 board is an ESP32-C6-DevKitC-1 (check when plugged in).
3. A room with a partition wall or door for C4?
4. How many participants (6–8 ideal)? Does the college need ethics approval?
5. Owner names for each role.

---

# Action plan

Each step has a pass check. Do not start a phase until the previous phase's checks pass (except where marked "parallel").

## 0. Reset
- [x] 0.1 Archive the old plan (`docs/archive/PLAN-2026-10-31.md`) and write this plan.
- [x] 0.2 Put the project under git and commit the current state as `v0-laptop-demo`. **Pass:** `git log` shows the baseline commit; secrets (`wifi_secrets.h`) are ignored.
- [ ] 0.3 Answer the open decisions in section 13.
- [ ] 0.4 Assign owners to the roles in section 11.

## 1. Camera hardware (S3)
- [x] 1.1 Disconnect the MLX90614 and any old LoRa/radar wires from the S3. Fix the D2/D4 camera wiring. **Pass:** colour-bar test (`/colorbar?on=1`) shows clean bars; a normal scene looks right. (2 Dec 2026: OV7670 ID 0x76/0x73, D0–D7 all toggling, clean 8-bar frame `docs/validation/colorbar-2026-12-02.jpg`. Real scene has a strong blue/purple cast: colour balance to tune later.)
- [x] 1.2 Put the hotspot name/password in `wifi_secrets.h` and reflash the S3. **Pass:** the S3 joins the main hotspot. (RSSI −28 to −34 dBm, channel 1.)
- [x] 1.3 **Pass:** the Pi fetches `/capture` and `/health` from the S3. (3 frames ~23 KB in 0.20–0.22 s; `ares.local` resolves on the Pi; backend camera READY, detector READY.)

## 2. Pi ground station (parallel with 1)
- [x] 2.1 Install Python 3.12 with `uv`; copy `ground_station/`; install requirements.
- [x] 2.2 **Pass:** all backend tests pass on the Pi. (52 passed, 2 Dec 2026)
- [x] 2.3 Boot service `ares` (`ground_station/deploy/ares.service`); backend listens on `0.0.0.0:8000`; settings in `~/ares/ares.env`.
- [x] 2.4 Build the dashboard on the laptop and copy it to the Pi. **Pass:** `http://pi.local:8000` opens from the laptop.
- [ ] 2.5 (Optional fallback) Radar over Bluetooth to the Pi. **Pass:** reports stream at ~9.5 Hz.
- [x] 2.6 Add a `pi4` detector profile; measure real Pi 4 detection time. **Pass:** median/p95 recorded as MEASURED. (135 ms median / 234 ms p95 inference, ~7 fps; `docs/validation/pi4-detector-2026-12-02.md`. Live backend uses `ARES_DETECTOR_PROFILE=pi4`.)
- [x] 2.7 (Reboot test passed 2 Dec 2026, back in ~25 s.) **Pass:** after power-cycling the Pi with no screen, the dashboard comes back by itself.
- [x] 2.8 Enable SPI on the Pi. **Pass:** `/dev/spidev0.0` exists after reboot. (Already enabled, checked 2 Dec 2026.)

## 3. Frame rate and cleanup
- [x] 3.1 Camera interval 0.01 s; recorder does not block fetching. **Pass:** ≥3 fps measured with `ares.measure`. (3.74 fps, up from 1.25; `docs/validation/phase-a-2026-12-02.md`. Recorder still awaited per frame; not needed to pass.)
- [x] 3.2 S3 firmware: `WiFi.setSleep(false)`. (ares-node-0.5, with JPEG quality 80 → 60.)
- [x] 3.3 S3 firmware: on-device model on its own core, score tagged with its frame number. **Pass:** ≥4.5 fps measured. (ares-node-0.6: model task on core 1, web server on core 0, 3 frame buffers; score carries `X-Ares-Person-Age-Ms` (~87 ms), recorded as `frame_age_ms`. Measured 4.42 fps, fetch 174 ms median: just under the 4.5 target; the Pi detector now covers 89% of frames, so it is the next limit.)
- [x] 3.4 Remove IR from backend, dashboard, fusion and tests. **Pass:** tests pass; no IR in the UI. (2 Dec 2026: simulator, `/api/config/ir`, IR weights and Thermal tile removed; profiles keep the camera/radar shares of the priors; global mode now LIVE / NO_LIVE_SOURCES; 52 tests pass on laptop and Pi.)
- [x] 3.5 Camera image tuning: write the Linux `ov7670.c` gamma/AEC/AWB registers after init (gain cap 8x). **Pass:** read-back matches; blue cast gone in a before/after frame. (Done 2 Dec 2026.)
- [ ] 3.6 Optional: check focus and IR leak (TV-remote test); try XCLK 10–12 MHz (8 MHz is below the OV7670's stated input range) with the colour-bar test.

## 4. Front / Top detection modes
- [x] 4.1 Mode switch in backend and dashboard; mode stored in every recording. (`POST /api/config/view_mode`, dashboard Front/Top toggle, `view_mode_applied` event, `view_mode` in fusion records; camera evidence needs 2 of 3 frames.)
- [x] 4.3a Top-view motion cue (frame difference, positive-only, evidence 0.5) and per-mode YOLOX score floors (front 0.35, top 0.20), all PROVISIONAL. `ares.trial --view-mode` with a Top-view script. (2 Dec 2026.)
- [ ] 4.3b Run the view-mode trials in `docs/protocol-view-mode-trials.md` (3 people × Front and Top, ~1 h), then set the camera's per-mode weight from the measured rates (4.2 stage 1). This replaces fine-tuning for now; fine-tuning (steps 6–7) is future work.
- [ ] 4.2 Separate camera calibration per mode. Stage 0 (now): Top = camera positive-only. Stage 1 (after 6.3): binary LLR from measured top-view TPR/FPR. Stage 2 (after 7.2): Platt calibration per (detector, mode).
- [x] 4.4 Record the rig `mount` (front rig / overhead) separately from `view_mode` in each session; keep radar numbers per mount. (`mount` in `/api/config/view_mode`, state, fusion records and `protocol.json`; `ares.trial --mount`.)
- [ ] 4.3 Overhead rig: camera on a shelf/door frame ~2 m up, pointing down; floor spots A–E taped.

## 5. Study protocol (must finish before any data collection)
- [ ] 5.1 Write `docs/protocol.md`: RQs, hypotheses, conditions, session script, device/LoRa/GPS tests, metrics, splits, analysis plan. **Pass:** team signs off; file frozen.
- [ ] 5.2 Consent form and privacy rules (hashed device addresses with per-session salt; raw audio kept only for labelling).
- [ ] 5.3 Short literature table: each sensor type, fusion methods, acoustic search, device sensing, LoRa reporting, top-view detection.

## 6. Top-view "before" measurement
- [ ] 6.1 Record head-down (demo) and ~2 m overhead frames from 4–6 people, Front and Top modes.
- [ ] 6.2 Label frames (person / head boxes); two labellers on a sample.
- [ ] 6.3 Measure front-trained YOLOX (Pi) and TFLite Micro (S3) on top-view frames. **Pass:** "before" numbers with confidence intervals.

## 7. Top-view fine-tuning
- [ ] 7.1 Fine-tune YOLOX-Nano (Google Colab GPU) on training participants only; rotation, flip, darkening, haze augmentation; export ONNX.
- [ ] 7.2 Test on held-out participants. **Pass:** "after" numbers; runs on the Pi at a measured speed.

## 8. ESP32-C6 sensor hub (one part at a time, each tested alone)
- [x] 8.1 Plug the C6 into the laptop; identify the chip and board; Arduino build/flash of a blink + serial test. **Pass:** serial log on the laptop. (2 Dec 2026: ESP32-C6 rev 0.2; bring-up firmware `ares-hub-0.1-bringup` flashed; console on the "USB" port (COM5); LoRa message golden self-test passes on the C6.)
- [ ] 8.2 Radar over UART (256000 baud), reusing the existing report parser logic; enable engineering mode (gate energies). **Pass:** ~9.5 reports/s printed. (Wiring verified 2 Dec 2026: this unit is set to **115200 baud**, found by the firmware's speed search; 16–18 basic reports/s with target state and distances. Engineering mode not done yet.)
- [x] 8.3 Mic (I2S, 16 kHz): loudness, band energies, voice and knock flags. **Pass:** clean signal; noise floor measured; knock and "help" detected at 1 m. (2 Dec 2026, fw 0.4: background level learned (−42 dBFS quiet room); final live test at ~1 m: 3/3 knocks, "help" ×3 → voice, clap → knock, no false events in silence; one person, one room, thresholds PROVISIONAL; `docs/validation/sensor-hub-features-2026-12-02.md`.)
- [ ] 8.4 GPS (NMEA, 9600 baud): position, fix quality, UTC time. **Pass:** fix outdoors; "no fix" reported cleanly indoors. (Wiring verified 2 Dec 2026: ~9 NMEA sentences/s; no fix indoors, reported cleanly. Outdoor fix not tested yet.)
- [ ] 8.5 Device detection: BLE scan (types: phone, watch, Find My beacon) and Wi-Fi probe listening with channel hopping; addresses hashed on the C6 with a per-session salt. **Pass:** own test phone detected in screen-on and idle states. (Built 2 Dec 2026, fw 0.4: 15–23 devices seen indoors, types phone / Find My / other, hashed with a per-boot salt. Pass test with a known phone still to do.)
- [ ] 8.6 **Pass:** all four running together for 30 min without crashes or missed radar reports.

## 9. LoRa link (C6 → Pi)
- [ ] 9.1 Solder/mount both ISC-SX1262-B modules on breakouts; wire SX1262 #1 to the C6 and #2 to the Pi per `wiring-v2.md`; antennas fitted before power-on. (Pi side done 2 Dec 2026: `python3 ground_station/deploy/sx1262_check.py` on the Pi passes RESET/BUSY, SPI read/write, standby, DIO1 + RX-timeout at 866 MHz; no TCXO needed; no undervoltage. GND on header pin 9 (any GND pin works). TXEN not exercised: needs a transmission. C6 side wired and verified 2 Dec 2026 with the bring-up firmware: same four checks pass. Remaining: first transmission (step 9.2).)
- [x] 9.2 First link test: C6 sends a counter every second at 865–867 MHz, SF7; Pi receives and prints it. **Pass:** ≥95% delivered at 5 m. (2 Dec 2026, real sensor messages: bench 58/60 = 96.7%; **about 5 m 57/60 = 95.0%**, RSSI −78.4 dBm, SNR 10.2 dB; every loss was a radio CRC error, not a missed packet. Fixed the same day: missing 863–870 MHz image calibration on both radios; after the fix 179/179 (100%) at bench; `docs/validation/lora-first-link-2026-12-02.md`.)
- [x] 9.3 Message format v1: one shared definition, C6 encoder, Pi decoder, unit tests (round-trip, bad CRC, version mismatch). **Pass:** tests pass on laptop and Pi. (2 Dec 2026, done ahead of 9.1–9.2: 38 bytes with CRC-16; Python `ground_station/ares/lora_message.py`, C `firmware/ares_sensor_hub/ares_lora_msg.h`; both produce the same frozen golden bytes, the C header checked with a host g++ build; C6 calls `aresLoraGoldenOk()` at boot.)
- [ ] 9.4 Link tests (section 9): delivery rate, delay, range indoors/outdoors, through walls. **Pass:** results recorded as MEASURED.
- [ ] 9.5 Event-triggered sending (immediate message on change) plus once-per-second heartbeat. **Pass:** event-to-Pi delay measured. (Built 2 Dec 2026: radar presence change, voice or knock sends at once, ≥300 ms apart; seen working end to end. Delay not measured yet.)

## 10. Radar tuning for top view (via the C6)
- [ ] 10.1 Mount rigidly with a metal plate behind; set max gate from mount height (~4–5 at 3 m).
- [ ] 10.2 Record engineering-mode gate energies; build a per-gate empty-room baseline.
- [ ] 10.3 Test still/sitting/lying detection at spots A–E.

## 11. Integration on the Pi
- [x] 11.1 LoRa worker inside the backend (alongside the camera worker); latest-state store with ages; freshness limits. (2 Dec 2026: radio runs as its own service `ares-lora` (`deploy/lora_rx.py`, system Python, receive-only, 866.0 MHz SF7/125 kHz) and posts raw packets to the backend's localhost-only `POST /api/lora/packet`; backend decodes, counts lost/rejected, marks STALE after 2.5 s, records `lora_message`, and uses LoRa radar as radar evidence when Bluetooth radar is absent.)
- [ ] 11.2 Dashboard tiles: mic, GPS map, devices, LoRa link health (message rate, losses, delay).
- [ ] 11.3 Recorder writes camera frames and LoRa messages to one session file; sync-clap check.
- [x] 11.4 Fixture (fake) versions of the LoRa stream so analysis can be tested without hardware. (`python -m ares.lora_fixture` on the Pi, node 250, labelled "Fake test data" on the dashboard. End-to-end check on the Pi: 9 received, 2 deliberately dropped counted as lost, LoRa radar used in fusion, STALE after the sender stopped.)
- [ ] 11.5 **Pass:** 30-minute run with S3 + C6 + Pi, no data loss beyond logged LoRa gaps.

## 12. Fusion v2
- [ ] 12.1 Implement LLR fusion with positive-only mic and device detection, fading boosts. (Interim done 2 Dec 2026, `fusion-provisional-v2`: mic voice/knock adds up to +0.40 fading over 13 s (45 s until 2 Dec evening; shortened for demos), a device with a close-range signal (≥ −70 dBm) adds +0.10, both positive-only on top of the camera/radar weighted index; values provisional; per-condition boosts added the same evening (earthquake sound +0.50 / device +0.15, fire +0.25 / +0.10, flood +0.30 / +0.05, clear and low visibility +0.40 / +0.10), and a score between the thresholds now settles on the nearer side of 0.40 instead of staying "checking". Still to do: replace with measured likelihood ratios. Note: nearby team phones add +0.10, so they must be in airplane mode or away during sessions and demos.)
- [ ] 12.2 Keep the weighted-mean and literature priors as baselines.
- [ ] 12.3 **Pass:** unit tests for missing/stale sensors, positive-only behaviour, profile switch.

## 13. Pilot study
- [ ] 13.1 2 participants, short version of every condition, device and LoRa tests.
- [ ] 13.2 Fix the script, labelling and any data gaps. **Pass:** protocol v1 frozen.

## 14. Main data collection
- [ ] 14.1 ~42 sessions (7 conditions × 6 participants), Front and Top, plus device-state and LoRa tests.
- [ ] 14.2 Record the 2 final-test participants last.
- [ ] 14.3 **Pass:** all sessions labelled; labeller agreement reported.

## 15. Analysis
- [ ] 15.1 Per-sensor performance per condition; LoRa delivery and delay.
- [ ] 15.2 Derive weights on training participants; compare against all baselines; wrong-profile matrix.
- [ ] 15.3 One run on the final-test participants.

## 16. Paper and demo
- [ ] 16.1 Choose the conference based on results.
- [ ] 16.2 Write the paper (DSRM structure); figures from `ares.figures`.
- [ ] 16.3 Live demo: Front and Top modes, sensor tiles, LoRa link, fusion decision.
