# LD2410C radar: range and per-gate thresholds (3 Dec 2026)

Radar firmware V2.04.23022511, on the C6 sensor hub (fw ares-hub-0.7.1, console commands `p`, `s`, `g`, `t`).
Gate = 0.75 m. A gate reports a person only when its energy is above its threshold (lower = more sensitive).

## Problem
People were not reported beyond about 2 m. Cause: max moving gate and max still gate were 2, so the radar ignored
everything past about 2.25 m. Sensitivity was not the limit.

## Before
| | g0 | g1 | g2 | g3 | g4 | g5 | g6 | g7 | g8 |
|---|---|---|---|---|---|---|---|---|---|
| Max gates | moving 2, still 2, no-one delay 5 s | | | | | | | | |
| Moving threshold | 100 | 30 | 35 | 30 | 32 | 31 | 33 | 33 | 33 |
| Still threshold | 0 | 0 | 46 | 42 | 42 | 42 | 41 | 38 | 41 |

## Empty-room survey (max gates 8; nobody within about 6 m; 200 frames in 20 s)
| | g0 | g1 | g2 | g3 | g4 | g5 | g6 | g7 | g8 |
|---|---|---|---|---|---|---|---|---|---|
| Moving max | 22 | 16 | 9 | 7 | 11 | 12 | 11 | 12 | 11 |
| Moving mean | 13 | 9 | 5 | 5 | 5 | 6 | 4 | 5 | 5 |
| Still max | 0 | 0 | 4 | 6 | 30 | 46 | 29 | 29 | 24 |
| Still mean | 0 | 0 | 3 | 4 | 22 | 32 | 23 | 21 | 18 |

At g5 (3.75-4.5 m) the empty room's still energy (max 46) was already above the old threshold (42).

## Walk test after the change (80 s, radar distances via LoRa on the Pi, one reading per second)
One person walked from the radar to the far end of the room, stood still, then walked back. Distances are the
radar's own; no tape-measure ground truth.
- Walking away: moving target reported at 3.7, 4.4, 5.0 and 5.2 m (energy 31-46).
- Standing still at the far end: STILL at 5.3-5.7 m for 9 s (energy 82-100), never "no one".
- Farthest reading: 5.8 m. Walking back was tracked continuously down to 1.0 m.
- Presence was reported in every reading of the 80 s.

## After (rule: empty-room max + 15; still thresholds only raised, never lowered; g0 unchanged)
| | g0 | g1 | g2 | g3 | g4 | g5 | g6 | g7 | g8 |
|---|---|---|---|---|---|---|---|---|---|
| Max gates | moving 8, still 8 (about 6 m), no-one delay 5 s | | | | | | | | |
| Moving threshold | 100 | 31 | 24 | 22 | 26 | 27 | 26 | 27 | 26 |
| Still threshold | 0 | 0 | 46 | 42 | 45 | 61 | 44 | 44 | 41 |

Limits: one 20 s survey in one room; fans, curtains or people outside the survey can exceed it. A still person at
about 4 m must now exceed 61 at g5, so still detection at that distance is weaker than moving detection. Re-run the
survey (`s`) in each new room. Restore the old values with `g2,2,5` and one `t<gate>,<moving>,<still>` per gate.
