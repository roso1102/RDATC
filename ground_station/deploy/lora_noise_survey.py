"""Background-noise survey across the 865–867 MHz band with the Pi's SX1262 (receive-only, never transmits).

Stop the receiver first: sudo systemctl stop ares-lora; python3 lora_noise_survey.py; sudo systemctl start ares-lora
For each channel it samples the instantaneous RSSI (GetRssiInst) every ~5 ms and reports the noise floor
(median), how high it peaks (p99, max) and how often it jumps 10 dB above the floor (bursts = interference).
Our own C6 sends at 866.0 MHz for ~83 ms per second, so 866.0 MHz shows ~8% bursts from it.
"""
import statistics
import time

import lgpio
import spidev

RESET, BUSY, TXEN, RXEN = 22, 23, 25, 27
CHANNELS_MHZ = [865.1, 865.4, 865.7, 866.0, 866.3, 866.6, 866.9]
SECONDS_PER_CHANNEL = 6

h = lgpio.gpiochip_open(0)
lgpio.gpio_claim_output(h, RESET, 1)
lgpio.gpio_claim_output(h, TXEN, 0)
lgpio.gpio_claim_output(h, RXEN, 0)
lgpio.gpio_claim_input(h, BUSY)
spi = spidev.SpiDev()
spi.open(0, 0)
spi.max_speed_hz, spi.mode = 2_000_000, 0


def cmd(*data):
    end = time.monotonic() + 0.5
    while lgpio.gpio_read(h, BUSY):
        if time.monotonic() > end:
            raise TimeoutError("SX1262 stayed BUSY")
    return spi.xfer2(list(data))


try:
    lgpio.gpio_write(h, RESET, 0); time.sleep(0.002); lgpio.gpio_write(h, RESET, 1)
    cmd(0x80, 0x00)
    cmd(0x8A, 0x01)
    cmd(0x8B, 0x07, 0x04, 0x01, 0x00)
    cmd(0x98, 0xD7, 0xDB)                               # image calibration for 863-870 MHz (default is 902-928)
    lgpio.gpio_write(h, RXEN, 1)
    print(f"{'MHz':>7} {'floor':>7} {'p99':>7} {'max':>7} {'bursts':>7}   (dBm; bursts = samples >10 dB above floor)")
    for mhz in CHANNELS_MHZ:
        reg = round(mhz * 1e6 * 2**25 / 32e6)
        cmd(0x80, 0x00)
        cmd(0x86, (reg >> 24) & 0xFF, (reg >> 16) & 0xFF, (reg >> 8) & 0xFF, reg & 0xFF)
        cmd(0x82, 0xFF, 0xFF, 0xFF)                     # continuous receive
        time.sleep(0.05)
        samples, end = [], time.monotonic() + SECONDS_PER_CHANNEL
        while time.monotonic() < end:
            samples.append(-cmd(0x15, 0, 0)[2] / 2)
            time.sleep(0.005)
        floor = statistics.median(samples)
        p99 = sorted(samples)[int(0.99 * (len(samples) - 1))]
        bursts = sum(s > floor + 10 for s in samples) / len(samples)
        print(f"{mhz:7.1f} {floor:7.1f} {p99:7.1f} {max(samples):7.1f} {bursts:7.1%}")
finally:
    lgpio.gpio_write(h, RXEN, 0)
    spi.close()
    lgpio.gpiochip_close(h)
