import unittest

from ares.explain import explain
from ares.fusion import FusionEngine, sound_boost

CLEAR = {"camera": 0.7, "radar": 0.3}


def fused(evidence, boosts=None, times=2, engine=None):
    engine = engine or FusionEngine()
    result = None
    for _ in range(times):
        result = engine.update(evidence, CLEAR, "clear", boosts or {})
    return result


DETAILS = {"camera": {"best": 0.0, "status": "READY"}, "radar": {"distance_cm": 80, "source": "LORA"},
           "sound": {"age_s": 4.0, "kind": "voice", "fade_s": 13.0, "peak": 0.4},
           "devices": {"count": 24, "rssi": -33}}


class ExplainTests(unittest.TestCase):
    def test_radar_plus_voice_explains_each_part_and_the_fade(self):
        result = fused({"camera": 0.0, "radar": 1.0}, {"sound": sound_boost(4.0), "devices": 0.1})
        e = explain(result, DETAILS)
        parts = {f["name"]: f for f in e["factors"]}
        self.assertAlmostEqual(parts["radar"]["value"], 0.3)
        self.assertAlmostEqual(parts["camera"]["max"], 0.7)
        self.assertEqual(parts["camera"]["value"], 0.0)
        self.assertAlmostEqual(sum(f["value"] for f in e["factors"]), e["score"], places=2)  # bar adds up to the score
        self.assertTrue(e["sentence"].startswith("Human detected. Evidence for a person:"))
        self.assertIn("about 0.8 m away (via LoRa)", e["sentence"])
        self.assertIn("voice heard 4 s ago", e["sentence"])
        self.assertIn("0 of a possible 0.70", e["sentence"])
        self.assertEqual(e["rule"], "ABOVE_ON")
        self.assertIn("fades out in 9 s", e["changes"][0])
        self.assertIn("still between the thresholds", e["changes"][0])  # 0.40 after the fade: held

    def test_empty_scene_says_what_would_make_it_a_person(self):
        e = explain(fused({"camera": 0.0, "radar": 0.0}), {**DETAILS, "sound": {"age_s": None, "peak": 0.4}})
        self.assertTrue(e["sentence"].startswith("No person. Nothing indicates a person."))
        self.assertEqual(e["rule"], "BELOW_OFF")
        self.assertIn("needs +0.50", e["changes"][0])
        self.assertIn("a voice or knock (+0.40)", e["changes"][0])

    def test_held_and_settling_rules_are_named(self):
        engine = FusionEngine()
        fused({"camera": 0.9, "radar": 1.0}, engine=engine)                       # settle on person
        held = fused({"camera": 0.2, "radar": 1.0}, engine=engine, times=1)       # 0.44, between thresholds
        self.assertEqual(explain(held, DETAILS)["rule"], "HELD")
        self.assertIn("previous decision is kept", explain(held, DETAILS)["rule_text"])
        fresh = fused({"camera": 0.0, "radar": 1.0}, {"devices": 0.1}, times=1)   # 0.40 right after a start
        e = explain(fresh, DETAILS)
        self.assertEqual(e["rule"], "MIDPOINT")
        self.assertIn("Confirming", e["rule_text"])

    def test_no_sensor_reporting(self):
        e = explain(fused({"camera": None, "radar": None}), {})
        self.assertIsNone(e["score"])
        self.assertEqual(e["rule"], "NO_EVIDENCE")


if __name__ == "__main__":
    unittest.main()
