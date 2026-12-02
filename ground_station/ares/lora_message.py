"""ARES LoRa message v1: the C6 sensor hub's compact report to the Pi (PLAN step 9.3).

One definition shared with firmware/ares_sensor_hub/ares_lora_msg.h; both sides test against GOLDEN_HEX.
38 bytes, little-endian, sent once per second plus immediately on an event:

  off  field            type  meaning
  0    magic            u8    0xA5 (rejects other LoRa traffic on the same channel)
  1    version          u8    1
  2    node_id          u8
  3    flags            u8    bit0 event-triggered, bit1 GPS fix, bit2 radar ok, bit3 mic ok, bit4 devices ok
  4    seq              u16   message number (gaps = lost messages)
  6    gps_time         u32   UTC Unix seconds from GPS, 0 = unknown
  10   lat_e7           i32   latitude  x 1e7 (valid only with the GPS-fix flag)
  14   lon_e7           i32   longitude x 1e7
  18   fix_quality      u8    NMEA GGA quality (0 none, 1 GPS, 2 DGPS)
  19   satellites       u8
  20   radar_state      u8    LD2410: 0 none, 1 moving, 2 still, 3 moving+still
  21   moving_cm        u16
  23   moving_energy    u8    0-100
  24   still_cm         u16
  26   still_energy     u8    0-100
  27   mic_dbfs         i8    loudness in dBFS (-127..0)
  28   mic_events       u8    bit0 voice, bit1 knock (since the last message)
  29   devices          u8    distinct devices within about -70 dBm in the last window, background ignored (fw 0.7+)
  30   devices_new      u8    devices first seen since the last message
  31   device_types     u8    bit0 phone, bit1 watch/band, bit2 find-my beacon, bit3 other
  32   device_rssi_max  i8    strongest device signal (dBm)
  33   battery_mv       u16
  35   errors           u8    bits 0-3: why the C6 last restarted (RESET_REASONS); bit 4: BLE scan did not start;
                              bit 5: learning background devices (fw 0.7+, count is 0 meanwhile)
  36   crc16            u16   CRC-16/CCITT-FALSE over bytes 0-35
"""

from binascii import crc_hqx
import struct

MAGIC, VERSION, SIZE = 0xA5, 1, 38
_BODY = struct.Struct("<BBBBHIiiBBBHBHBbBBBBbHB")
_CRC = struct.Struct("<H")
FIELDS = ("magic", "version", "node_id", "flags", "seq", "gps_time", "lat_e7", "lon_e7", "fix_quality",
          "satellites", "radar_state", "moving_cm", "moving_energy", "still_cm", "still_energy", "mic_dbfs",
          "mic_events", "devices", "devices_new", "device_types", "device_rssi_max", "battery_mv", "errors")
FLAGS = {"event": 0x01, "gps_fix": 0x02, "radar_ok": 0x04, "mic_ok": 0x08, "devices_ok": 0x10}
RADAR_STATES = {0: "NONE", 1: "MOVING", 2: "STILL", 3: "MOVING_AND_STILL"}
MIC_EVENTS = {"voice": 0x01, "knock": 0x02}
DEVICE_TYPES = {"phone": 0x01, "watch": 0x02, "find_my_beacon": 0x04, "other": 0x08}


def device_range(count: int) -> str:
    """Counts are approximate (phones rotate addresses), so they are shown as ranges, not exact numbers."""
    return "none" if count == 0 else "1" if count == 1 else "2–5" if count <= 5 else "6–20" if count <= 20 else "20+"


# esp_reset_reason_t, sent by the C6 (fw 0.6+) in the low 4 bits of `errors`; 0 from older firmware
RESET_REASONS = {0: "unknown", 1: "power-on", 2: "reset pin", 3: "software", 4: "crash", 5: "watchdog (interrupt)",
                 6: "watchdog (loop stuck)", 7: "watchdog", 8: "deep sleep", 9: "brownout (power dip)", 11: "USB",
                 12: "JTAG", 13: "eFuse", 14: "power glitch", 15: "CPU lockup"}
assert _BODY.size + _CRC.size == SIZE


def crc16(data: bytes) -> int:
    return crc_hqx(data, 0xFFFF)  # CRC-16/CCITT-FALSE


def encode(**fields) -> bytes:
    """Build a message (used by tests and the fixture stream; the C6 builds the same bytes in C)."""
    values = {name: 0 for name in FIELDS} | {"magic": MAGIC, "version": VERSION} | fields
    body = _BODY.pack(*(values[name] for name in FIELDS))
    return body + _CRC.pack(crc16(body))


def decode(packet: bytes) -> dict:
    """Validate and decode one received packet. Raises ValueError for anything that is not a valid v1 message."""
    if len(packet) != SIZE:
        raise ValueError(f"expected {SIZE} bytes, got {len(packet)}")
    body = packet[:_BODY.size]
    if crc16(body) != _CRC.unpack(packet[_BODY.size:])[0]:
        raise ValueError("CRC mismatch")
    raw = dict(zip(FIELDS, _BODY.unpack(body)))
    if raw["magic"] != MAGIC:
        raise ValueError("not an ARES message")
    if raw["version"] != VERSION:
        raise ValueError(f"unsupported message version {raw['version']}")
    flag = lambda name: bool(raw["flags"] & FLAGS[name])
    fix = flag("gps_fix")
    return {
        "node_id": raw["node_id"], "seq": raw["seq"], "event_triggered": flag("event"),
        "gps": {"fix": fix, "time_unix": raw["gps_time"] or None, "quality": raw["fix_quality"],
                "satellites": raw["satellites"],
                "lat": raw["lat_e7"] / 1e7 if fix else None, "lon": raw["lon_e7"] / 1e7 if fix else None},
        "radar": None if not flag("radar_ok") else {
            "state": RADAR_STATES.get(raw["radar_state"], "INVALID"),
            "presence": raw["radar_state"] in (1, 2, 3),
            "moving_cm": raw["moving_cm"], "moving_energy": raw["moving_energy"],
            "still_cm": raw["still_cm"], "still_energy": raw["still_energy"]},
        "mic": None if not flag("mic_ok") else {
            "dbfs": raw["mic_dbfs"], **{name: bool(raw["mic_events"] & bit) for name, bit in MIC_EVENTS.items()}},
        "devices": None if not flag("devices_ok") else {
            "count": raw["devices"], "range": device_range(raw["devices"]), "new": raw["devices_new"],
            "rssi_max_dbm": raw["device_rssi_max"], "learning_background": bool(raw["errors"] & 0x20),
            "types": [name for name, bit in DEVICE_TYPES.items() if raw["device_types"] & bit]},
        "battery_mv": raw["battery_mv"] or None, "errors": raw["errors"],
        "last_restart": RESET_REASONS.get(raw["errors"] & 0x0F, "unknown"), "ble_failed": bool(raw["errors"] & 0x10),
    }


# Reference message both implementations must produce byte-for-byte (see tests/test_lora_message.py).
GOLDEN_FIELDS = dict(node_id=1, flags=0x1F, seq=513, gps_time=1796256000, lat_e7=129716000, lon_e7=775946000,
                     fix_quality=1, satellites=7, radar_state=3, moving_cm=180, moving_energy=62, still_cm=210,
                     still_energy=41, mic_dbfs=-38, mic_events=0x03, devices=2, devices_new=1, device_types=0x05,
                     device_rssi_max=-61, battery_mv=4012, errors=0)
GOLDEN_HEX = encode(**GOLDEN_FIELDS).hex()
