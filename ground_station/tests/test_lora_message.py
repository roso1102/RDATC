import unittest

from ares import lora_message as lm


class LoraMessageTests(unittest.TestCase):
    def test_golden_message_is_fixed_and_round_trips(self):
        packet = lm.encode(**lm.GOLDEN_FIELDS)
        self.assertEqual(len(packet), 38)
        # Frozen bytes: the C6 firmware self-test must produce exactly this. Change only with a version bump.
        self.assertEqual(packet.hex(), "a501011f010200b1106b204fbb0710ff3f2e010703b4003ed20029da03020105c3ac0f00a33a")
        message = lm.decode(packet)
        self.assertEqual(message["seq"], 513)
        self.assertTrue(message["event_triggered"])
        self.assertAlmostEqual(message["gps"]["lat"], 12.9716)
        self.assertAlmostEqual(message["gps"]["lon"], 77.5946)
        self.assertEqual(message["radar"]["state"], "MOVING_AND_STILL")
        self.assertTrue(message["radar"]["presence"])
        self.assertEqual(message["mic"], {"dbfs": -38, "voice": True, "knock": True})
        self.assertEqual(message["devices"]["types"], ["phone", "find_my_beacon"])
        self.assertEqual(message["devices"]["rssi_max_dbm"], -61)

    def test_missing_sensors_and_no_fix_decode_as_none(self):
        message = lm.decode(lm.encode(seq=1, lat_e7=129716000))
        self.assertIsNone(message["radar"])
        self.assertIsNone(message["mic"])
        self.assertIsNone(message["devices"])
        self.assertFalse(message["gps"]["fix"])
        self.assertIsNone(message["gps"]["lat"])  # coordinates without a fix are not trusted
        self.assertIsNone(message["gps"]["time_unix"])

    def test_errors_byte_carries_restart_reason_and_ble_failure(self):
        message = lm.decode(lm.encode(seq=1, errors=0x19))  # brownout restart + BLE scan failed
        self.assertEqual(message["last_restart"], "brownout (power dip)")
        self.assertTrue(message["ble_failed"])
        self.assertEqual(lm.decode(lm.encode(seq=1))["last_restart"], "unknown")  # fw 0.5 and older send 0

    def test_device_count_is_shown_as_a_range_and_learning_is_flagged(self):
        self.assertEqual([lm.device_range(n) for n in (0, 1, 2, 5, 6, 20, 21, 255)],
                         ["none", "1", "2–5", "2–5", "6–20", "6–20", "20+", "20+"])
        message = lm.decode(lm.encode(seq=1, flags=0x10, devices=7, errors=0x21))
        self.assertEqual(message["devices"]["range"], "6–20")
        self.assertTrue(message["devices"]["learning_background"])
        self.assertEqual(message["last_restart"], "power-on")

    def test_corrupt_or_foreign_packets_are_rejected(self):
        packet = bytearray(lm.encode(**lm.GOLDEN_FIELDS))
        for bad, reason in ((bytes(packet[:-1]), "38 bytes"),
                            (bytes(packet[:5]) + bytes([packet[5] ^ 0xFF]) + bytes(packet[6:]), "CRC")):
            with self.subTest(reason=reason), self.assertRaises(ValueError):
                lm.decode(bad)
        with self.assertRaisesRegex(ValueError, "not an ARES"):
            lm.decode(lm.encode(magic=0x42))
        with self.assertRaisesRegex(ValueError, "version"):
            lm.decode(lm.encode(version=2))


if __name__ == "__main__":
    unittest.main()
