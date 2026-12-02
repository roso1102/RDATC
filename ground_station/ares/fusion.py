"""Provisional camera/radar evidence fusion on the ground station.

Rules (all provisional until Phase 5 calibration):
- Each source is first mapped to evidence in [0, 1]; raw radar energy/distance is never averaged.
  Camera: person-detection score held over 2 of the last 3 frames, 0 when the detector found nobody
  (top view: a miss is no information).
  Radar: 1 when the radar reports a target (moving or stationary), otherwise 0.
- The operator profile supplies weights. Sources without a weight are ignored.
- Positive-only boosts (mic voice/knock, nearby devices) are added on top of the weighted index. They can
  only raise it: silence or no device adds nothing, so a silent survivor is never scored lower.
- Missing or stale sources are excluded. The index is renormalised over the sources that remain,
  but coverage (the profile weight actually present) is reported, and a partial-coverage
  "no person indicated" never claims the scene is clear.
- The decision changes only after the same candidate appears on consecutive updates (persistence),
  with separate on/off thresholds (hysteresis).
The index is a weighted evidence index, not a calibrated probability.
"""

from dataclasses import dataclass

VERSION = "fusion-provisional-v2"  # v2: positive-only sound and device boosts


@dataclass(frozen=True)
class FusionConfig:
    on_threshold: float = 0.5
    off_threshold: float = 0.3
    persist_updates: int = 2
    disagreement_gap: float = 0.5

    def __post_init__(self):
        if not 0 <= self.off_threshold < self.on_threshold <= 1:
            raise ValueError("Fusion thresholds must satisfy 0 <= off < on <= 1")
        if self.persist_updates < 1:
            raise ValueError("Persistence must be at least one update")

    def to_record(self):
        return {"on_threshold": self.on_threshold, "off_threshold": self.off_threshold,
                "persist_updates": self.persist_updates, "disagreement_gap": self.disagreement_gap}


VIEW_MODE_RULES = {"front": "FRAME_2_OF_3", "top": "POSITIVE_ONLY_PROVISIONAL"}
# PROVISIONAL per-mode detector score floors, to be replaced by values from the view-mode trials.
# Top is more sensitive because a front-trained detector scores people seen from above lower.
VIEW_MODE_THRESHOLDS = {"front": 0.35, "top": 0.20}
MOTION_EVIDENCE = 0.5  # PROVISIONAL: motion alone (top view) counts as weaker evidence than a detection.


def frame_score(person_score: float, motion: bool, view_mode: str) -> float:
    """One frame's camera score: detector score above the mode's floor; in top view, motion also counts."""
    score = person_score if person_score >= VIEW_MODE_THRESHOLDS[view_mode] else 0.0
    if view_mode == "top" and motion:
        score = max(score, MOTION_EVIDENCE)
    return score


def camera_evidence(detection: dict | None, recent=(), view_mode: str = "front") -> float | None:
    """Evidence from a current detector result; None when there is no current result.

    recent: best person score of each of the latest frames, newest last (including the current one).
    A score only counts when at least 2 of the last 3 frames reach it, which stops one-frame flicker.
    In the top view a front-trained detector misses people seen from above, so a miss is "no
    information" (None), not "absent" (PROVISIONAL until the top-view measurement in PLAN step 6.3).
    """
    if not detection or detection.get("status") != "READY":
        return None
    scores = list(recent)[-3:] or [max((person["score"] for person in detection["detections"]), default=0.0)]
    evidence = sorted(scores)[-2] if len(scores) >= 2 else scores[0]
    if view_mode == "top" and evidence == 0.0:
        return None
    return evidence


# PROVISIONAL positive-only boosts (to be replaced by measured likelihood ratios, PLAN step 12).
SOUND_BOOST, SOUND_FADE_S = 0.40, 13.0   # a voice or knock, fading to zero over 13 s (was 45 s; shortened for demos)
DEVICE_BOOST, DEVICE_NEAR_DBM = 0.10, -70  # a device with a close-range signal; weak, phones can be left behind


def sound_boost(seconds_since_event: float | None, peak: float = SOUND_BOOST) -> float:
    if seconds_since_event is None or seconds_since_event < 0:
        return 0.0
    return round(peak * max(0.0, 1 - seconds_since_event / SOUND_FADE_S), 3)


def device_boost(devices: dict | None, amount: float = DEVICE_BOOST) -> float:
    if not devices or devices.get("count", 0) <= 0:
        return 0.0
    return amount if devices.get("rssi_max_dbm", -127) >= DEVICE_NEAR_DBM else 0.0


def radar_evidence(available: bool, reading: dict | None) -> float | None:
    """Evidence from a current radar report; None when radar is unavailable or the report is invalid."""
    if not available or not reading or reading.get("valid") is False:
        return None
    return 1.0 if reading.get("presence") else 0.0


class FusionEngine:
    def __init__(self, config: FusionConfig | None = None):
        self.config = config or FusionConfig()
        self.decision = "INSUFFICIENT_EVIDENCE"
        self.candidate = None
        self.candidate_count = 0
        self.profile_key = None
        self.rule = "NO_EVIDENCE"  # which threshold rule decided the last update (for explanations)

    def reset(self):
        self.decision = "INSUFFICIENT_EVIDENCE"
        self.candidate = None
        self.candidate_count = 0

    def _candidate(self, index):
        if index >= self.config.on_threshold:
            self.rule = "ABOVE_ON"
            return "PRESENT"
        if index <= self.config.off_threshold:
            self.rule = "BELOW_OFF"
            return "ABSENT"
        # Between thresholds: keep a settled present/absent state (no flicker). With nothing settled yet (start or a
        # profile change), settle on the nearer side of the midpoint instead of staying uncertain indefinitely.
        if self.decision in ("PRESENT", "ABSENT"):
            self.rule = "HELD"
            return self.decision
        self.rule = "MIDPOINT"
        return "PRESENT" if index > (self.config.on_threshold + self.config.off_threshold) / 2 else "ABSENT"

    def update(self, evidence: dict[str, float | None], weights: dict[str, float], profile_key,
               boosts: dict[str, float] | None = None) -> dict:
        """One fusion step. `evidence` maps source name to [0, 1] evidence or None if unavailable;
        `boosts` maps positive-only sources to an amount added to the index (0 = nothing heard/seen)."""
        if profile_key != self.profile_key:
            # A new operator profile starts its own persistence history.
            self.reset()
            self.profile_key = profile_key
        eligible = {name: weight for name, weight in weights.items() if weight > 0}
        available = {name: eligible[name] for name in eligible if evidence.get(name) is not None}
        coverage = sum(available.values()) / sum(eligible.values()) if eligible else 0.0
        contributions = {
            name: {"weight": eligible[name], "evidence": evidence.get(name),
                   "available": name in available,
                   "contribution": round(eligible[name] * evidence[name], 3) if name in available else None}
            for name in eligible
        }
        boost = sum(max(0.0, value) for value in (boosts or {}).values())
        for name, value in (boosts or {}).items():
            contributions[name] = {"weight": None, "evidence": value, "available": value > 0,
                                   "contribution": round(value, 3), "kind": "POSITIVE_ONLY_BOOST"}
        if not available and boost <= 0:
            self.reset()
            self.rule = "NO_EVIDENCE"
            return self._result(None, coverage, contributions, False)

        base = sum(weight * evidence[name] for name, weight in available.items()) / sum(available.values()) if available else 0.0
        index = min(1.0, base + boost)
        candidate = self._candidate(index)
        if candidate == self.candidate:
            self.candidate_count += 1
        else:
            self.candidate, self.candidate_count = candidate, 1
        if self.candidate_count >= self.config.persist_updates:
            self.decision = candidate
        elif self.decision == "INSUFFICIENT_EVIDENCE":
            self.decision = "UNCERTAIN"
        values = [evidence[name] for name in available]  # disagreement is between weighted sensors only
        disagreement = len(values) > 1 and max(values) - min(values) >= self.config.disagreement_gap
        return self._result(index, coverage, contributions, disagreement)

    def _result(self, index, coverage, contributions, disagreement):
        full = coverage >= 0.999
        decision = self.decision
        if decision == "ABSENT":
            decision = "NO_PERSON_INDICATED" if full else "NO_PERSON_INDICATED_PARTIAL_COVERAGE"
        elif decision == "PRESENT":
            decision = "POSSIBLE_PERSON"
        return {
            "version": VERSION, "status": "PROVISIONAL_NOT_CALIBRATED",
            "decision": decision, "index": round(index, 3) if index is not None else None,
            "index_is_probability": False, "coverage": round(coverage, 3),
            "coverage_status": "NONE" if index is None else "FULL" if full else "PARTIAL",
            "disagreement": disagreement, "contributions": contributions,
            "pending_candidate": self.candidate, "pending_count": self.candidate_count,
            "rule": self.rule if index is not None else "NO_EVIDENCE",
            "confirming": index is not None and self.candidate_count < self.config.persist_updates,
            "config": self.config.to_record(),
        }
