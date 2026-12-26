"""Drive the radio over USB: python3 tools/radio.py OUTDIR step...
Steps: wait:SECONDS, shot:NAME, or any serial command (tap X Y, page N, info)."""
import os
import sys
import time

import serial
from PIL import Image

port = serial.Serial(os.environ.get("PORT", "/dev/cu.usbmodem101"), 115200, timeout=2)
out = sys.argv[1]
os.makedirs(out, exist_ok=True)


def drain(seconds):
    end = time.time() + seconds
    while time.time() < end:
        line = port.readline().decode(errors="replace").strip()
        if line and os.environ.get("RAWLOG"):
            open(os.environ["RAWLOG"], "a").write("%.1f %s\n" % (time.time() % 1000, line))
        if line.startswith(("net:", "cast:", "mic:", "voice:", "plex:", "player:", "INFO", "audio:", "codec", "screen", "art:", "Guru", "Backtrace", "rst:")):
            print(line[:200])


for step in sys.argv[2:]:
    if step.startswith("wait:"):
        drain(float(step[5:]))
    elif step.startswith("shot:"):
        port.reset_input_buffer()
        port.write(b"shot\n")
        for _ in range(50):
            line = port.readline()
            if line.startswith(b"SHOT "):
                size = int(line.split()[1])
                data = b""
                while len(data) < size:
                    chunk = port.read(size - len(data))
                    if not chunk:
                        break
                    data += chunk
                Image.frombytes("RGB", (480, 480), data.ljust(size, b"\0"), "raw", "BGR;16").save(os.path.join(out, step[5:] + ".png"))
                print("saved", step[5:])
                break
    else:
        port.write((step + "\n").encode())
        drain(1)
