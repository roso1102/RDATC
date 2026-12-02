"""ARES LoRa receiver on the Raspberry Pi (SX1262 #2 on SPI0 CE0). Receive-only: never transmits.

Runs with the Pi's system Python (python3-spidev, python3-lgpio), as systemd service `ares-lora`.
Every received packet is handed, raw, to the backend at POST /api/lora/packet, which decodes and
validates it (ares/lora_message.py). The radio settings must match the C6 sender (ares_lora_msg.h):
866.0 MHz, SF7, 125 kHz, coding rate 4/5, 8-symbol preamble, explicit header, CRC on, sync word 0x1424.

    python3 lora_rx.py [--backend http://127.0.0.1:8000] [--once-seconds N]
"""
import argparse
import json
import time
import urllib.error
import urllib.request

import lgpio
import spidev

RESET, BUSY, DIO1, TXEN, RXEN = 22, 23, 24, 25, 27
FREQ_REG = (0x36, 0x20, 0x00, 0x00)        # 866.000 MHz = 866e6 * 2^25 / 32e6
IRQ_RX_DONE, IRQ_HEADER_ERR, IRQ_CRC_ERR = 0x0002, 0x0020, 0x0040


class Sx1262:
    def __init__(self):
        self.h = lgpio.gpiochip_open(0)
        lgpio.gpio_claim_output(self.h, RESET, 1)
        lgpio.gpio_claim_output(self.h, TXEN, 0)   # transmit path is never enabled on the Pi
        lgpio.gpio_claim_output(self.h, RXEN, 0)
        lgpio.gpio_claim_input(self.h, BUSY)
        lgpio.gpio_claim_input(self.h, DIO1)
        self.spi = spidev.SpiDev()
        self.spi.open(0, 0)
        self.spi.max_speed_hz, self.spi.mode = 2_000_000, 0

    def wait_busy(self, timeout=0.5):
        end = time.monotonic() + timeout
        while lgpio.gpio_read(self.h, BUSY):
            if time.monotonic() > end:
                raise TimeoutError("SX1262 stayed BUSY")
            time.sleep(0.0002)

    def cmd(self, *data):
        self.wait_busy()
        return self.spi.xfer2(list(data))

    def start_receiving(self):
        lgpio.gpio_write(self.h, RESET, 0)
        time.sleep(0.002)
        lgpio.gpio_write(self.h, RESET, 1)
        self.wait_busy()
        self.cmd(0x80, 0x00)                                   # standby RC
        self.cmd(0x8A, 0x01)                                   # LoRa
        self.cmd(0x98, 0xD7, 0xDB)                             # image calibration for 863-870 MHz (default is 902-928)
        self.cmd(0x86, *FREQ_REG)
        self.cmd(0x0D, 0x08, 0xAC, 0x96)                       # boosted RX gain (datasheet 9.6)
        self.cmd(0x8F, 0x00, 0x00)                             # RX/TX buffer base 0
        self.cmd(0x8B, 0x07, 0x04, 0x01, 0x00)                 # SF7, BW125, CR4/5, LDRO off
        self.cmd(0x8C, 0x00, 0x08, 0x00, 0xFF, 0x01, 0x00)     # preamble 8, explicit, max len, CRC on, IQ normal
        self.cmd(0x0D, 0x07, 0x40, 0x14, 0x24)                 # private sync word
        mask = IRQ_RX_DONE | IRQ_HEADER_ERR | IRQ_CRC_ERR
        self.cmd(0x08, mask >> 8, mask & 0xFF, mask >> 8, mask & 0xFF, 0, 0, 0, 0)
        self.cmd(0x02, 0xFF, 0xFF)
        lgpio.gpio_write(self.h, RXEN, 1)
        self.cmd(0x82, 0xFF, 0xFF, 0xFF)                       # continuous receive

    def poll(self):
        """One received packet as (payload bytes, crc_ok, rssi_dbm, snr_db), or None."""
        if not lgpio.gpio_read(self.h, DIO1):
            return None
        status = self.cmd(0x12, 0, 0, 0)
        irq = (status[2] << 8) | status[3]
        self.cmd(0x02, 0xFF, 0xFF)
        if not irq & (IRQ_RX_DONE | IRQ_CRC_ERR):
            return None                                        # header error only: nothing to read
        length, start = self.cmd(0x13, 0, 0, 0)[2:4]
        payload = bytes(self.cmd(0x1E, start, 0, *([0] * length))[3:])
        packet = self.cmd(0x14, 0, 0, 0, 0)
        snr = packet[3] - 256 if packet[3] > 127 else packet[3]
        return payload, not irq & IRQ_CRC_ERR, -packet[2] / 2, snr / 4

    def close(self):
        lgpio.gpio_write(self.h, RXEN, 0)
        self.spi.close()
        lgpio.gpiochip_close(self.h)


def forward(backend, payload, crc_ok, rssi, snr):
    body = json.dumps({"hex": payload.hex(), "radio_crc_ok": crc_ok, "rssi_dbm": rssi, "snr_db": snr}).encode()
    request = urllib.request.Request(f"{backend}/api/lora/packet", body, {"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=2) as response:
            return response.status
    except urllib.error.HTTPError as error:  # backend answered: the packet was refused on purpose
        print(f"[lora_rx] backend rejected packet: HTTP {error.code}", flush=True)
        return error.code
    except (urllib.error.URLError, OSError) as error:
        print(f"[lora_rx] backend unreachable: {error}", flush=True)
        return None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--backend", default="http://127.0.0.1:8000")
    parser.add_argument("--once-seconds", type=float, help="listen this long, print what arrives, then exit")
    args = parser.parse_args()
    radio = Sx1262()
    try:
        radio.start_receiving()
        print("[lora_rx] listening on 866.0 MHz SF7/125 kHz", flush=True)
        end = time.monotonic() + args.once_seconds if args.once_seconds else None
        while end is None or time.monotonic() < end:
            result = radio.poll()
            if result is None:
                time.sleep(0.005)
                continue
            payload, crc_ok, rssi, snr = result
            print(f"[lora_rx] {len(payload)} B crc_ok={crc_ok} rssi={rssi} dBm snr={snr} dB", flush=True)
            if not args.once_seconds:
                forward(args.backend, payload, crc_ok, rssi, snr)
    finally:
        radio.close()


if __name__ == "__main__":
    main()
