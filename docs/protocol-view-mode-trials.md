# Protocol: camera view-mode trials (v1, frozen before recording)

Written 2 December 2026. Part of PLAN.md step 5.1, covering only the Front/Top camera trials.
**Frozen:** once the first trial is recorded, nothing below changes. Any change becomes v2 and its trials are reported separately.

## Question
How reliable is the camera evidence (YOLOX on the Pi, ESP32 on-device model, top-view motion cue) in each camera view mode, measured as hit rate and false-alarm rate? These numbers set the camera's per-mode weight (PLAN step 4.2, stage 1). No model is trained.

## What we record
| | Front | Top |
|---|---|---|
| Setup | Camera at laptop-screen height, facing the zone | Camera about 2 m up pointing down **or** person bowing the head over the camera (record which in the label) |
| Script | `python -m ares.trial --base http://pi.local:8000 --view-mode front` (10 steps × 30 s) | `... --view-mode top` (8 steps × 30 s) |
| People | 3 people, one trial each | the same 3 people, one trial each |
| Label | `--label front-P1` … | `--label top-overhead-P1` (mount `overhead`, the default) or `--mount front_rig --label top-bowed-P1` |

Same room, same lighting for all trials. Write the room, light and mount in the trial label or a note. Lab proxies only: no claim about real disaster scenes.

## Ground truth
Person present / absent comes from the spoken script timing (`protocol.json`). The first seconds of each step (settle window) are excluded. Nobody labels images.

## Split (fixed now)
- **P1 and P2:** used to compute the per-mode hit and false-alarm rates.
- **P3:** recorded last, used only once to check those rates. Not looked at before the P1/P2 numbers are written down.

## How to run one trial
1. Laptop and Pi on the main phone hotspot; dashboard at `http://pi.local:8000` shows camera Ready.
2. On the laptop (it speaks the cues): `.venv\Scripts\python.exe -m ares.trial --base http://pi.local:8000 --view-mode top --label top-overhead-P1` from `ground_station\`.
3. The recording is saved on the Pi; the script's folder is saved on the laptop under `benchmarks\trials\`. Copy it to the Pi: `scp -r ..\benchmarks\trials\<folder> pi@pi.local:ares/benchmarks/trials/`.
4. Analyse on the Pi: `ssh pi@pi.local "cd ~/ares/ground_station && ../.venv/bin/python -m ares.analyse_trial ../benchmarks/trials/<folder>"`.

## What we compute (per mode, from `python -m ares.analyse_trial <trial folder>` on the Pi)
- Hit rate (recall) and false-alarm rate for: YOLOX at the live score floor, ESP32 on-device score ≥ 0.5, camera motion (Top), fused decision.
- Wilson 95% intervals; the number of frames and people next to every rate.
- Camera weight per mode = log-likelihood ratio from those rates (PLAN section 8), labelled "measured on 2 people, lab proxy".

## Fixed settings during all trials
Firmware ares-node-0.6; Pi backend with detector profile `pi4`; score floors front 0.35 / top 0.20; motion cue on in Top only; condition profile `clear`. Do not change them between trials.

## Privacy
Recordings contain people's images. They stay on the Pi and the project laptop, are not uploaded, and are deleted on request. Each person signs the consent note below before recording.

---

## Consent note (one per person)

> I agree to be recorded by the ARES test camera, radar and microphone for a student research project on detecting people for disaster response. I understand that:
> - the recordings stay on project computers, are not shared publicly, and only anonymous numbers (rates, timings) are published;
> - I can stop at any time and ask for my recordings to be deleted.
>
> Name: ____________________  Signature: ____________________  Date: __________
