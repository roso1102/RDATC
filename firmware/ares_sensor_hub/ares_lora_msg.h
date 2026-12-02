// ARES LoRa message v1 — the C6 sensor hub's compact report to the Pi (PLAN step 9.3).
// Must match ground_station/ares/lora_message.py byte for byte. Field table and meanings are there.
// Self-test: aresLoraGoldenOk() must return true at boot (same reference message as the Python tests).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ARES_LORA_MAGIC   0xA5
#define ARES_LORA_VERSION 1

// flags
#define ARES_FLAG_EVENT      0x01
#define ARES_FLAG_GPS_FIX    0x02
#define ARES_FLAG_RADAR_OK   0x04
#define ARES_FLAG_MIC_OK     0x08
#define ARES_FLAG_DEVICES_OK 0x10
// mic_events
#define ARES_MIC_VOICE 0x01
#define ARES_MIC_KNOCK 0x02
// device_types
#define ARES_DEV_PHONE    0x01
#define ARES_DEV_WATCH    0x02
#define ARES_DEV_FIND_MY  0x04
#define ARES_DEV_OTHER    0x08

typedef struct __attribute__((packed)) {
  uint8_t  magic, version, node_id, flags;
  uint16_t seq;
  uint32_t gps_time;          // UTC Unix seconds, 0 = unknown
  int32_t  lat_e7, lon_e7;    // degrees x 1e7, valid only with ARES_FLAG_GPS_FIX
  uint8_t  fix_quality, satellites;
  uint8_t  radar_state;       // 0 none, 1 moving, 2 still, 3 both
  uint16_t moving_cm;
  uint8_t  moving_energy;
  uint16_t still_cm;
  uint8_t  still_energy;
  int8_t   mic_dbfs;
  uint8_t  mic_events;
  uint8_t  devices, devices_new, device_types;
  int8_t   device_rssi_max;
  uint16_t battery_mv;
  uint8_t  errors;
  uint16_t crc16;             // CRC-16/CCITT-FALSE over all bytes before it
} AresLoraMsg;

static_assert(sizeof(AresLoraMsg) == 38, "ARES LoRa message v1 must be 38 bytes");

static inline uint16_t aresCrc16(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFF;
  while (len--) {
    crc ^= (uint16_t)(*data++) << 8;
    for (int bit = 0; bit < 8; bit++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
  }
  return crc;
}

// Fills magic, version and CRC; call after setting every other field. ESP32 is little-endian like the wire format.
static inline void aresLoraFinish(AresLoraMsg *m) {
  m->magic = ARES_LORA_MAGIC;
  m->version = ARES_LORA_VERSION;
  m->crc16 = aresCrc16((const uint8_t *)m, offsetof(AresLoraMsg, crc16));
}

// Same reference message as lora_message.GOLDEN_FIELDS / test_lora_message.py.
static inline bool aresLoraGoldenOk() {
  static const uint8_t expected[38] = {
    0xa5, 0x01, 0x01, 0x1f, 0x01, 0x02, 0x00, 0xb1, 0x10, 0x6b, 0x20, 0x4f, 0xbb, 0x07, 0x10, 0xff, 0x3f, 0x2e, 0x01,
    0x07, 0x03, 0xb4, 0x00, 0x3e, 0xd2, 0x00, 0x29, 0xda, 0x03, 0x02, 0x01, 0x05, 0xc3, 0xac, 0x0f, 0x00, 0xa3, 0x3a};
  AresLoraMsg m;
  memset(&m, 0, sizeof(m));
  m.node_id = 1; m.flags = 0x1F; m.seq = 513; m.gps_time = 1796256000; m.lat_e7 = 129716000; m.lon_e7 = 775946000;
  m.fix_quality = 1; m.satellites = 7; m.radar_state = 3; m.moving_cm = 180; m.moving_energy = 62; m.still_cm = 210;
  m.still_energy = 41; m.mic_dbfs = -38; m.mic_events = 0x03; m.devices = 2; m.devices_new = 1; m.device_types = 0x05;
  m.device_rssi_max = -61; m.battery_mv = 4012; m.errors = 0;
  aresLoraFinish(&m);
  return memcmp(&m, expected, sizeof(expected)) == 0;
}
