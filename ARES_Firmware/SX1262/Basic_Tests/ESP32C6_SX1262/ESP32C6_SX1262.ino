#include <SPI.h>
#include <RadioLib.h>

// Safe ESP32-C6 SPI & Control Pins
#define LORA_SCK    6
#define LORA_MISO   2
#define LORA_MOSI   7
#define LORA_NSS   18
#define LORA_RST   19
#define LORA_DIO1  20
#define LORA_BUSY  21

// Use the default hardware SPI object on ESP32-C6
SX1262 radio = new Module(LORA_NSS, LORA_DIO1, LORA_RST, LORA_BUSY, SPI);

volatile bool rxFlag = false;
int packetCounter = 0;

IRAM_ATTR void onPacketReceived() {
  rxFlag = true;
}

void setup() {
  Serial.begin(115200);
  delay(2000); // Wait for ESP32-S3 USB CDC Serial to enumerate

  Serial.println("\n=== SX1262 Hardware Self-Test ===");

  // 1. Start SPI
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_NSS);

  // 2. Configure oscillator type BEFORE begin()
  // Use VoltageNone for passive 32 MHz XTAL modules (e.g., ISC-SX1262-B).
  // Change to RadioLibTCXOVoltage_t::Voltage1V8 (or Voltage1V6) if your module has a TCXO.
  radio.tcxoVoltage = RadioLibTCXOVoltage_t::VoltageNone;

  // 3. Configure LoRa parameters for India IN865-867 MHz band
  ConfigLoRa_t config;
  config.frequency       = RADIOLIB_UNIT_MEGA(866);  // 866.0 MHz
  config.bandwidth       = RADIOLIB_UNIT_KILO(125);  // 125 kHz
  config.spreadingFactor = 9;
  config.codingRate      = 7;

  // 4. Test SPI Communication & Chip Initialization
  Serial.print("[1/2] Initializing SX1262 over SPI... ");
  int state = radio.begin(config);

  if (state == RADIOLIB_ERR_NONE) {
    Serial.println("PASS");
  } else {
    Serial.printf("FAIL (Error code: %d)\n", state);
    while (true) delay(1000);
  }

  // Low TX power (+10 dBm) for safe bench testing & DIO2 RF switch control
  radio.setOutputPower(10);
  radio.setDio2AsRfSwitch(true);

  // 5. Test RF Front-End by Reading Ambient Noise Floor in RX Mode
  Serial.print("[2/2] Checking RF front-end (RX noise floor)... ");
  radio.setIrqAction(onPacketReceived);
  state = radio.startReceive();
  delay(50);

  if (state == RADIOLIB_ERR_NONE) {
    float rssi = radio.getRSSI(false); // Instantaneous ambient RSSI
    Serial.printf("PASS (Ambient RSSI: %.1f dBm)\n", rssi);
  } else {
    Serial.printf("FAIL (startReceive error: %d)\n", state);
  }

  Serial.println("=================================");
  Serial.println("Listening for packets. Type 't' + Enter to send a test ping.\n");
}

void loop() {
  // Check for incoming LoRa packet (verifies DIO1 interrupt wiring)
  if (rxFlag) {
    rxFlag = false;
    String msg;
    int state = radio.readData(msg);

    if (state == RADIOLIB_ERR_NONE) {
      Serial.printf("[RX] \"%s\" | RSSI: %.1f dBm | SNR: %.1f dB\n",
                    msg.c_str(), radio.getRSSI(), radio.getSNR());
    } else if (state == RADIOLIB_ERR_CRC_MISMATCH) {
      Serial.println("[RX] Packet received with CRC error (check antenna/frequency).");
    } else {
      Serial.printf("[RX] Read failed, code: %d\n", state);
    }

    radio.startReceive();
  }

  // Manual TX trigger via Serial Monitor
  if (Serial.available()) {
    char cmd = Serial.read();
    if (cmd == 't' || cmd == 'T') {
      String payload = "ARES_PING_" + String(++packetCounter);
      Serial.printf("[TX] Sending \"%s\"... ", payload.c_str());

      int state = radio.transmit(payload);
      if (state == RADIOLIB_ERR_NONE) {
        Serial.println("OK");
      } else {
        Serial.printf("FAIL (Error code: %d)\n", state);
      }

      // Return to RX mode
      rxFlag = false;
      radio.startReceive();
    }
  }
}