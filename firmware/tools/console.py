"""Read the WeAct USB console on macOS/Linux. No extra packages needed."""
import argparse
import os
import select
import sys
import termios
import time
import tty

parser = argparse.ArgumentParser()
parser.add_argument("port", help="WeAct USB CDC callout device")
parser.add_argument("action", choices=["neon-bench", "info", "water", "island", "island-bus", "logs", "test", "timing", "replay", "seq", "clk150", "clk250", "clk300", "obs_on", "obs_off", "pairs", "prio_on", "prio_off", "stress", "xip", "large", "large_narrow"])
args = parser.parse_args()
command, end = {"neon-bench": (b"n", b"NEON-BENCH"), "info": (b"i", b"WEACT-GBA"), "water": (b"w", b"WEACT-WATER"), "logs": (b"l", b"END records="),
                "island": (b"j", b"WEACT-ISLAND"), "island-bus": (b"u", b"WEACT-METRICS"),
                "replay": (b"r", b"END replay"), "seq": (b"s", b"END seq"), "clk150": (b"1", b" Hz"), "clk250": (b"2", b" Hz"), "clk300": (b"3", b" Hz"), "obs_on": (b"o", b" Hz"), "obs_off": (b"f", b" Hz"), "pairs": (b"p", b" Hz"), "prio_on": (b"b", b" Hz"), "prio_off": (b"B", b" Hz"), "stress": (b"k", b"END stress"), "xip": (b"x", b"END xip"), "large": (b"L", b"END large"), "large_narrow": (b"W", b"END large"), "timing": (b"m", b"END timing"), "test": (b"t", b"snapshot=")}[args.action]
fd = os.open(args.port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
original = termios.tcgetattr(fd)
try:
    tty.setraw(fd)
    attrs = termios.tcgetattr(fd)
    attrs[4] = attrs[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCIFLUSH)
    os.write(fd, command)
    received = bytearray()
    deadline = time.monotonic() + (60 if args.action in ("neon-bench", "xip", "large", "large_narrow") else 30 if args.action in ("replay", "stress") else 5)
    while time.monotonic() < deadline:
        if not select.select([fd], [], [], 0.2)[0]:
            continue
        chunk = os.read(fd, 4096)
        if not chunk:
            break
        received.extend(chunk)
        lines = bytes(received).split(b"\n")[:-1]
        if any(end in line or b"USB bus test=FAIL" in line for line in lines):
            break
    sys.stdout.buffer.write(received)
    if end not in received or b"FAIL" in received or b"full/error" in received:
        sys.exit("Incomplete or failed device response")
finally:
    termios.tcsetattr(fd, termios.TCSANOW, original)
    os.close(fd)
