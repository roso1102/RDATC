#include <SPI.h>
#include <RadioLib.h>

// ==========================================================
// SET TO true FOR ESP32-S3 (Starts TX first)
// SET TO false FOR ESP32-C6 (Starts RX first)
// ==========================================================
#define NODE_IS_S3 false

#if NODE_IS_S3
  #define NODE_ID    1
  #define LORA_SCK   12
  #define LORA_MISO  13
  #define LORA_MOSI  11
  #define LORA_NSS   10
  #define LORA_RST    9
  #define LORA_DIO1  14
  #define LORA_BUSY  21
  SPIClass loraSPI(FSPI);
  SX1262 radio = new Module(LORA_NSS, LORA_DIO1, LORA_RST, LORA_BUSY, loraSPI);
#else
  #define NODE_ID    2
  #define LORA_SCK    6
  #define LORA_MISO   2
  #define LORA_MOSI   7
  #define LORA_NSS   18
  #define LORA_RST   19
  #define LORA_DIO1  20
  #define LORA_BUSY  21
  SX1262 radio = new Module(LORA_NSS, LORA_DIO1, LORA_RST, LORA_BUSY, SPI);
#endif

// Realistic 84-byte ARES payload (Header + Raw Sensors + Edge AI Result)
struct __attribute__((packed)) AresTestPacket {
  uint8_t  senderId;          // 1 = S3, 2 = C6
  uint16_t turnNumber;        // Increments every role swap
  uint8_t  pktInTurn;         // 1 to 5 (5 = handoff to other node)
  uint32_t uptimeMs;          // Sender timestamp
  // Simulated raw sensor telemetry
  uint16_t radarDistCm;       // mmWave distance
  uint8_t  radarMoveEnergy;   // mmWave motion energy
  uint8_t  radarStaticEnergy; // mmWave static energy
  float    objectTempC;       // MLX90614 object temp
  float    ambientTempC;      // MLX90614 ambient temp
  uint16_t batteryMv;         // Battery voltage in mV
  // Simulated Edge AI inference output
  float    survivorConf;      // 0.00 - 1.00 confidence score
  uint8_t  alertLevel;        // 0=None, 1=Low, 2=Med, 3=Critical
  uint8_t  featureBytes[57];  // Padding / compressed edge features
};

const uint8_t  PACKETS_PER_TURN = 5;
const uint32_t TX_INTERVAL_MS   = 1000;
const uint32_t RX_FAILSAFE_MS   = 6500; // Auto-recover if packet 5/5 is missed

volatile bool rxFlag = false;
bool isTxTurn        = NODE_IS_S3; // S3 transmits first, C6 listens first
uint16_t currentTurn = 1;
uint8_t txCount      = 0;
uint32_t lastTxMs    = 0;
uint32_t rxTurnStart = 0;

IRAM_ATTR void onPacketReceived() {
  rxFlag = true;
}

void startTxTurn() {
  isTxTurn = true;
  txCount  = 0;
  lastTxMs = millis() - TX_INTERVAL_MS; // Send first packet immediately
  Serial.printf("\n--- [TURN %u] ROLE: TX (Sending %u x %u-byte packets) ---\n",
                currentTurn, PACKETS_PER_TURN, sizeof(AresTestPacket));
}

void startRxTurn() {
  isTxTurn    = false;
  rxFlag      = false;
  rxTurnStart = millis();
  radio.startReceive();
  Serial.printf("\n--- [TURN %u] ROLE: RX (Listening for 5s) ---\n", currentTurn);
}

void setup() {
  Serial.begin(115200);
  delay(2000);

  Serial.printf("\n=== ARES Continuous Alternating Test (%s) ===\n",
                NODE_IS_S3 ? "ESP32-S3" : "ESP32-C6");
  Serial.printf("Payload size: %u bytes\n", sizeof(AresTestPacket));

#if NODE_IS_S3
  loraSPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_NSS);
#else
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_NSS);
#endif

  radio.tcxoVoltage = RadioLibTCXOVoltage_t::VoltageNone;

  ConfigLoRa_t config;
  config.frequency       = RADIOLIB_UNIT_MEGA(866);
  config.bandwidth       = RADIOLIB_UNIT_KILO(125);
  config.spreadingFactor = 9;
  config.codingRate      = 7;

  int state = radio.begin(config);
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("SX1262 init FAILED (code: %d)\n", state);
    while (true) delay(1000);
  }

  radio.setOutputPower(10);
  radio.setDio2AsRfSwitch(true);
  radio.setIrqAction(onPacketReceived);

  if (isTxTurn) {
    startTxTurn();
  } else {
    startRxTurn();
  }
}

void loop() {
  if (isTxTurn) {
    // --- TRANSMIT MODE: 1 packet every 1 second for 5 seconds ---
    if (millis() - lastTxMs >= TX_INTERVAL_MS) {
      lastTxMs = millis();
      txCount++;

      AresTestPacket pkt = {};
      pkt.senderId          = NODE_ID;
      pkt.turnNumber        = currentTurn;
      pkt.pktInTurn         = txCount;
      pkt.uptimeMs          = millis();
      pkt.radarDistCm       = random(50, 450);
      pkt.radarMoveEnergy   = random(10, 100);
      pkt.radarStaticEnergy = random(20, 100);
      pkt.objectTempC       = 36.2 + (random(0, 15) / 10.0);
      pkt.ambientTempC      = 27.5;
      pkt.batteryMv         = 3950;
      pkt.survivorConf      = 0.85 + (random(0, 15) / 100.0);
      pkt.alertLevel        = (pkt.survivorConf > 0.92) ? 3 : 2;
      for (size_t i = 0; i < sizeof(pkt.featureBytes); i++) {
        pkt.featureBytes[i] = (uint8_t)((txCount + i) & 0xFF);
      }

      uint32_t t0 = millis();
      int state = radio.transmit((uint8_t*)&pkt, sizeof(pkt));
      uint32_t airTime = millis() - t0;

      if (state == RADIOLIB_ERR_NONE) {
        Serial.printf("[TX %u/%u] %u B | Airtime: %lu ms | Temp: %.1fC | Conf: %.2f\n",
                      txCount, PACKETS_PER_TURN, sizeof(pkt), airTime,
                      pkt.objectTempC, pkt.survivorConf);
      } else {
        Serial.printf("[TX %u/%u] FAIL (code: %d)\n", txCount, PACKETS_PER_TURN, state);
      }

      // After 5th packet, swap to RX mode
      if (txCount >= PACKETS_PER_TURN) {
        currentTurn++;
        startRxTurn();
      }
    }
  } else {
    // --- RECEIVE MODE: Listen until 5th packet arrives or timeout ---
    if (rxFlag) {
      rxFlag = false;
      AresTestPacket pkt = {};
      int state = radio.readData((uint8_t*)&pkt, sizeof(pkt));

      if (state == RADIOLIB_ERR_NONE) {
        Serial.printf("[RX %u/%u] From Node %u | RSSI: %.1f dBm | SNR: %.1f dB | Dist: %ucm | Conf: %.2f\n",
                      pkt.pktInTurn, PACKETS_PER_TURN, pkt.senderId,
                      radio.getRSSI(), radio.getSNR(),
                      pkt.radarDistCm, pkt.survivorConf);

        // Sync turn number and take over TX after receiving 5/5
        if (pkt.pktInTurn >= PACKETS_PER_TURN) {
          currentTurn = pkt.turnNumber + 1;
          delay(150); // Brief guard time so sender finishes switching to RX
          startTxTurn();
          return;
        }
      } else if (state == RADIOLIB_ERR_CRC_MISMATCH) {
        Serial.println("[RX] CRC mismatch!");
      } else {
        Serial.printf("[RX] Error code: %d\n", state);
      }

      radio.startReceive();
    }

    // Failsafe: if the 5/5 handoff packet was lost, take over TX anyway
    if (millis() - rxTurnStart >= RX_FAILSAFE_MS) {
      Serial.println("[RX] Failsafe timeout reached — taking over TX.");
      currentTurn++;
      startTxTurn();
    }
  }
}