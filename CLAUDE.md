# ARES — project guide for Claude

**Read [PLAN.md](PLAN.md) first.** It is the single source of truth: decisions, methodology, test design and the numbered action plan (0, 0.1, …). Work through the action plan in order and tick boxes (`- [x]`) as steps pass.
`ACTION_PLAN.md`, `IMPLEMENTATION_PLAN.md`, `TEAM_HANDOFF.md` and `docs/archive/` describe the old laptop demo. Reference only — do not follow them.

## Project in one paragraph
ARES detects people for disaster response with low-cost sensors. Two boards on the node:
- **ESP32-S3 (vision node):** OV7670 camera + on-device person model; frames go to the Pi over **Wi-Fi**.
- **ESP32-C6 (sensor hub):** LD2410C radar (UART), INMP441 mic (I2S), NEO-6M GPS (UART), BLE + Wi-Fi-probe device detection; sends compact messages to the Pi over **LoRa** (Indiesemic ISC-SX1262-B #1).
- **Raspberry Pi 4 (ground station):** ISC-SX1262-B #2 on SPI receives LoRa; FastAPI backend, YOLOX detector, fusion, recording, React dashboard.

The laptop is for development and is the fallback ground station. Two detection modes: Front and Top. Pins: [docs/hardware/wiring-v2.md](docs/hardware/wiring-v2.md).

## Hard rules
- **No new hardware purchases.** Work with what is listed in PLAN.md section 2.
- **IR (MLX90614) and Wi-Fi CSI are removed.** Do not add them back; remove remaining IR code when the plan says so (step 3.4).
- **LoRa:** never power an SX1262 without its antenna; 865–867 MHz only; modules are 3.3 V only. TXEN/RXEN must be driven by the MCU.
- **Device detection:** addresses are hashed on the C6 with a per-session salt, never stored raw. Team phones in airplane mode during sessions.
- **GPS indoors:** usually no fix; use a manually entered position and say so.
- **Report only measured numbers.** Label estimates as estimates. Never present laptop timings as Pi timings.
- **Lab conditions are proxies** (sheet ≠ smoke, cardboard ≠ rubble). Say so.
- **No data collection before the study protocol is frozen** (PLAN.md step 5.1).
- **Secrets:** never commit or print `firmware/ares_node/wifi_secrets.h`, Wi-Fi passwords or the Pi password. Phone addresses from node 2 are hashed on the device.
- Ask before pushing to GitHub. Remote copy of the old repo: `roso1102/RDATC` (cloned under `reference/RDATC`, ignored).

## Raspberry Pi
- `ssh pi@pi.local` (key login from this laptop; no password needed). IP changes; use the name.
- Pi 4 Model B, 8 GB, Raspberry Pi OS Bookworm 64-bit, Python 3.11 system.
- Network: the main phone hotspot (2.4 GHz; name in `CLAUDE.local.md`) is the main network: Pi priority 20, and the S3's `wifi_secrets.h`. a second phone hotspot stays saved on the Pi as fallback (priority 10). The laptop must be on the same network to reach the Pi; the S3 joins it for frames. ESP32s are 2.4 GHz only. The C6 does not use Wi-Fi for data (LoRa only).
- S3 camera node: `http://ares.local` (`/capture`, `/health`, `/colorbar?on=1`). Pi backend reads it via `ARES_CAMERA_URL=http://ares.local/capture` in `~/ares/ares.env`, with `ARES_DETECTOR_PROFILE=pi4` (detections labelled PI4). S3 flashes on its "USB" port (COM3); its "UART" port (COM8) cannot enter download mode.
- Hotspots: the main hotspot phone must have its AP band set to 2.4 GHz and its own Wi-Fi off, or the hotspot moves to 5 GHz and the S3 cannot join.
- LoRa receiver: SX1262 #2 on SPI0 (CE0) + GPIO 22/23/24/25/27 (verified with `python3 ~/ares/ground_station/deploy/sx1262_check.py`). Runs as service `ares-lora` (system Python, receive-only, 866.0 MHz SF7/125 kHz CR4/5, sync 0x1424) and posts packets to the backend. Fake sender for testing: `python -m ares.lora_fixture` (node 250, never real data). Stop `ares-lora` before running `sx1262_check.py`.
- Code lives in `~/ares` on the Pi (deployed from this repo, not edited there). Deploy: `git archive HEAD ground_station | ssh pi@pi.local "tar -x -C ~/ares"`.
- Backend runs as systemd service `ares` (starts on boot): `sudo systemctl restart ares`, logs `journalctl -u ares -f`. Settings (`ARES_CAMERA_URL`, `ARES_RADAR_ADDRESS`, ...) in `~/ares/ares.env`. Dashboard: http://pi.local:8000.
- Deploy dashboard: `cd web; npm run build; tar -cf - dist | ssh pi@pi.local "rm -rf ~/ares/web/dist; tar -x -C ~/ares/web && sudo systemctl restart ares"`. Run it from Git Bash, not PowerShell 5.1 (PowerShell corrupts binary pipes, and a failed tar leaves `dist` deleted). Restart the backend only after `dist` is in place, or it serves "Frontend build pending".
- C6 nearby devices (fw 0.7): counts only devices at −70 dBm or stronger, and ignores devices learned as background in the 30 s after boot, after a BOOT-button press, or after `b` on the console. Keep the scene empty (team phones away) while it learns.
- Python 3.12 venv at `~/ares/.venv`, made with `uv` (`~/.local/bin/uv`). Tests: `cd ~/ares/ground_station && ../.venv/bin/python -m pytest tests -q`.

## Repo layout
- `ground_station/` — Python backend (`ares/`), tests, YOLOX model. See `ground_station/README.md`.
- `web/` — React + Vite dashboard; build output `web/dist` is served by the backend.
- `firmware/ares_node/` — ESP32-S3 vision node firmware (camera).
- `firmware/ares_sensor_hub/` — ESP32-C6 sensor hub firmware. Build: FQBN `esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB` (BLE + Wi-Fi need the 3 MB app layout; the C6 has 8 MB flash), build path `build\sensor-hub`. Flash and read logs on the C6's "USB" port (COM5); its "UART" port is wired to UART0, which the GPS uses. Radar unit runs at 115200 baud (firmware auto-detects).
- LoRa message format v1 (38 bytes, CRC-16): Pi decoder `ground_station/ares/lora_message.py`, C6 encoder `firmware/ares_sensor_hub/ares_lora_msg.h`. Any change: bump the version and update the frozen golden bytes in `tests/test_lora_message.py` and the header together.
- Flashing tool: `esptool.exe` under `%LOCALAPPDATA%\Arduino15\packages\esp32\tools\esptool_py\5.1.0\`.
- `docs/` — hardware notes, validation records, results; `docs/archive/` old plans.
- `benchmarks/` — trial outputs; `benchmarks/sessions/` raw recordings (ignored, contain images).

## Commands (laptop, from repo root)
- Tests: `.\run-tests.cmd`
- Backend: `.\start-backend.cmd` → http://127.0.0.1:8000
- Dashboard build: `cd web; npm ci; npm run build`

## Git
- Branch `main`. Baseline tag `v0-laptop-demo` = state before the restart.
- Commit after each completed action-plan step, with the step number in the message.
