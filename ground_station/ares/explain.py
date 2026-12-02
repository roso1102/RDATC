"""Plain-language explanation of one fusion decision: what each sensor added, which rule decided, and what would
change it. Built from the fusion result plus sensor details; recorded with every decision.

`details` keys (all optional):
  camera:  {"best": float | None, "status": str}
  radar:   {"distance_cm": int | None, "source": "BLE" | "LORA" | None}
  sound:   {"age_s": float | None, "kind": "voice" | "knock" | None, "fade_s": float, "peak": float}
  devices: {"count": int | None, "rssi": int | None}
  profile: str (label)
"""

from .lora_message import device_range

LABELS = {"camera": "Camera", "radar": "Radar", "sound": "Sound", "devices": "Nearby devices"}


def _factors(result: dict, details: dict) -> list[dict]:
    parts = result.get("contributions", {})
    weighted = {n: p for n, p in parts.items() if p.get("kind") != "POSITIVE_ONLY_BOOST"}
    available_weight = sum(p["weight"] for p in weighted.values() if p["available"]) or 0.0
    factors = []
    for name, part in weighted.items():
        share = part["weight"] / available_weight if part["available"] and available_weight else 0.0
        value = share * (part["evidence"] or 0.0) if part["available"] else 0.0
        factors.append({"name": name, "label": LABELS.get(name, name), "value": round(value, 3),
                        "max": round(share, 3), "available": part["available"], "kind": "weighted",
                        "detail": _detail(name, part, details)})
    for name, part in parts.items():
        if part.get("kind") == "POSITIVE_ONLY_BOOST":
            factors.append({"name": name, "label": LABELS.get(name, name), "value": round(part["evidence"] or 0.0, 3),
                            "max": None, "available": True, "kind": "boost", "detail": _detail(name, part, details)})
    return factors


def _detail(name: str, part: dict, details: dict) -> str:
    if name == "camera":
        if not part["available"]:
            return "camera offline or not detecting"
        best = (details.get("camera") or {}).get("best")
        return f"sees a person (score {best:.2f})" if part["evidence"] else "sees no one"
    if name == "radar":
        if not part["available"]:
            return "radar not reporting"
        radar = details.get("radar") or {}
        via = " (via LoRa)" if radar.get("source") == "LORA" else ""
        distance = radar.get("distance_cm")
        where = f" about {distance / 100:.1f} m away" if distance else ""
        return f"senses someone{where}{via}" if part["evidence"] else f"senses no one{via}"
    if name == "sound":
        sound = details.get("sound") or {}
        if not part["evidence"]:
            return "silent (adds nothing; silence never counts against)"
        kind = sound.get("kind") or "voice or knock"
        return f"{kind} heard {sound.get('age_s', 0):.0f} s ago, fading"
    if name == "devices":
        devices = details.get("devices") or {}
        if not part["evidence"]:
            return "no device close by (adds nothing)"
        count = devices.get("count")
        seen = f"{device_range(count)} near the node" if count is not None else "seen"
        return f"{seen}, closest {devices.get('rssi')} dBm (a phone is not proof of a person)"
    return ""


RULES = {
    "ABOVE_ON": "Score {score:.2f} is at or above {on:.2f}, which counts as a person.",
    "BELOW_OFF": "Score {score:.2f} is at or below {off:.2f}, which counts as no one.",
    "HELD": "Score {score:.2f} is between {off:.2f} and {on:.2f}, so the previous decision is kept (no flicker).",
    "MIDPOINT": "Score {score:.2f} is between {off:.2f} and {on:.2f} right after a restart, so it settles on the nearer "
                "side of {mid:.2f}.",
    "NO_EVIDENCE": "No sensor is reporting, so there is nothing to decide on.",
}


def explain(result: dict, details: dict) -> dict:
    config = result.get("config", {})
    on, off = config.get("on_threshold", 0.5), config.get("off_threshold", 0.3)
    score, decision = result.get("index"), result.get("decision", "")
    factors = _factors(result, details)
    person = decision == "POSSIBLE_PERSON"

    if score is None:
        return {"factors": factors, "score": None, "on": on, "off": off, "rule": "NO_EVIDENCE",
                "rule_text": RULES["NO_EVIDENCE"], "sentence": "No decision: no sensor is reporting.", "changes": []}

    pushing = [f for f in factors if f["value"] > 0]
    quiet = [f for f in factors if f["value"] <= 0 and f["kind"] == "weighted"]
    said = lambda f: f"{f['label'].lower()} {f['detail']} (+{f['value']:.2f})"
    unsaid = lambda f: f"{f['label'].lower()} {f['detail']} (0 of a possible {f['max']:.2f})"
    head = "Human detected" if person else "No person" if decision.startswith("NO_PERSON") else "Undecided"
    sentence = f"{head}. "
    sentence += (f"Evidence for a person: {'; '.join(said(f) for f in pushing)}. " if pushing
                 else "Nothing indicates a person. ")
    if quiet:
        sentence += f"Not detecting: {'; '.join(unsaid(f) for f in quiet)}. "
    sentence += f"Score {score:.2f}."

    rule = result.get("rule", "HELD")
    rule_text = RULES.get(rule, "").format(score=score, on=on, off=off, mid=(on + off) / 2)
    if result.get("confirming"):
        rule_text += " Confirming: the decision changes only after 2 updates in a row (about 1 s)."
    if result.get("coverage_status") == "PARTIAL":
        rule_text += f" Only {result['coverage'] * 100:.0f}% of the weighted sensors are reporting."

    changes = []
    sound = next((f for f in factors if f["name"] == "sound"), None)
    sd = details.get("sound") or {}
    if sound and sound["value"] > 0 and sd.get("age_s") is not None:
        left, after = max(0.0, sd.get("fade_s", 13) - sd["age_s"]), score - sound["value"]
        outcome = ("then no person" if after <= off else "then a person" if after >= on
                   else "still between the thresholds, so the current decision is kept")
        changes.append(f"The sound boost fades out in {left:.0f} s: score {after:.2f}, {outcome}.")
    if person:
        need = score - off
        biggest = sorted((f for f in pushing if f["name"] != "sound"), key=lambda f: -f["value"])
        if biggest:
            changes.append(f"To switch to no person the score must fall to {off:.2f} or below (−{need:.2f}), "
                           f"e.g. if the {biggest[0]['label'].lower()} stops (−{biggest[0]['value']:.2f}).")
    else:
        need = on - score
        options = [f"the {f['label'].lower()} seeing a person (up to +{f['max']:.2f})" for f in quiet if f["max"]]
        if sd.get("peak"):
            options.append(f"a voice or knock (+{sd['peak']:.2f})")
        if options:
            changes.append(f"To switch to a person the score needs +{need:.2f} to reach {on:.2f}: "
                           f"{' or '.join(options)}.")
    return {"factors": factors, "score": score, "on": on, "off": off, "rule": rule, "rule_text": rule_text,
            "sentence": sentence, "changes": changes}
