#!/usr/bin/env python3
"""Screenshot the Tab5 over its USB-C port (the console in main/console.h).

    python3 tools/shot.py <port> <out.png> [--half] [--settle SECONDS] [command ...]

Each extra argument is a console command sent first, e.g. "band 1", "view 2", "tap 640 300".
Opening the Tab5's USB-C port on a Mac restarts the Tab5, so the script waits --settle seconds
(default 12: long enough to start and find the ESP32-C5) before it sends anything.
Needs pyserial (the ESP-IDF Python environment has it). No other dependency.
"""
import base64
import struct
import sys
import time
import zlib

import serial


def write_png(path, w, h, rgb):
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        sys.exit(__doc__)
    port, path, rest = args[0], args[1], args[2:]
    half = "--half" in rest
    settle = 12.0
    if "--settle" in rest:
        k = rest.index("--settle")
        settle = float(rest[k + 1])
        del rest[k:k + 2]
    commands = [c for c in rest if c != "--half"]
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, 115200, 0.5
    s.dtr = s.rts = False  # do not reset the Tab5
    s.open()
    time.sleep(settle)
    for c in commands:
        s.write((c + "\n").encode())
        time.sleep(1.5)
    s.reset_input_buffer()
    s.write(b"shot2\n" if half else b"shot\n")
    buf, end = b"", time.time() + 90
    while time.time() < end and b"SHOT-END" not in buf:
        buf += s.read(1 << 16)
    s.close()
    i, j = buf.find(b"SHOT-BEGIN"), buf.find(b"SHOT-END")
    if i < 0 or j < 0:
        sys.exit("no picture received")
    head, _, body = buf[i:j].partition(b"\n")
    w, h = map(int, head.split()[1:3])
    rgb = b"".join(base64.b64decode(line) for line in body.split(b"\n") if line.strip())
    if len(rgb) != w * h * 3:
        sys.exit(f"picture incomplete: {len(rgb)} of {w * h * 3} bytes")
    write_png(path, w, h, rgb)
    print(path, w, h)


if __name__ == "__main__":
    main()
