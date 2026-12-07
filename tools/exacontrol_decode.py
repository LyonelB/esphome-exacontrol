#!/usr/bin/env python3
"""Decode Exacontrol radio frames from an rtl_433 capture.

Works with the text output of rtl_433, either:

  * the flex decoder (recommended):
      rtl_433 -f 868.28M -s 1024k -g 20 -R 0 \
              -X "n=exa,m=FSK_PCM,s=26,l=26,r=1000" | tee capture.txt
  * the pulse analyzer (-A), less reliable for weak frames.

Usage:
  python3 exacontrol_decode.py capture.txt [--all]

Each line printed: time, CRC status, raw frame (length byte first), meaning.
"""

import argparse
import datetime as dt
import itertools
import re
import sys

SYNC = "11010011100100011101001110010001"  # D391 D391
BIT_US = 26.3  # one bit at ~38 kBd, used for -A pulse widths

REGISTERS = {
    0x0005: "program?",
    0x000C: "temperatures?",
    0x0023: "override_active",
    0x0024: "setpoint",
    0x0025: "setpoint_until",
    0x0038: "reg_0038",
    0x003A: "room_temperature",
}


def pn9(n):
    state, out = 0x1FF, []
    for _ in range(n):
        out.append(state & 0xFF)
        for _ in range(8):
            bit = ((state >> 5) ^ state) & 1
            state = (state >> 1) | (bit << 8)
    return out


def crc16(data):
    crc = 0xFFFF
    for byte in data:
        for _ in range(8):
            if ((crc >> 15) & 1) ^ ((byte >> 7) & 1):
                crc = ((crc << 1) ^ 0x8005) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
            byte = (byte << 1) & 0xFF
    return crc


def temp(lo, hi):
    v = lo | (hi << 8)
    if v >= 0x8000:
        v -= 0x10000
    return v / 16


def minutes_2009(b):
    m = b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24)
    return (dt.datetime(2009, 1, 1) + dt.timedelta(minutes=m)).strftime("%Y-%m-%d %H:%M")


def bcd(b):
    return (b >> 4) * 10 + (b & 0x0F)


def value_text(reg, v):
    if reg in (0x0024, 0x003A) and len(v) >= 2:
        return f"{temp(v[0], v[1]):.2f} C"
    if reg == 0x0025 and len(v) >= 4:
        return minutes_2009(v)
    if reg == 0x0023 and v:
        return "on" if v[0] else "off"
    return " ".join(f"{x:02X}" for x in v)


def describe(p):
    """p: payload without the length byte."""
    if len(p) < 10 or len(p) != 10 + p[9]:
        return "malformed"
    net = "".join(f"{x:02X}" for x in p[0:4])
    src, dst, pb, sb, cmd, data = p[4], p[5], p[6], p[7], p[8], p[10:]
    head = f"[{net}] {src:02X}->{dst:02X}"
    if pb == 0xB5 and sb == 0x09 and cmd == 0x0E and len(data) >= 3:
        if data[0] == 0x0E and src != 0x15:  # an ack of register 0x000E also starts with 0E
            reg = data[1] | (data[2] << 8)
            name = REGISTERS.get(reg, "register")
            return f"{head} write {name} (0x{reg:04X}) = {value_text(reg, data[3:])}"
        reg = data[0] | (data[1] << 8)
        name = REGISTERS.get(reg, "register")
        return f"{head} ack {name} (0x{reg:04X}) = {value_text(reg, data[2:-1])}, status {data[-1]:02X}"
    if pb == 0xB5 and sb == 0x09 and cmd == 0x29:
        return f"{head} sync/read " + " ".join(f"{x:02X}" for x in data)
    if pb == 0xB5 and sb == 0x16 and cmd == 0x04 and len(data) == 1:
        return f"{head} date/time request"
    if pb == 0xB5 and sb == 0x16 and cmd == 0x04 and len(data) >= 8:
        d = data
        extra = " ".join(f"{x:02X}" for x in d[8:])
        return (f"{head} date/time 20{bcd(d[7]):02d}-{bcd(d[5]):02d}-{bcd(d[4]):02d} "
                f"{bcd(d[3]):02d}:{bcd(d[2]):02d}:{bcd(d[1]):02d} (wd {bcd(d[6])}) extra [{extra}]")
    return f"{head} {pb:02X}{sb:02X} cmd {cmd:02X} data " + " ".join(f"{x:02X}" for x in data)


def decode_bits(bits):
    """Decode, and if the CRC fails try to repair a single slipped bit (one bit too many
    or too few in a long run, a common demodulation error on weak signals)."""
    res = decode_bits_raw(bits)
    if res is None or res[0] == "OK":
        return res
    pos = bits.find(SYNC)
    if pos < 0:
        return res
    start = pos + 32
    for i in range(start, len(bits)):
        for cand in (bits[:i] + bits[i + 1:], bits[:i] + bits[i] + bits[i:]):
            r = decode_bits_raw(cand)
            if r and r[0] == "OK":
                return "FIXED", r[1]
    return res


def decode_bits_raw(bits):
    """Find the sync word, de-whiten, check CRC. Returns (status, frame bytes) or None."""
    pos = bits.find(SYNC)
    if pos < 0:
        inverted = bits.translate(str.maketrans("01", "10"))
        pos = inverted.find(SYNC)
        if pos < 0:
            return None
        bits = inverted
    body = bits[pos + 32:]
    raw = [int(body[i:i + 8], 2) for i in range(0, len(body) - 7, 8)]
    data = [a ^ b for a, b in zip(raw, pn9(len(raw)))]
    if not data:
        return None
    length = data[0]
    if len(data) < length + 3:
        return "short", data[:length + 1]
    ok = crc16(data[:length + 1]) == (data[length + 1] << 8 | data[length + 2])
    return ("OK" if ok else "BAD"), data[:length + 1]


def runs_to_bits(bits):
    """Analyzer (-A) output samples at 1 us: rebuild one bit per BIT_US."""
    runs = []
    for k, g in itertools.groupby(bits):
        n = len(list(g))
        if n < 8 and runs:  # demodulation glitch
            runs[-1] = (runs[-1][0], runs[-1][1] + n)
            continue
        if runs and runs[-1][0] == k:
            runs[-1] = (k, runs[-1][1] + n)
        else:
            runs.append((k, n))
    return "".join(k * round(n / BIT_US) for k, n in runs)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("capture")
    ap.add_argument("--all", action="store_true", help="also print frames with a bad CRC")
    args = ap.parse_args()

    when = None
    flex = False
    with open(args.capture, encoding="utf-8", errors="ignore") as fh:
        for line in fh:
            m = re.match(r"(?:time\s*:|Detected (?:FSK|OOK) package)\s+\S+\s+(\S+)", line)
            if m:
                when = m.group(1)
                flex = line.startswith("time")
                continue
            m = re.match(r"codes\s*:\s*\{(\d+)\}([0-9a-f]+)", line)
            if not m:
                continue
            n, h = int(m.group(1)), m.group(2)
            bits = bin(int(h, 16))[2:].zfill(len(h) * 4)[:n]
            if not flex:
                bits = runs_to_bits(bits)
            res = decode_bits(bits)
            if res is None:
                continue
            status, frame = res
            if status != "OK" and not args.all:
                continue
            raw = " ".join(f"{x:02X}" for x in frame)
            meaning = describe(frame[1:]) if status in ("OK", "FIXED") else ""
            print(f"{when}  {status:5} {raw}\n          {meaning}" if meaning else f"{when}  {status:5} {raw}")


if __name__ == "__main__":
    sys.exit(main())
