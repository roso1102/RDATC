#include "devices.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <BLEDevice.h>      // only to start the NimBLE host; scanning calls NimBLE directly (below)
#include <host/ble_gap.h>
#include "mbedtls/sha256.h"
#include "ares_lora_msg.h"

static const uint32_t WINDOW_MS = 15000;   // a device counts if seen in the last 15 s
static const int RSSI_FLOOR_DBM = -70;     // count only devices near the node (roughly 2-5 m indoors; rough)
static const int LEARN_FLOOR_DBM = -85;    // background learning also takes weaker ones, so they cannot drift in later
static const uint32_t LEARN_MS = 30000;    // background learning after boot or a BOOT-button press
static const uint32_t HOP_MS = 250;        // Wi-Fi channel dwell
static const uint8_t CHANNELS[] = {1, 6, 11};
static const int MAX_DEVICES = 64;
static const int MAX_BACKGROUND = 128;     // shortcut: devices beyond this during learning still count; raise if needed

struct Entry { uint32_t hash, last_ms; int8_t rssi; uint8_t type; bool reported; };
static Entry table[MAX_DEVICES];
static int used = 0;
static uint32_t background[MAX_BACKGROUND];  // hashes heard while the scene was empty: ignored until the next learning
static int background_used = 0;
static uint32_t learn_until = 0;
static volatile bool learning_on = false;  // cleared once the window ends, so millis() wrap (24.8 days) cannot re-enter it

static bool learningNow() {
  if (learning_on && (int32_t)(learn_until - millis()) <= 0) learning_on = false;
  return learning_on;
}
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
  uint32_t now = millis();
  bool learning = learningNow();
  if (rssi < (learning ? LEARN_FLOOR_DBM : RSSI_FLOOR_DBM)) return;
  uint32_t h = hashAddress(mac);
  portENTER_CRITICAL(&lock);
  for (int i = 0; i < background_used; i++)
    if (background[i] == h) { portEXIT_CRITICAL(&lock); return; }
  if (learning) {
    if (background_used < MAX_BACKGROUND) background[background_used++] = h;
    portEXIT_CRITICAL(&lock);
    return;
  }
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
// Scans through NimBLE directly. The Arduino BLEScan class keeps its own list of every advertiser; clearing it from
// the loop task while the BLE task was adding to it corrupted memory (fw 0.5 reboots and a freeze on 2026-12-03).
// Here nothing is stored per advertiser: each advert is classified from its raw bytes and hashed straight away.
static uint8_t classify(const uint8_t *ad, uint8_t len) {
  uint8_t type = ARES_DEV_OTHER;
  for (int i = 0; i + 1 < len; ) {                   // AD structures: [length][type][data...]
    uint8_t n = ad[i], t = ad[i + 1];
    if (n == 0 || i + 1 + n > len) break;
    const uint8_t *d = ad + i + 2;
    int dn = n - 1;
    if (t == 0xFF && dn >= 3) {                      // manufacturer data: company (LE16), then kind
      uint16_t company = d[0] | (d[1] << 8);
      if (company == 0x004C && d[2] == 0x12) return ARES_DEV_FIND_MY;  // Apple Find My (also powered-off iPhones)
      if (company == 0x004C && (d[2] == 0x10 || d[2] == 0x0C || d[2] == 0x0F)) type = ARES_DEV_PHONE;
      if (company == 0x0075) type = ARES_DEV_PHONE;  // Samsung (phone or watch)
    } else if (t == 0x16 && dn >= 3 && d[0] == 0xAA && d[1] == 0xFE && (d[2] == 0x40 || d[2] == 0x41)) {
      return ARES_DEV_FIND_MY;                       // Google Find My Device network (service data 0xFEAA)
    } else if (t == 0x19 && dn >= 2 && ((d[0] | (d[1] << 8)) >> 6) == 3 && type == ARES_DEV_OTHER) {
      type = ARES_DEV_WATCH;                         // appearance category "watch"
    }
    i += 1 + n;
  }
  return type;
}

static bool bleScanStart();

static int onGap(struct ble_gap_event *event, void *) {
  if (event->type == BLE_GAP_EVENT_DISC)
    seen(event->disc.addr.val, event->disc.rssi, classify(event->disc.data, event->disc.length_data));
  else if (event->type == BLE_GAP_EVENT_DISC_COMPLETE)
    bleScanStart();  // the scan runs forever, so this means the stack stopped it; start it again
  return 0;
}

static bool bleScanStart() {
  struct ble_gap_disc_params params = {};
  params.itvl = 160;             // 100 ms
  params.window = 80;            // 50% of the radio time, leaves room for Wi-Fi
  params.passive = 1;            // we never send scan requests
  params.filter_duplicates = 0;  // repeats keep devices fresh
  return ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_HS_FOREVER, &params, onGap, nullptr) == 0;
}

// ---------- Wi-Fi probe requests ----------
static void onPacket(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
  if (pkt->rx_ctrl.sig_len < 24 || pkt->payload[0] != 0x40) return;  // probe request
  seen(pkt->payload + 10, pkt->rx_ctrl.rssi, ARES_DEV_OTHER);        // phone or laptop: cannot tell which
}

static uint32_t last_hop = 0;
static uint8_t hop = 0;

bool devicesBegin() {
  esp_fill_random(salt, sizeof(salt));  // new salt every boot: hashes cannot be linked across sessions
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  wifi_promiscuous_filter_t filter = {.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT};
  esp_wifi_set_promiscuous_filter(&filter);
  esp_wifi_set_promiscuous_rx_cb(onPacket);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(CHANNELS[0], WIFI_SECOND_CHAN_NONE);

  devicesLearnBackground();
  BLEDevice::init("");
  return bleScanStart();
}

void devicesLearnBackground() {
  portENTER_CRITICAL(&lock);
  background_used = 0;
  used = 0;
  learn_until = millis() + LEARN_MS;
  learning_on = true;
  portEXIT_CRITICAL(&lock);
}

bool devicesLearning() { return learningNow(); }
int devicesBackgroundCount() { return background_used; }

void devicesLoop() {
  if (millis() - last_hop >= HOP_MS) {
    last_hop = millis();
    hop = (hop + 1) % sizeof(CHANNELS);
    esp_wifi_set_channel(CHANNELS[hop], WIFI_SECOND_CHAN_NONE);
  }
}

DeviceSummary devicesTake() {
  DeviceSummary s = {0, 0, 0, 0};
  portENTER_CRITICAL(&lock);
  uint32_t now = millis();  // read inside the lock: a newer last_ms written meanwhile would wrap now - last_ms
  for (int i = 0; i < used; ) {
    if (now - table[i].last_ms > WINDOW_MS) { table[i] = table[--used]; continue; }  // forget old devices
    if (s.count < 255) s.count++;
    if (!table[i].reported) { table[i].reported = true; if (s.fresh < 255) s.fresh++; }
    s.types |= table[i].type;
    if (s.rssi_max == 0 || table[i].rssi > s.rssi_max) s.rssi_max = table[i].rssi;
    i++;
  }
  portEXIT_CRITICAL(&lock);
  return s;
}
