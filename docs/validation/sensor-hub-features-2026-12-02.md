# Sensor hub features (ESP32-C6, firmware ares-hub-0.4) — 2 December 2026

Plan steps 8.3, 8.5, 9.5. All values below were seen at the Pi (through the LoRa link), not only on the C6.

## Microphone: voice and knock (PROVISIONAL detector)
Frames of 16 ms at 16 kHz. Background level learned continuously (quiet room: about −42 dBFS).
- **Knock:** frame ≥ 18 dB above background, ≥ 12 dB jump from the previous frame, then falls ≥ 15 dB below its own peak within 10 frames (~160 ms).
- **Voice:** speech-band (300–3000 Hz) energy ≥ 10 dB above its background in ≥ 10 of the last 25 frames (~160 of 400 ms), not within 500 ms of a knock or during a pending knock.
- Any voice or knock sends a LoRa message at once (event flag), no closer than 300 ms to the previous one.

Live test, one person about 1 m from the mic, quiet room, 45 s per round (silence, 3 knocks, "help" ×3, 1 clap):

| Round | Knock ×3 | "help" ×3 | Clap | False events in silence |
|---|---|---|---|---|
| 1 (onset only) | 3 knocks | detected as knocks; voice never | knocks | none |
| 2 (decay to background) | 2 knocks + 2 false voice | voice | voice | none |
| **3 (decay from own peak, final)** | **3 knocks** | **voice (8 messages)** | **knock** | **none** |

A clap counts as a knock: both are short sharp sounds made by a person. One person, one room, three rounds: thresholds stay PROVISIONAL until the pilot (step 13) measures hit and false-alarm rates with more people, distances and background noise.

## Nearby devices (BLE passive scan + Wi-Fi probe requests on channels 1/6/11)
Addresses hashed on the C6 (SHA-256 with a random salt per boot), never stored or sent raw. Counted if seen in the last 15 s above −85 dBm.
Observed indoors: 15–23 devices, types phone, Find My beacon and other, strongest about −30 dBm. Not yet checked: a known test phone in screen-on / idle / airplane / powered-off states (PLAN 8.5 pass condition). Team phones were not in airplane mode, so these counts include them.

## Event-triggered sending
Seen working: knocks and words arrived at the Pi as separate event messages 0.3–0.5 s apart. The event-to-Pi delay itself is not measured yet (needs a time reference, PLAN 9.5).

## Empty-scene check and 14-minute stability run (same evening)
**Stability run (stopped at 14.3 min, system test, not study data):** camera 4.97 fps, no gap > 3 s, no S3 restart;
Pi detector on 87.5% of frames (155 ms median); LoRa 1051/1065 delivered (98.7%), 14 CRC errors (1.3%), −35 dBm;
radar/mic/devices valid in 100% of messages; recorder complete; Pi 53 °C, no throttling.
**The C6 restarted twice by itself** (22:42:20 and 22:44:20 IST, ~11 s silent each); nobody touched it. Cause unknown:
next step is to send the reset reason in the `errors` byte and log the C6 console during a run. Camera "person"
frames in this run were the operator (at the laptop, legs, lap), so they are not false alarms.

**Empty scene, 90 s:** camera pointed down at a pile of objects, no person in frame (the frame was dark and nearly
featureless). Camera: 0 of 391 frames said "person" (highest score 0.00). Radar: presence in 100% of 90 messages
(a cable lay over the radar and the operator was in the room), so the radar cannot clear a scene on its own here.
Fused decision (Clear profile, camera 70 / radar 30): "no person" 98.1% of the time. One easy scene, so this is not
a false-alarm rate for cluttered scenes.
