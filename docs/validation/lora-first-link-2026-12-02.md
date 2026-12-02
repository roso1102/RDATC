# First LoRa link C6 → Pi — 2 December 2026 (MEASURED, bench)

Plan step 9.2. Sensor hub firmware `ares-hub-0.2` (node 1) on the ESP32-C6; receiver `deploy/lora_rx.py` (service `ares-lora`) on the Pi.

## Settings
866.0 MHz, SF7, 125 kHz, CR 4/5, preamble 8, explicit header, CRC on, sync word 0x1424, 38-byte message v1, one message per second, C6 transmit power +10 dBm (bench). Both modules Indiesemic ISC-SX1262-B with their antennas; no TCXO needed.

## Results
| Measure | Value |
|---|---|
| Time on air per message (C6, TxDone) | 82–83 ms (about 8% duty at 1 message/s) |
| Sent by the C6 in 60 s | 60 |
| Received and decoded by the Pi | **58 (96.7%)** |
| Corrupted over the air (radio CRC error, rejected) | 2 |
| Mean RSSI / SNR at the Pi | −44.8 dBm / 11.4 dB (60 packets) |

Decoded content matched the C6's own log: radar state MOVING_AND_STILL with distances 0.4–0.9 m, mic about −30 to −40 dBFS, GPS no fix (indoors). The backend used the LoRa radar report as radar evidence in fusion (`radar_source: LORA`).

## Limits
- Bench distance (same desk, under 2 m, no wall); one 60 s run. Not a range result.
- The 2 CRC errors happened at strong signal, so they are not a range effect; cause not investigated yet. Watch in the longer runs (step 9.4).
- The TXEN wire on the C6 is now verified (every send returned TxDone). TXEN on the Pi is unused (receive-only).

## About 5 m (C6 on a power bank, placed by the operator; wall in between not recorded)
| Measure | Value |
|---|---|
| Sent by the C6 in 60 s | 60 |
| Received and decoded by the Pi | **57 (95.0%)** |
| Corrupted over the air (radio CRC error, rejected) | 3 |
| Mean RSSI (weakest) / mean SNR | −78.4 dBm (−99.0) / 10.2 dB (60 packets) |

At both distances every message reached the Pi's radio; all losses were CRC errors, and they occurred
at SNRs (about 8 dB) that LoRa SF7 normally decodes cleanly. So the ~3–5% loss is not a range effect.
Candidates to check in step 9.4: the SX1262 "TX clamp" setting for antenna mismatch (datasheet erratum,
register 0x08D8), noise picked up by the Pi-side module from the Pi itself (move the module/antenna off
the Pi with longer leads), and antenna orientation.

Also seen: after moving the C6 to the power bank it stopped sending until its RST button was pressed.

## Fixing the corrupted packets (same day)
| Change | Bench result (3 min) |
|---|---|
| Before (fw 0.2: +10 dBm via the +22 dBm PA setting) | 58/60 earlier; 2–3% CRC errors |
| fw 0.3: datasheet PA setting for +14 dBm + TX-clamp erratum (0x08D8) | 176/180 (97.8%), 4 CRC errors, all at lower SNR (8.5–9.3 dB) |
| **+ image calibration for 863–870 MHz on both radios (`CalibrateImage 0xD7 0xDB`), + boosted RX gain on the Pi** | **179/179 (100%), 0 CRC errors**, RSSI −35.3 dBm, SNR 11.5 dB |

Cause: after reset the SX1262 is image-calibrated for 902–928 MHz; Semtech's datasheet requires
`CalibrateImage` for the band in use. Without it, reception quality at 866 MHz was degraded and a few
packets failed their CRC. A noise survey (`deploy/lora_noise_survey.py`) found no outside interference on
866.0 MHz (only our own C6's 83 ms bursts). It reads a flat −73 dBm on 865.4/865.7/866.3/866.6/866.9 MHz,
which is a measurement artefact of the survey, not real noise (not investigated further).
Still to do: repeat the 5 m test with fw 0.3.
