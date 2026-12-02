// Nearby-device detection: BLE advertisements + Wi-Fi probe requests (2.4 GHz only).
// Addresses are hashed (SHA-256 with a random salt chosen at every boot) as soon as they are seen;
// raw addresses are never stored or sent. Counts are approximate: phones rotate random addresses.
#pragma once
#include <stdint.h>

struct DeviceSummary {
  uint8_t count;     // distinct devices seen in the last window, above the RSSI floor, not background
  uint8_t fresh;     // first seen since the last summary
  uint8_t types;     // ARES_DEV_* bits
  int8_t rssi_max;   // strongest signal (dBm), 0 if none
};

bool devicesBegin();          // starts BLE scanning and Wi-Fi probe listening; false if the BLE scan did not start
void devicesLoop();           // call often: hops Wi-Fi channels, drains captured probes
DeviceSummary devicesTake();  // summary since the last call (also forgets old entries)
// Background learning (30 s, also at boot): every device heard is remembered and ignored afterwards, so team laptops,
// the Pi, TVs and beacons stop counting. Keep the scene empty while it runs. Phones that change address come back.
void devicesLearnBackground();
bool devicesLearning();
int devicesBackgroundCount();
