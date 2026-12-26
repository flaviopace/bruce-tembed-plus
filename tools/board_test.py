#!/usr/bin/env python3
"""Smoke test over USB for the T-Embed CC1101 Plus. Receives only, never transmits.

Usage: python tools/board_test.py <serial port>     (needs pyserial)
"""
import re
import sys
import time

import serial

dev = serial.Serial()
dev.port, dev.baudrate, dev.timeout = sys.argv[1], 115200, 0.1
dev.dtr, dev.rts = True, False  # do not reset the board
dev.open()


def read(seconds):
    end, data = time.time() + seconds, b""
    while time.time() < end:
        data += dev.read(4096)
    return data.decode("utf-8", "replace")


def cmd(line, wait=1.0):
    dev.write((line + "\n").encode())
    return read(wait)


def menu():
    out = cmd("options")
    title = re.search(r"Actual Menu: *(.*)", out)
    return (title[1].strip() if title else "?"), re.findall(r"^[ >]?(\d+) - (.*?)\r?$", out, re.M)


def pick(label):
    title, items = menu()
    index = [i for i, name in items if name.strip() == label]
    if not index:
        sys.exit(f"FAIL: '{label}' not in '{title}': {[n for _, n in items]}")
    return cmd("options " + index[-1], 1.8)


def expect_main():
    time.sleep(1.5)
    title = menu()[0]
    print("ok" if title == "Main Menu" else sys.exit(f"FAIL: expected Main Menu, got '{title}'"))


for _ in range(5):
    if menu()[0] == "Main Menu":
        break
    cmd("nav esc")
print(cmd("info"))
for feature in ("Frequency Finder", "Scan/copy"):
    print(feature, end=": ", flush=True)
    pick("RF")
    log = pick(feature) + read(5)
    if re.search("Guru|Backtrace|rst:", log):
        sys.exit("FAIL: crash\n" + log)
    cmd("nav sel", 2)
    pick("Main Menu")
    expect_main()
print("Record RAW", end=": ", flush=True)
pick("RF")
pick("Record RAW")
log = pick("All ranges") + read(5)
if re.search("Guru|Backtrace|rst:", log):
    sys.exit("FAIL: crash\n" + log)
took = re.search(r"whole range in (\d+) ms", log)
if took and int(took[1]) > 3000:
    sys.exit(f"FAIL: the search takes {took[1]} ms, a short press would be missed")
print(took[0] if took else "search time not measured", end=", ", flush=True)
cmd("nav esc", 2)  # cancels the search, or stops a recording that has just started
expect_main()
print(cmd("uptime"))
