# ARES wiring v2 (final component set)

Updated 2 December 2026. Replaces `wiring-2026-10-31.png` (shows the removed MLX90614 and old LoRa wiring).

## Components
| Part | Board it connects to | Link to the Pi |
|---|---|---|
| OV7670 camera | ESP32-S3 (vision node) | Wi-Fi (frames) |
| LD2410C 24 GHz radar | ESP32-C6 (sensor hub), UART | LoRa |
| INMP441 MEMS microphone | ESP32-C6, I2S | LoRa |
| NEO-6M GPS (GY-NEO6MV2-style board) | ESP32-C6, UART | LoRa |
| Indiesemic ISC-SX1262-B #1 (868 band) | ESP32-C6, SPI | — (sender) |
| Indiesemic ISC-SX1262-B #2 (868 band) | Raspberry Pi 4, SPI | — (receiver) |
| Raspberry Pi 4 | — | Ground station |

Removed: MLX90614 IR (disconnect completely).

## Connection diagram
```
                       ┌──────────────────────── Wi-Fi (main phone hotspot) ────────────────────────┐
                       │                                                                           ▼
 OV7670 ──16 wires──► ESP32-S3                                                         ┌──────────────────────┐
                                                                                       │   Raspberry Pi 4     │
 LD2410C radar ─UART─┐                                                                 │                      │
 INMP441 mic ───I2S──┼──► ESP32-C6 ──SPI──► SX1262 #1 ~~~ LoRa 865–867 MHz ~~~► SX1262 #2 ──SPI (header)─┘
 NEO-6M GPS ───UART──┘                                                                 └──────────────────────┘
```

## Rules before powering anything
- **Never power an SX1262 without its antenna connected.**
- The SX1262 is **3.3 V only** (2.7–3.6 V); its IO pins are 3.3 V. Never connect it to 5 V.
- It needs **>200 mA peak** at 3.3 V (datasheet 6.4).
- The ISC-SX1262-B is an **SMD-16 stamp-hole module** (17×16 mm). It must be soldered to a breakout/adapter board (or the EVK-ISC-SX1262-B) before jumper wires can be used.
- It is static-sensitive: handle by the edges, ground yourself first.
- OV7670 and INMP441: **3.3 V only**.

## ISC-SX1262-B pins (datasheet V0.1, table 4)
| Pin | Name | Pin | Name |
|---|---|---|---|
| 1 | ANT | 9 | GND |
| 2 | GND | 10 | BUSY |
| 3 | 3.3V | 11 | RXEN |
| 4 | RESET | 12 | SCK |
| 5 | TXEN | 13 | MISO |
| 6 | DIO1 | 14 | MOSI |
| 7 | DIO2 | 15 | NSS |
| 8 | DIO3 | 16 | GND |

TXEN and RXEN control the module's RF switch and **must be driven by the MCU** (TXEN high while sending, RXEN high while receiving). DIO2 and DIO3 are not needed. Whether the module uses a TCXO (DIO3) is not stated; firmware tries the TCXO setting and falls back if it fails.

---

## ESP32-S3 (vision node): camera only
Unchanged from the current firmware (`firmware/ares_node/ares_node.ino`).

| OV7670 | ESP32-S3 | | OV7670 | ESP32-S3 |
|---|---|---|---|---|
| 3V3 | 3V3 (never 5 V) | | D7 | GPIO 16 |
| GND | GND | | D6 | GPIO 17 |
| SIOC / SCL | GPIO 5 | | D5 | GPIO 18 |
| SIOD / SDA | GPIO 4 | | D4 | GPIO 12 ⚠ |
| VSYNC | GPIO 6 | | D3 | GPIO 11 |
| HREF | GPIO 7 | | D2 | GPIO 10 ⚠ |
| PCLK | GPIO 13 | | D1 | GPIO 9 |
| XCLK | GPIO 15 | | D0 | GPIO 8 |
| RESET | 3V3 | | PWDN | GND |

⚠ D2/D4 were stuck low on 31 Oct (corrupted images): re-seat or replace these jumpers. Add 4.7 kΩ pull-ups from SDA and SCL to 3V3 if the module has none.

---

## ESP32-C6 (sensor hub)
Assumes an ESP32-C6-DevKitC-1 (check the board when it is plugged in; PLAN.md step 8.1).
Avoided pins: 8, 9, 15 (boot/strapping; 8 is the RGB LED), 12, 13 (USB), 16, 17 (UART0 bridge), 4 (strapping, kept spare).
Serial console and flashing use the USB port marked "USB" (USB CDC on boot).

### SX1262 #1 → ESP32-C6
| SX1262 pin | ESP32-C6 |
|---|---|
| 3 (3.3V) | 3V3 |
| 2, 9, 16 (GND) | GND |
| 12 SCK | GPIO 6 |
| 14 MOSI | GPIO 7 |
| 13 MISO | GPIO 2 |
| 15 NSS | GPIO 18 |
| 4 RESET | GPIO 19 |
| 10 BUSY | GPIO 20 |
| 6 DIO1 | GPIO 21 |
| 5 TXEN | GPIO 22 |
| 11 RXEN | GPIO 23 |
| 1 ANT | 868 MHz antenna |

### INMP441 microphone → ESP32-C6
| INMP441 | ESP32-C6 |
|---|---|
| VDD | 3V3 (never 5 V) |
| GND | GND |
| L/R | GND (left channel) |
| SCK | GPIO 10 |
| WS | GPIO 11 |
| SD | GPIO 3 |

### LD2410C radar → ESP32-C6 (UART1; factory 256000 baud, **our unit is set to 115200**: the firmware searches the speed at boot)
| LD2410C | ESP32-C6 |
|---|---|
| VCC | 5V |
| GND | GND |
| TX | GPIO 0 (C6 receives) |
| RX | GPIO 5 (C6 sends settings) |
| OUT | Not connected |

### NEO-6M GPS → ESP32-C6 (UART0 remapped, 9600 baud)
| GPS | ESP32-C6 |
|---|---|
| VCC | 5V (the GY-NEO6MV2 board has its own regulator; 3V3 also works) |
| GND | GND |
| TX | GPIO 1 (C6 receives) |
| RX | Not connected (default 1 Hz NMEA is enough) |
| PPS | Not on GY-NEO6MV2 boards (only drives the LED) |

C6 pins used: 0, 1, 2, 3, 5, 6, 7, 10, 11, 18, 19, 20, 21, 22, 23. Spare: 4.

---

## Raspberry Pi 4: SX1262 #2 on the 40-pin header
Physical pin numbers (pin 1 is the corner pin next to the SD-card end, marked by the square pad).

| SX1262 pin | Pi header pin | Pi signal |
|---|---|---|
| 3 (3.3V) | 1 | 3V3 |
| 2, 9, 16 (GND) | 6 | GND |
| 14 MOSI | 19 | GPIO 10 (SPI0 MOSI) |
| 13 MISO | 21 | GPIO 9 (SPI0 MISO) |
| 12 SCK | 23 | GPIO 11 (SPI0 SCLK) |
| 15 NSS | 24 | GPIO 8 (SPI0 CE0) |
| 4 RESET | 15 | GPIO 22 |
| 10 BUSY | 16 | GPIO 23 |
| 6 DIO1 | 18 | GPIO 24 |
| 5 TXEN | 22 | GPIO 25 |
| 11 RXEN | 13 | GPIO 27 |
| 1 ANT | — | 868 MHz antenna |

SPI must be enabled on the Pi (`sudo raspi-config nonint do_spi 0`, then reboot). The Pi mostly receives, so its 3V3 rail is enough; if the module resets during sends, power it from a separate 3.3 V regulator with a common GND.

## Power
- ESP32-S3: USB-C from a power bank (or the laptop while developing).
- ESP32-C6: USB-C from the power bank (or the laptop). Radar and GPS take its 5V pin; SX1262 and mic take its 3V3.
- Raspberry Pi 4: USB-C, 5 V 3 A.
- All GNDs on each board are joined. The S3 and C6 do not need wires between them.

## Bench setup (laptop)
- While developing, plug the ESP32-C6 and ESP32-S3 into the laptop by USB (data cable) for flashing and serial logs.
- The laptop must be on the **main phone hotspot** (2.4 GHz) to reach the Pi (`ssh pi@pi.local`). The Pi falls back to a second hotspot when the main one is off.
