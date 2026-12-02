"""SX1262 wiring check on the Pi (receive-only; never transmits). Run with the system Python: python3 sx1262_check.py

Pins (BCM): SPI0 CE0 (GPIO8) NSS, RESET=22, BUSY=23, DIO1=24, TXEN=25, RXEN=27.
"""
import sys
import time

import lgpio
import spidev

RESET, BUSY, DIO1, TXEN, RXEN = 22, 23, 24, 25, 27
h = lgpio.gpiochip_open(0)
lgpio.gpio_claim_output(h, RESET, 1)
lgpio.gpio_claim_output(h, TXEN, 0)   # transmit path stays off for the whole check
lgpio.gpio_claim_output(h, RXEN, 0)
lgpio.gpio_claim_input(h, BUSY)
lgpio.gpio_claim_input(h, DIO1)
spi = spidev.SpiDev()
spi.open(0, 0)
spi.max_speed_hz, spi.mode = 1_000_000, 0
results = []


def check(name, ok, detail=""):
    results.append(ok)
    print(f"[{'PASS' if ok else 'FAIL'}] {name} {detail}")


def wait_busy(timeout=0.1):
    end = time.monotonic() + timeout
    while lgpio.gpio_read(h, BUSY):
        if time.monotonic() > end:
            return False
        time.sleep(0.0005)
    return True


def cmd(*data):
    wait_busy()
    return spi.xfer2(list(data))


def read_reg(addr, n=1):
    return cmd(0x1D, addr >> 8, addr & 0xFF, 0x00, *([0x00] * n))[4:]


def write_reg(addr, *values):
    cmd(0x0D, addr >> 8, addr & 0xFF, *values)


try:
    # 1. RESET and BUSY: BUSY must be high while in reset and fall after it.
    lgpio.gpio_write(h, RESET, 0)
    time.sleep(0.002)
    busy_in_reset = lgpio.gpio_read(h, BUSY)
    lgpio.gpio_write(h, RESET, 1)
    released = wait_busy(0.2)
    check("RESET + BUSY wires", busy_in_reset == 1 and released,
          f"(BUSY during reset={busy_in_reset}, fell after reset={released})")

    # 2. MISO/SCK/NSS: factory LoRa sync word after reset is 0x14 0x24.
    sync = read_reg(0x0740, 2)
    check("SPI read (MISO, SCK, NSS)", sync == [0x14, 0x24], f"(sync word read {[hex(b) for b in sync]}, expected 0x14 0x24)")

    # 3. MOSI: write a value, read it back, restore.
    write_reg(0x0740, 0x34, 0x44)
    back = read_reg(0x0740, 2)
    write_reg(0x0740, 0x14, 0x24)
    check("SPI write (MOSI)", back == [0x34, 0x44], f"(read back {[hex(b) for b in back]})")

    status = cmd(0xC0, 0x00)[1]
    check("Chip status", (status >> 4) & 0x7 in (2, 3), f"(mode {(status >> 4) & 0x7}: 2 = standby RC, 3 = standby XOSC)")

    # 4. DIO1 + receive path: listen 100 ms at 866 MHz, expect a Timeout interrupt on DIO1. No transmission.
    def rx_timeout_fires():
        cmd(0x8A, 0x01)                                   # LoRa packet type
        cmd(0x86, 0x36, 0x20, 0x00, 0x00)                 # 866.000 MHz
        cmd(0x08, 0x02, 0x00, 0x02, 0x00, 0, 0, 0, 0)     # Timeout IRQ -> DIO1
        cmd(0x02, 0xFF, 0xFF)                             # clear IRQs
        lgpio.gpio_write(h, RXEN, 1)
        dio1_before = lgpio.gpio_read(h, DIO1)
        cmd(0x82, 0x00, 0x19, 0x00)                       # receive, 100 ms timeout
        time.sleep(0.25)
        dio1_after = lgpio.gpio_read(h, DIO1)
        irq = cmd(0x12, 0, 0, 0)
        errors = cmd(0x17, 0, 0, 0)
        lgpio.gpio_write(h, RXEN, 0)
        cmd(0x80, 0x00)                                   # back to standby
        return dio1_before, dio1_after, (irq[2] << 8) | irq[3], (errors[2] << 8) | errors[3]

    before, after, irq, errors = rx_timeout_fires()
    tcxo = False
    if not (after and irq & 0x0200):
        # Some modules run the crystal from a TCXO powered by DIO3; enable it (1.8 V) and retry once.
        cmd(0x97, 0x02, 0x00, 0x01, 0x40)                 # SetDIO3AsTCXOCtrl 1.8 V, 5 ms
        cmd(0x89, 0x7F)                                   # recalibrate
        wait_busy(0.1)
        before, after, irq, errors = rx_timeout_fires()
        tcxo = True
    check("DIO1 + receive path (RX timeout interrupt)", before == 0 and after == 1 and bool(irq & 0x0200),
          f"(DIO1 {before}->{after}, IRQ 0x{irq:04x}, device errors 0x{errors:04x}, TCXO {'needed' if tcxo else 'not needed'})")
    print("TXEN not exercised (check would need a transmission).")
finally:
    lgpio.gpio_write(h, RXEN, 0)
    lgpio.gpio_write(h, TXEN, 0)
    spi.close()
    lgpio.gpiochip_close(h)

print("ALL PASS" if all(results) else "SOME CHECKS FAILED")
sys.exit(0 if all(results) else 1)
