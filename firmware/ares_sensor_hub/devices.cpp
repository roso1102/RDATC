#include "devices.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include "mbedtls/sha256.h"
#include "ares_lora_msg.h"

static const uint32_t WINDOW_MS = 15000;   // a device counts if seen in the last 15 s
static const int RSSI_FLOOR_DBM = -85;     // ignore very distant devices
static const uint32_t HOP_MS = 250;        // Wi-Fi channel dwell
static const uint8_t CHANNELS[] = {1, 6, 11};
static const int MAX_DEVICES = 64;

struct Entry { uint32_t hash, last_ms; int8_t rssi; uint8_t type; bool reported; };
static Entry table[MAX_DEVICES];
static int used = 0;
static uint8_t salt[16];
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

static uint32_t hashAddress(const uint8_t *mac) {
  uint8_t in[22], out[32];
  memcpy(in, salt, 16);
  memcpy(in + 16, mac, 6);
  mbedtls_sha256(in, sizeof(in), out, 0);
  return out[0] | (out[1] << 8) | (out[2] << 16) | ((uint32_t)out[3] << 24);
}

// Called from the BLE and Wi-Fi tasks: keep it short.
static void seen(const uint8_t *mac, int rssi, uint8_t type) {
  if (rssi < RSSI_FLOOR_DBM) return;
  uint32_t h = hashAddress(mac), now = millis();
  portENTER_CRITICAL(&lock);
  int slot = -1, oldest = 0;
  for (int i = 0; i < used; i++) {
    if (table[i].hash == h) { slot = i; break; }
    if (table[i].last_ms < table[oldest].last_ms) oldest = i;
  }
  if (slot < 0) {
    slot = used < MAX_DEVICES ? used++ : oldest;
    table[slot] = {h, now, (int8_t)rssi, type, false};
  } else {
    table[slot].last_ms = now;
    table[slot].rssi = (int8_t)rssi;
    table[slot].type |= type;
  }
  portEXIT_CRITICAL(&lock);
}

// ---------- BLE ----------
static uint8_t classify(BLEAdvertisedDevice &d) {
  if (d.haveManufacturerData()) {
    String m = d.getManufacturerData();
    if (m.length() >= 3) {
      uint16_t company = (uint8_t)m[0] | ((uint8_t)m[1] << 8);
      uint8_t kind = (uint8_t)m[2];
      if (company == 0x004C) {                      // Apple
        if (kind == 0x12) return ARES_DEV_FIND_MY;    // Find My (also sent by powered-off iPhones)
        if (kind == 0x10 || kind == 0x0C || kind == 0x0F) return ARES_DEV_PHONE;
      }
      if (company == 0x0075) return ARES_DEV_PHONE; // Samsung (phone or watch)
    }
  }
  if (d.haveServiceData()) {
    BLEUUID uuid = d.getServiceDataUUID();
    String data = d.getServiceData();
    if (uuid.equals(BLEUUID((uint16_t)0xFEAA)) && data.length() && ((uint8_t)data[0] == 0x40 || (uint8_t)data[0] == 0x41))
      return ARES_DEV_FIND_MY;                      // Google Find My Device network
  }
  if (d.haveAppearance() && (d.getAppearance() >> 6) == 3) return ARES_DEV_WATCH;  // appearance category "watch"
  return ARES_DEV_OTHER;
}

class ScanCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice d) override {
    BLEAddress address = d.getAddress();  // keep it alive while its bytes are hashed
    seen(address.getNative(), d.getRSSI(), classify(d));
  }
};

// ---------- Wi-Fi probe requests ----------
static void onPacket(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
  if (pkt->rx_ctrl.sig_len < 24 || pkt->payload[0] != 0x40) return;  // probe request
  seen(pkt->payload + 10, pkt->rx_ctrl.rssi, ARES_DEV_OTHER);        // phone or laptop: cannot tell which
}

static uint32_t last_hop = 0;
static uint8_t hop = 0;
static BLEScan *scan = nullptr;

void devicesBegin() {
  esp_fill_random(salt, sizeof(salt));  // new salt every boot: hashes cannot be linked across sessions
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  wifi_promiscuous_filter_t filter = {.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT};
  esp_wifi_set_promiscuous_filter(&filter);
  esp_wifi_set_promiscuous_rx_cb(onPacket);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(CHANNELS[0], WIFI_SECOND_CHAN_NONE);

  BLEDevice::init("");
  scan = BLEDevice::getScan();
  scan->setAdvertisedDeviceCallbacks(new ScanCallbacks(), true);
  scan->setActiveScan(false);  // passive: we never send scan requests
  scan->setInterval(160);
  scan->setWindow(80);         // 50% of the radio time, leaves room for Wi-Fi
  scan->start(0, nullptr, false);
}

void devicesLoop() {
  if (millis() - last_hop >= HOP_MS) {
    last_hop = millis();
    hop = (hop + 1) % sizeof(CHANNELS);
    esp_wifi_set_channel(CHANNELS[hop], WIFI_SECOND_CHAN_NONE);
  }
}

DeviceSummary devicesTake() {
  DeviceSummary s = {0, 0, 0, 0};
  uint32_t now = millis();
  portENTER_CRITICAL(&lock);
  for (int i = 0; i < used; ) {
    if (now - table[i].last_ms > WINDOW_MS) { table[i] = table[--used]; continue; }  // forget old devices
    if (s.count < 255) s.count++;
    if (!table[i].reported) { table[i].reported = true; if (s.fresh < 255) s.fresh++; }
    s.types |= table[i].type;
    if (s.rssi_max == 0 || table[i].rssi > s.rssi_max) s.rssi_max = table[i].rssi;
    i++;
  }
  portEXIT_CRITICAL(&lock);
  if (scan) scan->clearResults();  // the BLE library also keeps a copy; free it
  return s;
}
