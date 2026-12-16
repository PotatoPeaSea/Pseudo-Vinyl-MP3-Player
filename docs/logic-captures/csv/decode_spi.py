#!/usr/bin/env python3
"""Decode SPI bytes from a raw_capN.csv logic-analyzer capture of the display bus.

usage: python decode_spi.py raw_capN.csv [out.csv]

raw_capN.csv is run-length encoded: one row each time the 16-bit sample word
changes.  Word bits: bit0=SCLK(GPIO19) bit1=MOSI(23) bit2=DC(21) bit3=RST(27)
bit4=CS(22).  SPI mode 0: MOSI is sampled on the rising SCLK edge.  A gap of
more than 60 samples between clocks restarts the current byte.  DC low at the
first bit of a byte marks a command byte.  No dependencies.
"""
import csv, re, sys

src = open(sys.argv[1])
header = src.readline()
rate = int(re.search(r'samplerate_hz=(\d+)', header).group(1))
reader = csv.reader(src)
next(reader)                                   # column names

out, cur, last, prev = [], [], None, 0
for idx, hexword in reader:
    k, word = int(idx), int(hexword, 16)
    if (word & 1) and not (prev & 1):          # SCLK rising edge
        if last is not None and k - last > 60:
            cur = []
        cur.append((k, (word >> 1) & 1, (word >> 2) & 1))
        last = k
        if len(cur) == 8:
            val = 0
            for _, bit, _ in cur:
                val = (val << 1) | bit
            out.append((cur[0][0] / rate * 1e9, 'cmd' if cur[0][2] == 0 else 'data', val))
            cur = []
    prev = word

dest = sys.argv[2] if len(sys.argv) > 2 else None
f = open(dest, 'w', newline='') if dest else sys.stdout
w = csv.writer(f)
w.writerow(['time_ns', 'dc', 'byte_hex'])
for t, kind, val in out:
    w.writerow([round(t), kind, '%02X' % val])
if dest:
    f.close()
print(len(out), 'bytes decoded', file=sys.stderr)
