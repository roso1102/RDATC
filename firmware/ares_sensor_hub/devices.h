// Nearby-device detection: BLE advertisements + Wi-Fi probe requests (2.4 GHz only).
// Addresses are hashed (SHA-256 with a random salt chosen at every boot) as soon as they are seen;
// raw addresses are never stored or sent. Counts are approximate: phones rotate random addresses.
#pragma once
#include <stdint.h>

struct DeviceSummary {
  uint8_t count;     // distinct devices seen in the last window, above the RSSI floor
  uint8_t fresh;     // first seen since the last summary
  uint8_t types;     // ARES_DEV_* bits
  int8_t rssi_max;   // strongest signal (dBm), 0 if none
};

void devicesBegin();          // starts BLE scanning and Wi-Fi probe listening
void devicesLoop();           // call often: hops Wi-Fi channels, drains captured probes
DeviceSummary devicesTake();  // summary since the last call (also forgets old entries)
