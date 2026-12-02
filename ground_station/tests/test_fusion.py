import unittest

from ares.backend import PROFILES
from ares.fusion import FusionConfig, FusionEngine, camera_evidence, radar_evidence

CLEAR, REDUCED = PROFILES["clear"], PROFILES["reduced_visibility"]


def run(engine, evidence, weights=CLEAR, profile="clear", times=1):
    result = None
    for _ in range(times):
        result = engine.update(evidence, weights, profile)
    return result


class EvidenceMappingTests(unittest.TestCase):
    def test_camera_uses_best_person_score_and_zero_only_for_a_current_empty_frame(self):
        ready = {"status": "READY", "detections": [{"score": 0.4}, {"score": 0.82}]}
        self.assertEqual(camera_evidence(ready), 0.82)
        self.assertEqual(camera_evidence({"status": "READY", "detections": []}), 0.0)
        for status in ("CAMERA_UNAVAILABLE", "TEST_PATTERN", "WAITING_FOR_FRAME", "MODEL_NOT_LOADED"):
            self.assertIsNone(camera_evidence({"status": status, "detections": []}))

    def test_camera_score_needs_two_of_the_last_three_frames(self):
        ready = {"status": "READY", "detections": [{"score": 0.9}]}
        self.assertEqual(camera_evidence(ready, [0.0, 0.0, 0.9]), 0.0)   # one-frame blip does not count
        self.assertEqual(camera_evidence(ready, [0.0, 0.7, 0.9]), 0.7)   # two frames: the weaker one counts
        self.assertEqual(camera_evidence(ready, [0.8, 0.9]), 0.8)        # warm-up: both of two frames
        self.assertEqual(camera_evidence(ready, [0.6, 0.0, 0.7, 0.8]), 0.7)  # only the last three matter

    def test_top_view_miss_is_no_information_not_absence(self):
        empty = {"status": "READY", "detections": []}
        self.assertEqual(camera_evidence(empty, [0.0, 0.0, 0.0], "front"), 0.0)
        self.assertIsNone(camera_evidence(empty, [0.0, 0.0, 0.0], "top"))
        seen = {"status": "READY", "detections": [{"score": 0.6}]}
        self.assertEqual(camera_evidence(seen, [0.5, 0.6, 0.0], "top"), 0.5)

    def test_frame_score_uses_per_mode_floor_and_motion_only_in_top(self):
        from ares.fusion import MOTION_EVIDENCE, frame_score

        self.assertEqual(frame_score(0.30, False, "front"), 0.0)   # below the front floor
        self.assertEqual(frame_score(0.30, False, "top"), 0.30)    # above the lower top floor
        self.assertEqual(frame_score(0.0, True, "front"), 0.0)     # motion ignored in front
        self.assertEqual(frame_score(0.0, True, "top"), MOTION_EVIDENCE)
        self.assertEqual(frame_score(0.9, True, "top"), 0.9)       # a detection outranks motion

    def test_motion_detector_sees_change_and_ignores_brightness(self):
        from io import BytesIO
        from PIL import Image
        from ares.detector import MotionDetector

        def jpeg(fill, square=None):
            image = Image.new("L", (320, 240), fill)
            if square:
                image.paste(255, (100, 60, 220, 180))
            out = BytesIO(); image.convert("RGB").save(out, "JPEG"); return out.getvalue()

        motion = MotionDetector()
        self.assertFalse(motion.update(jpeg(60))["motion"])        # first frame sets the background
        self.assertFalse(motion.update(jpeg(110))["motion"])       # whole-frame exposure change
        self.assertTrue(motion.update(jpeg(110, square=True))["motion"])

    def test_positive_only_boosts_only_raise_the_index(self):
        from ares.fusion import DEVICE_BOOST, SOUND_BOOST, SOUND_FADE_S, device_boost, sound_boost

        self.assertEqual(sound_boost(None), 0.0)                      # nothing heard: adds nothing
        self.assertEqual(sound_boost(0), SOUND_BOOST)
        self.assertAlmostEqual(sound_boost(SOUND_FADE_S / 2), SOUND_BOOST / 2, places=3)
        self.assertEqual(sound_boost(SOUND_FADE_S + 1), 0.0)
        self.assertEqual(device_boost(None), 0.0)
        self.assertEqual(device_boost({"count": 0, "rssi_max_dbm": 0}), 0.0)
        self.assertEqual(device_boost({"count": 2, "rssi_max_dbm": -90}), 0.0)  # only far devices
        self.assertEqual(device_boost({"count": 1, "rssi_max_dbm": -50}), DEVICE_BOOST)

        # Clear profile: radar alone (0.3) is "no person"; radar plus a fresh shout becomes "possible person".
        weights = {"camera": 0.7, "radar": 0.3}
        quiet = run(FusionEngine(), {"camera": 0.0, "radar": 1.0}, weights, times=2)
        self.assertEqual(quiet["decision"], "NO_PERSON_INDICATED")
        engine = FusionEngine()
        for _ in range(2):
            shout = engine.update({"camera": 0.0, "radar": 1.0}, weights, "clear", {"sound": sound_boost(0), "devices": 0.0})
        self.assertAlmostEqual(shout["index"], 0.7)
        self.assertEqual(shout["decision"], "POSSIBLE_PERSON")
        self.assertEqual(shout["coverage"], 1.0)                      # boosts never change coverage
        # A shout with camera and radar both unavailable is evidence, but alone it is not a detection.
        alone = FusionEngine().update({"camera": None, "radar": None}, weights, "clear", {"sound": sound_boost(0)})
        self.assertAlmostEqual(alone["index"], SOUND_BOOST)
        self.assertNotEqual(alone["decision"], "POSSIBLE_PERSON")
        # Silence never lowers the score.
        silent = run(FusionEngine(), {"camera": 0.9, "radar": 1.0}, weights, times=2)
        with_silence = FusionEngine()
        for _ in range(2):
            result = with_silence.update({"camera": 0.9, "radar": 1.0}, weights, "clear", {"sound": 0.0, "devices": 0.0})
        self.assertEqual(result["index"], silent["index"])

    def test_between_thresholds_settles_instead_of_staying_uncertain(self):
        weights = {"camera": 0.7, "radar": 0.3}
        low = run(FusionEngine(), {"camera": 0.0, "radar": 1.0}, weights, times=2,)            # 0.30 -> clear
        self.assertEqual(low["decision"], "NO_PERSON_INDICATED")
        engine = FusionEngine()
        for _ in range(2):
            mid_low = engine.update({"camera": 0.0, "radar": 1.0}, weights, "clear", {"devices": 0.05})  # 0.35
        self.assertEqual(mid_low["decision"], "NO_PERSON_INDICATED")
        engine = FusionEngine()
        for _ in range(2):
            mid_high = engine.update({"camera": 0.0, "radar": 1.0}, weights, "clear", {"sound": 0.15})  # 0.45
        self.assertEqual(mid_high["decision"], "POSSIBLE_PERSON")

    def test_every_profile_has_positive_only_boosts(self):
        from ares.backend import BOOSTS
        self.assertEqual(set(BOOSTS), set(PROFILES))
        for name, boost in BOOSTS.items():
            with self.subTest(profile=name):
                self.assertTrue(0 < boost["sound"] <= 0.5 and 0 < boost["devices"] <= 0.15)
        self.assertGreater(BOOSTS["earthquake"]["sound"], BOOSTS["fire_smoke"]["sound"])

    def test_radar_maps_target_flag_not_raw_energy(self):
        self.assertEqual(radar_evidence(True, {"presence": True, "moving_energy": 3, "valid": True}), 1.0)
        self.assertEqual(radar_evidence(True, {"presence": False, "moving_energy": 100}), 0.0)
        self.assertIsNone(radar_evidence(False, {"presence": True}))
        self.assertIsNone(radar_evidence(True, {"presence": True, "valid": False}))


class FusionTests(unittest.TestCase):
    def test_no_inputs_is_insufficient_evidence_not_absence(self):
        result = run(FusionEngine(), {"camera": None, "radar": None})
        self.assertEqual(result["decision"], "INSUFFICIENT_EVIDENCE")
        self.assertIsNone(result["index"])
        self.assertEqual(result["coverage_status"], "NONE")
        self.assertFalse(result["index_is_probability"])

    def test_decision_needs_persistence(self):
        engine = FusionEngine()
        first = run(engine, {"camera": 0.9, "radar": 1.0})
        self.assertEqual(first["decision"], "UNCERTAIN")
        self.assertEqual((first["pending_candidate"], first["pending_count"]), ("PRESENT", 1))
        second = run(engine, {"camera": 0.9, "radar": 1.0})
        self.assertEqual(second["decision"], "POSSIBLE_PERSON")
        self.assertAlmostEqual(second["index"], 0.93)
        self.assertEqual(second["coverage_status"], "FULL")

    def test_hysteresis_holds_between_thresholds_and_needs_persistence_to_clear(self):
        engine = FusionEngine()
        run(engine, {"camera": 0.9, "radar": 1.0}, times=2)
        self.assertEqual(run(engine, {"camera": 0.2, "radar": 1.0})["decision"], "POSSIBLE_PERSON")  # 0.44
        self.assertEqual(run(engine, {"camera": 0.0, "radar": 0.0})["decision"], "POSSIBLE_PERSON")
        self.assertEqual(run(engine, {"camera": 0.0, "radar": 0.0})["decision"], "NO_PERSON_INDICATED")

    def test_missing_radar_is_excluded_not_counted_as_absence(self):
        result = run(FusionEngine(), {"camera": 0.9, "radar": None}, times=2)
        self.assertAlmostEqual(result["index"], 0.9)  # Renormalised; not 0.7 * 0.9.
        self.assertEqual(result["coverage"], 0.7)
        self.assertEqual(result["coverage_status"], "PARTIAL")
        self.assertFalse(result["contributions"]["radar"]["available"])
        self.assertIsNone(result["contributions"]["radar"]["contribution"])

    def test_partial_coverage_never_claims_a_clear_scene(self):
        result = run(FusionEngine(), {"camera": 0.0, "radar": None}, times=2)
        self.assertEqual(result["decision"], "NO_PERSON_INDICATED_PARTIAL_COVERAGE")

    def test_profiles_change_weights_and_disagreement_is_flagged(self):
        evidence = {"camera": 0.0, "radar": 1.0}  # Radar target the camera cannot see.
        clear = run(FusionEngine(), evidence, CLEAR, "clear", times=2)
        reduced = run(FusionEngine(), evidence, REDUCED, "reduced_visibility", times=2)
        self.assertAlmostEqual(clear["index"], 0.3)
        self.assertEqual(clear["decision"], "NO_PERSON_INDICATED")
        self.assertAlmostEqual(reduced["index"], 0.8)
        self.assertEqual(reduced["decision"], "POSSIBLE_PERSON")
        self.assertTrue(clear["disagreement"] and reduced["disagreement"])
        self.assertFalse(run(FusionEngine(), {"camera": 0.9, "radar": 1.0})["disagreement"])

    def test_profile_change_restarts_persistence(self):
        engine = FusionEngine()
        run(engine, {"camera": 0.9, "radar": 1.0}, times=2)
        changed = run(engine, {"camera": 0.9, "radar": 1.0}, REDUCED, "reduced_visibility")
        self.assertEqual(changed["decision"], "UNCERTAIN")
        self.assertEqual(changed["pending_count"], 1)

    def test_a_source_without_a_weight_is_never_an_input(self):
        result = run(FusionEngine(), {"camera": 0.0, "radar": 0.0, "unweighted": 1.0}, times=2)
        self.assertNotIn("unweighted", result["contributions"])
        self.assertEqual(result["index"], 0.0)

    def test_invalid_configuration_is_rejected(self):
        for kwargs in ({"on_threshold": 0.3, "off_threshold": 0.5}, {"persist_updates": 0}):
            with self.assertRaises(ValueError):
                FusionConfig(**kwargs)


class DisasterProfileTests(unittest.TestCase):
    def test_priors_are_valid_camera_radar_weights(self):
        from ares.backend import PROFILE_INFO, applied_weights

        self.assertEqual(set(PROFILES), set(PROFILE_INFO))
        for name, prior in PROFILES.items():
            with self.subTest(profile=name):
                self.assertAlmostEqual(sum(prior.values()), 1.0)
                self.assertTrue(all(weight >= 0 for weight in prior.values()))
                self.assertEqual(set(prior), {"camera", "radar"})
                self.assertEqual(applied_weights(prior), prior)
        self.assertEqual(applied_weights({"camera": 0.1, "radar": 0.8}), {"camera": 0.1111, "radar": 0.8889})
        self.assertEqual(applied_weights(PROFILES["clear"]), PROFILES["clear"])

    def test_disaster_profiles_drive_fusion_with_applied_weights_only(self):
        from ares.backend import applied_weights

        weights = applied_weights(PROFILES["earthquake"])
        result = run(FusionEngine(), {"camera": 0.0, "radar": 1.0}, weights, "earthquake", times=2)
        self.assertEqual(result["coverage_status"], "FULL")
        self.assertAlmostEqual(result["index"], 0.8421, places=3)
        self.assertEqual(result["decision"], "POSSIBLE_PERSON")
