// ARES sensor hub (ESP32-C6): reads radar, GPS and mic, sends one 38-byte LoRa message per second to the Pi.
// Boot checks first (LoRa wiring, golden message, radar serial speed), then the live loop.
// Radio: 866.0 MHz, SF7, 125 kHz, CR 4/5, preamble 8, explicit header, CRC on, sync 0x1424 — must match
// ground_station/deploy/lora_rx.py. Power about +14 dBm (25 mW; India 865–867 MHz limit is 1 W ERP).
// Pins: docs/hardware/wiring-v2.md. Console: USB CDC ("USB" port); UART0 is used by the GPS.
#include <Arduino.h>
#include <SPI.h>
#include <ESP_I2S.h>
#include <math.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include "ares_lora_msg.h"
#include "mic_events.h"
#include "devices.h"

#define HUB_FIRMWARE "ares-hub-0.7.1"
#define NODE_ID      1
#define TX_POWER_DBM 14  // set by the PA config in loraConfigure()
#define SEND_EVERY_MS 1000

// SX1262 #1
#define LORA_SCK   6
#define LORA_MOSI  7
#define LORA_MISO  2
#define LORA_NSS   18
#define LORA_RESET 19
#define LORA_BUSY  20
#define LORA_DIO1  21
#define LORA_TXEN  22
#define LORA_RXEN  23
// INMP441
#define MIC_SCK 10
#define MIC_WS  11
#define MIC_SD  3
// LD2410C on UART1, NEO-6M on UART0 (receive only)
#define RADAR_RX 0
#define RADAR_TX 5
#define GPS_RX   1
#define BOOT_BUTTON 9  // C6 board's BOOT button: press = learn background devices again (scene must be empty)

I2SClass i2s;
static bool mic_ok = false, lora_ok = false;

// ---------- SX1262 ----------
static bool loraWaitBusy(uint32_t ms) {
  uint32_t start = millis();
  while (digitalRead(LORA_BUSY)) {
    if (millis() - start > ms) return false;
    delayMicroseconds(100);
  }
  return true;
}

static void loraXfer(const uint8_t *tx, uint8_t *rx, size_t n) {
  loraWaitBusy(100);
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_NSS, LOW);
  for (size_t i = 0; i < n; i++) {
    uint8_t b = SPI.transfer(tx[i]);
    if (rx) rx[i] = b;
  }
  digitalWrite(LORA_NSS, HIGH);
  SPI.endTransaction();
}

static void loraCmd(std::initializer_list<uint8_t> bytes, uint8_t *rx = nullptr) {
  uint8_t tx[16];
  size_t n = 0;
  for (uint8_t b : bytes) tx[n++] = b;
  loraXfer(tx, rx, n);
}

static uint16_t loraIrq() {
  uint8_t rx[4];
  loraCmd({0x12, 0, 0, 0}, rx);
  return (rx[2] << 8) | rx[3];
}

// Boot check: same four wiring checks as the Pi's sx1262_check.py (receive only).
static bool checkLora() {
  pinMode(LORA_NSS, OUTPUT);   digitalWrite(LORA_NSS, HIGH);
  pinMode(LORA_RESET, OUTPUT); digitalWrite(LORA_RESET, HIGH);
  pinMode(LORA_TXEN, OUTPUT);  digitalWrite(LORA_TXEN, LOW);
  pinMode(LORA_RXEN, OUTPUT);  digitalWrite(LORA_RXEN, LOW);
  pinMode(LORA_BUSY, INPUT);
  pinMode(LORA_DIO1, INPUT);
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_NSS);

  digitalWrite(LORA_RESET, LOW);
  delay(2);
  int busy_in_reset = digitalRead(LORA_BUSY);
  digitalWrite(LORA_RESET, HIGH);
  bool released = loraWaitBusy(200);
  uint8_t rx[6];
  loraCmd({0x1D, 0x07, 0x40, 0x00, 0x00, 0x00}, rx);
  bool read_ok = rx[4] == 0x14 && rx[5] == 0x24;
  loraCmd({0x0D, 0x07, 0x40, 0x34, 0x44});
  loraCmd({0x1D, 0x07, 0x40, 0x00, 0x00, 0x00}, rx);
  bool write_ok = rx[4] == 0x34 && rx[5] == 0x44;
  loraCmd({0x0D, 0x07, 0x40, 0x14, 0x24});
  bool ok = busy_in_reset == 1 && released && read_ok && write_ok;
  Serial.printf("[%s] LoRa module wiring (reset/busy, SPI read, SPI write)\n", ok ? "PASS" : "FAIL");
  return ok;
}

static void loraConfigure() {
  loraCmd({0x80, 0x00});                                   // standby RC
  loraCmd({0x8A, 0x01});                                   // LoRa
  loraCmd({0x98, 0xD7, 0xDB});                             // image calibration for 863-870 MHz (default is 902-928)
  loraCmd({0x86, 0x36, 0x20, 0x00, 0x00});                 // 866.000 MHz
  loraCmd({0x8F, 0x00, 0x00});                             // buffer base 0
  loraCmd({0x8B, 0x07, 0x04, 0x01, 0x00});                 // SF7, BW125, CR4/5, LDRO off
  loraCmd({0x8C, 0x00, 0x08, 0x00, sizeof(AresLoraMsg), 0x01, 0x00});  // preamble 8, explicit, 38 B, CRC on
  loraCmd({0x0D, 0x07, 0x40, 0x14, 0x24});                 // private sync word
  // Datasheet table 13-21: optimal PA setting for +14 dBm (duty 0x02, hpMax 0x02, power 22). Throttling the
  // +22 dBm setting down to low power is not a clean operating point.
  loraCmd({0x95, 0x02, 0x02, 0x00, 0x01});
  loraCmd({0x8E, 0x16, 0x04});                             // power code 22 -> about +14 dBm, 200 us ramp
  // Datasheet errata 15.2: TX clamp, better tolerance of antenna mismatch (read 0x08D8, OR 0x1E, write back).
  uint8_t clamp[5];
  loraCmd({0x1D, 0x08, 0xD8, 0x00, 0x00}, clamp);
  loraCmd({0x0D, 0x08, 0xD8, (uint8_t)(clamp[4] | 0x1E)});
  loraCmd({0x08, 0x02, 0x01, 0x02, 0x01, 0, 0, 0, 0});     // TxDone + Timeout -> DIO1
}

// Sends one message; returns time on air in ms, or 0 on failure.
static uint32_t loraSend(const AresLoraMsg &m) {
  const uint8_t *bytes = (const uint8_t *)&m;
  uint8_t tx[2 + sizeof(AresLoraMsg)] = {0x0E, 0x00};     // WriteBuffer at offset 0
  memcpy(tx + 2, bytes, sizeof(AresLoraMsg));
  loraXfer(tx, nullptr, sizeof(tx));
  loraCmd({0x02, 0xFF, 0xFF});                             // clear IRQs
  digitalWrite(LORA_RXEN, LOW);
  digitalWrite(LORA_TXEN, HIGH);
  uint32_t start = millis();
  loraCmd({0x83, 0x00, 0x00, 0x00});                       // transmit, no timeout
  while (!digitalRead(LORA_DIO1) && millis() - start < 500) delay(1);
  uint32_t took = millis() - start;
  uint16_t irq = loraIrq();
  digitalWrite(LORA_TXEN, LOW);
  loraCmd({0x02, 0xFF, 0xFF});
  return (irq & 0x0001) ? took : 0;
}

// ---------- Radar (LD2410C report frames: F4 F3 F2 F1 len(2) type 0xAA ... F8 F7 F6 F5) ----------
static uint32_t radar_baud = 256000;  // factory default; this unit was found at 115200
struct { uint8_t state, moving_energy, still_energy; uint16_t moving_cm, still_cm; uint32_t at_ms; } radar = {};
static uint8_t rbuf[64];
struct { uint8_t moving[9], still[9], gates_moving, gates_still; uint32_t at_ms; } eng = {};
static size_t rlen = 0;

static bool radarByte(uint8_t b) {
  if (rlen < sizeof(rbuf)) rbuf[rlen++] = b;
  if (rlen >= 4 && rbuf[rlen - 4] == 0xF4 && rbuf[rlen - 3] == 0xF3 && rbuf[rlen - 2] == 0xF2 && rbuf[rlen - 1] == 0xF1) {
    rlen = 4; rbuf[0] = 0xF4; rbuf[1] = 0xF3; rbuf[2] = 0xF2; rbuf[3] = 0xF1;
  } else if (rlen >= 8 && rbuf[rlen - 4] == 0xF8 && rbuf[rlen - 3] == 0xF7 && rbuf[rlen - 2] == 0xF6 && rbuf[rlen - 1] == 0xF5) {
    bool report = rbuf[0] == 0xF4 && rlen >= 17 && rbuf[7] == 0xAA;
    if (report) {
      radar.state = rbuf[8];
      radar.moving_cm = rbuf[9] | (rbuf[10] << 8);
      radar.moving_energy = rbuf[11];
      radar.still_cm = rbuf[12] | (rbuf[13] << 8);
      radar.still_energy = rbuf[14];
      radar.at_ms = millis();
      if (rbuf[6] == 0x01 && rlen >= 21) {  // engineering-mode frame: per-gate energies follow
        uint8_t nm = min<uint8_t>(rbuf[17], 8), ns = min<uint8_t>(rbuf[18], 8);
        for (int g = 0; g <= nm && 19 + g < (int)rlen; g++) eng.moving[g] = rbuf[19 + g];
        for (int g = 0; g <= ns && 20 + nm + g < (int)rlen; g++) eng.still[g] = rbuf[20 + nm + g];
        eng.gates_moving = nm; eng.gates_still = ns; eng.at_ms = millis();
      }
    }
    rlen = 0;
    return report;
  } else if (rlen >= sizeof(rbuf)) {
    rlen = 0;
  }
  return false;
}

// ---------- Radar configuration (LD2410 command frames FD FC FB FA ... 04 03 02 01). Read-only use. ----------
static int radarCommand(uint16_t cmd, const uint8_t *data, uint16_t len, uint8_t *ack, int ack_max) {
  uint8_t head[] = {0xFD, 0xFC, 0xFB, 0xFA, (uint8_t)(len + 2), (uint8_t)((len + 2) >> 8), (uint8_t)cmd, (uint8_t)(cmd >> 8)};
  const uint8_t tail[] = {0x04, 0x03, 0x02, 0x01};
  while (Serial1.available()) Serial1.read();
  Serial1.write(head, sizeof(head));
  if (len) Serial1.write(data, len);
  Serial1.write(tail, sizeof(tail));
  uint8_t win[4] = {0};
  uint32_t start = millis();
  while (millis() - start < 600) {  // find the ack header, then read its length-prefixed body
    if (!Serial1.available()) { delay(1); continue; }
    win[0] = win[1]; win[1] = win[2]; win[2] = win[3]; win[3] = Serial1.read();
    if (win[0] != 0xFD || win[1] != 0xFC || win[2] != 0xFB || win[3] != 0xFA) continue;
    uint8_t l[2]; if (Serial1.readBytes(l, 2) != 2) return -1;
    int body = l[0] | (l[1] << 8), got = 0;
    while (got < body && got < ack_max && millis() - start < 600) if (Serial1.available()) ack[got++] = Serial1.read();
    uint16_t ack_cmd = ack[0] | (ack[1] << 8);
    if (ack_cmd != (cmd | 0x0100)) continue;  // not our ack
    return got;
  }
  return -1;
}

static bool radarConfigMode(bool on) {
  uint8_t ack[16], enable[] = {0x01, 0x00};
  int n = on ? radarCommand(0x00FF, enable, 2, ack, sizeof(ack)) : radarCommand(0x00FE, nullptr, 0, ack, sizeof(ack));
  return n >= 4 && ack[2] == 0 && ack[3] == 0;
}

static void radarPrintConfig() {
  if (!radarConfigMode(true)) { Serial.println("[RADAR CFG] could not enter configuration mode"); return; }
  uint8_t ack[64];
  int n = radarCommand(0x00A0, nullptr, 0, ack, sizeof(ack));
  if (n >= 12)
    Serial.printf("[RADAR CFG] firmware V%u.%02u.%02X%02X%02X%02X\n", ack[7], ack[6], ack[11], ack[10], ack[9], ack[8]);
  n = radarCommand(0x0061, nullptr, 0, ack, sizeof(ack));
  if (n >= 8 && ack[4] == 0xAA) {
    uint8_t gates = ack[5];
    Serial.printf("[RADAR CFG] max gate %u, max moving gate %u, max still gate %u (gate = 0.75 m)\n", gates, ack[6], ack[7]);
    Serial.print("[RADAR CFG] moving sensitivity g0..g8:");
    for (int g = 0; g <= gates; g++) Serial.printf(" %u", ack[8 + g]);
    Serial.print("\n[RADAR CFG] still sensitivity  g0..g8:");
    for (int g = 0; g <= gates; g++) Serial.printf(" %u", ack[9 + gates + g]);
    Serial.printf("\n[RADAR CFG] no-one duration %u s\n", ack[10 + 2 * gates] | (ack[11 + 2 * gates] << 8));
  } else {
    Serial.printf("[RADAR CFG] parameter read failed (%d bytes)\n", n);
  }
  radarConfigMode(false);
}

// Writes (console only, stored in the radar): 0x0060 max gates + no-one duration, 0x0064 one gate's thresholds.
// Both take three (u16 word id, u32 value) pairs.
static bool radarWrite3(uint16_t cmd, uint32_t v0, uint32_t v1, uint32_t v2) {
  uint8_t data[18], ack[16];
  const uint32_t v[3] = {v0, v1, v2};
  for (int i = 0; i < 3; i++) {
    data[i * 6] = i; data[i * 6 + 1] = 0;
    for (int b = 0; b < 4; b++) data[i * 6 + 2 + b] = v[i] >> (8 * b);
  }
  if (!radarConfigMode(true)) return false;
  int n = radarCommand(cmd, data, sizeof(data), ack, sizeof(ack));
  radarConfigMode(false);
  return n >= 4 && ack[2] == 0 && ack[3] == 0;
}

static bool radarSetMaxGates(uint8_t moving, uint8_t still, uint16_t no_one_s) {
  return moving <= 8 && still <= 8 && radarWrite3(0x0060, moving, still, no_one_s);
}

static bool radarSetGate(uint8_t gate, uint8_t moving, uint8_t still) {
  return gate <= 8 && moving <= 100 && still <= 100 && radarWrite3(0x0064, gate, moving, still);
}

// Empty-room survey: engineering mode for `ms`, per-gate max and mean energy. Nobody may be in range.
static void radarSurvey(uint32_t ms) {
  uint8_t ack[16];
  if (!radarConfigMode(true) || radarCommand(0x0062, nullptr, 0, ack, sizeof(ack)) < 4 || !radarConfigMode(false)) {
    Serial.println("[RADAR SURVEY] could not enable engineering mode"); return;
  }
  uint32_t sum_m[9] = {0}, sum_s[9] = {0}, frames = 0, start = millis(), last = 0;
  uint8_t max_m[9] = {0}, max_s[9] = {0};
  while (millis() - start < ms) {
    while (Serial1.available()) radarByte(Serial1.read());
    if (eng.at_ms && eng.at_ms != last) {
      last = eng.at_ms; frames++;
      for (int g = 0; g < 9; g++) {
        sum_m[g] += eng.moving[g]; sum_s[g] += eng.still[g];
        max_m[g] = max(max_m[g], eng.moving[g]); max_s[g] = max(max_s[g], eng.still[g]);
      }
    }
    esp_task_wdt_reset();  // the survey blocks the loop for 20 s, longer than the watchdog
    delay(2);
  }
  radarConfigMode(true); radarCommand(0x0063, nullptr, 0, ack, sizeof(ack)); radarConfigMode(false);
  Serial.printf("[RADAR SURVEY] %lu engineering frames in %lu s\n", (unsigned long)frames, (unsigned long)(ms / 1000));
  Serial.print("[RADAR SURVEY] moving max  g0..g8:"); for (int g = 0; g < 9; g++) Serial.printf(" %u", max_m[g]);
  Serial.print("\n[RADAR SURVEY] moving mean g0..g8:"); for (int g = 0; g < 9; g++) Serial.printf(" %lu", (unsigned long)(frames ? sum_m[g] / frames : 0));
  Serial.print("\n[RADAR SURVEY] still max   g0..g8:"); for (int g = 0; g < 9; g++) Serial.printf(" %u", max_s[g]);
  Serial.print("\n[RADAR SURVEY] still mean  g0..g8:"); for (int g = 0; g < 9; g++) Serial.printf(" %lu", (unsigned long)(frames ? sum_s[g] / frames : 0));
  Serial.println();
}

static void findRadarBaud() {
  const uint32_t bauds[] = {256000, 115200, 57600, 230400, 460800, 38400, 19200, 9600};
  for (uint32_t baud : bauds) {
    Serial1.updateBaudRate(baud);
    delay(50);
    while (Serial1.available()) Serial1.read();
    uint32_t frames = 0, start = millis();
    rlen = 0;
    while (millis() - start < 1200) {
      while (Serial1.available()) frames += radarByte(Serial1.read());
      delay(2);
    }
    if (frames >= 3) {
      radar_baud = baud;
      Serial.printf("[PASS] Radar found at %lu baud (%lu reports in 1.2 s)\n", (unsigned long)baud, (unsigned long)frames);
      return;
    }
  }
  Serial1.updateBaudRate(radar_baud);
  Serial.println("[FAIL] Radar: no reports at any speed (check TX wire and 5 V)");
}

// ---------- GPS (NMEA GGA + RMC, checksum-checked) ----------
struct { uint8_t quality, sats; int32_t lat_e7, lon_e7; uint32_t unix_time, at_ms; } gps = {};
static char gline[100];
static size_t glen = 0;

static int32_t nmeaToE7(const char *value, const char *hemisphere) {  // ddmm.mmmm -> degrees x 1e7
  double raw = atof(value);
  int deg = (int)(raw / 100);
  double e7 = (deg + (raw - deg * 100) / 60.0) * 1e7;
  return (int32_t)lround((*hemisphere == 'S' || *hemisphere == 'W') ? -e7 : e7);
}

static uint32_t unixFrom(int d, int mo, int y, int h, int mi, int s) {  // days-from-civil
  y -= mo <= 2;
  int era = y / 400, yoe = y - era * 400;
  int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long days = era * 146097L + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
  return (uint32_t)(days * 86400 + h * 3600 + mi * 60 + s);
}

static void gpsSentence(char *s) {
  char *star = strchr(s, '*');
  if (!star || s[0] != '$') return;
  uint8_t sum = 0;
  for (char *p = s + 1; p < star; p++) sum ^= (uint8_t)*p;
  if (strtol(star + 1, nullptr, 16) != sum) return;   // corrupted sentence
  *star = 0;
  char *f[20];
  int n = 0;
  for (char *p = s; p && n < 20; ) { f[n++] = p; p = strchr(p, ','); if (p) *p++ = 0; }
  if (n > 7 && strcmp(f[0] + 3, "GGA") == 0) {
    gps.quality = atoi(f[6]);
    gps.sats = atoi(f[7]);
    if (gps.quality > 0 && *f[2] && *f[4]) {
      gps.lat_e7 = nmeaToE7(f[2], f[3]);
      gps.lon_e7 = nmeaToE7(f[4], f[5]);
      gps.at_ms = millis();
    }
  } else if (n > 9 && strcmp(f[0] + 3, "RMC") == 0 && *f[2] == 'A' && strlen(f[1]) >= 6 && strlen(f[9]) == 6) {
    int hh = (f[1][0] - '0') * 10 + f[1][1] - '0', mm = (f[1][2] - '0') * 10 + f[1][3] - '0', ss = (f[1][4] - '0') * 10 + f[1][5] - '0';
    int dd = (f[9][0] - '0') * 10 + f[9][1] - '0', mo = (f[9][2] - '0') * 10 + f[9][3] - '0', yy = (f[9][4] - '0') * 10 + f[9][5] - '0';
    gps.unix_time = unixFrom(dd, mo, 2000 + yy, hh, mm, ss);
  }
}

static void gpsByte(char c) {
  if (c == '$') glen = 0;
  if (c == '\r' || c == '\n') {
    if (glen) { gline[glen] = 0; gpsSentence(gline); }
    glen = 0;
  } else if (glen < sizeof(gline) - 1) {
    gline[glen++] = c;
  }
}

// ---------- Microphone ----------
static void micRead() {
  static int32_t samples[256];  // 16 ms at 16 kHz
  size_t got = i2s.readBytes((char *)samples, sizeof(samples)) / sizeof(int32_t);
  micEventsFeed(samples, got);
}

// ---------- Main ----------
static uint16_t seq = 0;
static uint32_t last_send = 0, sent_ok = 0, sent_fail = 0;
static bool last_presence = false;
// errors byte: low 4 bits = why the C6 last restarted (esp_reset_reason_t: 1 power-on, 3 software, 4 crash,
// 5/6/7 watchdog, 9 brownout, ...); 0x10 = BLE scan did not start; 0x20 = learning background devices (count is 0).
// Decoded in ground_station/ares/lora_message.py.
static uint8_t boot_errors = 0;
static const uint32_t MIN_GAP_MS = 300;  // events may send early, but never closer than this (83 ms on air)

void setup() {
  Serial.begin(115200);
  delay(2000);  // give the USB console time to attach
  Serial.printf("\n=== %s (node %d) ===\n", HUB_FIRMWARE, NODE_ID);
  boot_errors = (uint8_t)esp_reset_reason() & 0x0F;
  Serial.printf("Last restart reason: %u (1 power-on, 3 software, 4 crash, 5-7 watchdog, 9 brownout)\n", boot_errors);
  Serial.printf("[%s] LoRa message v1 self-test (38-byte golden message)\n", aresLoraGoldenOk() ? "PASS" : "FAIL");
  lora_ok = checkLora();
  if (lora_ok) loraConfigure();
  Serial0.begin(9600, SERIAL_8N1, GPS_RX, -1);
  Serial1.begin(radar_baud, SERIAL_8N1, RADAR_RX, RADAR_TX);
  findRadarBaud();
  i2s.setPins(MIC_SCK, MIC_WS, -1, MIC_SD);
  mic_ok = i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  Serial.printf("[%s] Mic I2S started\n", mic_ok ? "PASS" : "FAIL");
  pinMode(BOOT_BUTTON, INPUT_PULLUP);
  bool ble_ok = devicesBegin();  // also starts 30 s of background learning
  if (!ble_ok) boot_errors |= 0x10;
  Serial.printf("[%s] Device scan started (BLE passive + Wi-Fi probes on ch 1/6/11, hashed)\n", ble_ok ? "PASS" : "FAIL");
  // Watchdog on the loop: if it stops for 5 s the C6 restarts (reason 6) instead of freezing until someone presses RST.
  enableLoopWDT();
  Serial.printf("Sending every %d ms (sooner on events) at 866.0 MHz SF7, %d dBm; loop watchdog on\n", SEND_EVERY_MS, TX_POWER_DBM);
}

void loop() {
  // USB console: p = print radar config, s = 20 s empty-room survey, b = learn background devices,
  // g<moving>,<still>,<no-one s> = max gates, t<gate>,<moving>,<still> = one gate's thresholds (lower = more sensitive)
  if (Serial.available()) {
    char c = Serial.read();
    if (c == 'p') radarPrintConfig();
    if (c == 's') radarSurvey(20000);
    if (c == 'g' || c == 't') {
      int a = Serial.parseInt(), b = Serial.parseInt(), d = Serial.parseInt();
      bool ok = c == 'g' ? radarSetMaxGates(a, b, d) : radarSetGate(a, b, d);
      Serial.printf("[RADAR SET] %c %d %d %d: %s\n", c, a, b, d, ok ? "ok" : "FAILED");
      radarPrintConfig();
    }
    if (c == 'b') devicesLearnBackground();
  }
  static bool button_was_up = true;
  bool button_up = digitalRead(BOOT_BUTTON);
  if (button_was_up && !button_up) {
    devicesLearnBackground();
    Serial.println("[DEVICES] BOOT pressed: learning background devices for 30 s, keep the scene empty");
  }
  button_was_up = button_up;
  static bool was_learning = true;
  if (was_learning && !devicesLearning())
    Serial.printf("[DEVICES] background learned: %d devices will be ignored\n", devicesBackgroundCount());
  was_learning = devicesLearning();
  while (Serial0.available()) gpsByte(Serial0.read());
  while (Serial1.available()) radarByte(Serial1.read());
  if (mic_ok) micRead();
  devicesLoop();

  uint32_t now = millis();
  bool radar_fresh = radar.at_ms && now - radar.at_ms < 1000;
  bool presence = radar_fresh && radar.state != 0;
  bool event = presence != last_presence || micEventsPending();
  uint32_t since = now - last_send;
  if (since < SEND_EVERY_MS && !(event && since >= MIN_GAP_MS)) return;
  last_send = now;
  last_presence = presence;

  bool gps_fix = gps.quality > 0 && now - gps.at_ms < 3000;
  float level = micEventsLevelDb();  // read before take(): take() starts a new interval
  MicEvents mic = micEventsTake();
  DeviceSummary dev = devicesTake();
  AresLoraMsg m;
  memset(&m, 0, sizeof(m));
  m.node_id = NODE_ID;
  m.seq = ++seq;
  m.flags = (event ? ARES_FLAG_EVENT : 0) | (gps_fix ? ARES_FLAG_GPS_FIX : 0) | (radar_fresh ? ARES_FLAG_RADAR_OK : 0) |
            (mic_ok ? ARES_FLAG_MIC_OK : 0) | ARES_FLAG_DEVICES_OK;
  m.gps_time = gps.unix_time;
  if (gps_fix) { m.lat_e7 = gps.lat_e7; m.lon_e7 = gps.lon_e7; }
  m.fix_quality = gps.quality;
  m.satellites = gps.sats;
  if (radar_fresh) {
    m.radar_state = radar.state;
    m.moving_cm = radar.moving_cm; m.moving_energy = radar.moving_energy;
    m.still_cm = radar.still_cm;   m.still_energy = radar.still_energy;
  }
  m.mic_dbfs = (int8_t)fmax(-127, fmin(0, lroundf(level)));
  m.mic_events = (mic.voice ? ARES_MIC_VOICE : 0) | (mic.knock ? ARES_MIC_KNOCK : 0);
  m.devices = dev.count;
  m.devices_new = dev.fresh;
  m.device_types = dev.types;
  m.device_rssi_max = dev.rssi_max;
  m.errors = boot_errors | (devicesLearning() ? 0x20 : 0);
  aresLoraFinish(&m);

  uint32_t airtime = lora_ok ? loraSend(m) : 0;
  airtime ? sent_ok++ : sent_fail++;
  Serial.printf("[TX] seq %u%s %s (%lu ms) | radar %s st %u %u/%u cm | mic %d dBFS (floor %.0f)%s%s | dev %u (+%u, types 0x%02X, %d dBm) | GPS q%u %u sats | ok %lu fail %lu\n",
                m.seq, event ? " EVENT" : "", airtime ? "sent" : "FAILED", (unsigned long)airtime,
                radar_fresh ? "ok" : "stale", m.radar_state, m.moving_cm, m.still_cm, m.mic_dbfs, mic.floor_db,
                mic.voice ? " VOICE" : "", mic.knock ? " KNOCK" : "", m.devices, m.devices_new, m.device_types,
                m.device_rssi_max, m.fix_quality, m.satellites, (unsigned long)sent_ok, (unsigned long)sent_fail);
}
