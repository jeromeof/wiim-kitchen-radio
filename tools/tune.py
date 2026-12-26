"""Compare the board's speaker with another one (a phone) through this Mac's microphone.

  tune.py OUT serve                    serve the test signal and the phone's page (leave running)
  tune.py OUT record phone NAME        play on the phone and record
  tune.py OUT record board NAME [VOL] [BASS MID TREBLE]
  tune.py OUT compare REF NAME...      tone balance against REF, distortion, and suggested settings

Needs numpy, pyserial and sounddevice.
"""
import json
import os
import socket
import sys
import time
import urllib.request
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import numpy as np

RATE = 48000
PORT = 8790
MIC = os.environ.get("MIC", "MacBook Pro Microphone")
LEAD, SWEEP, GAP = 0.5, 8.0, 0.5
F1, F2 = 80.0, 16000.0
TONES = [200, 315, 500, 1000, 2000, 4000]
LEVEL = 0.35  # -9 dB, leaving room for tone boosts
BANDS = [100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500]


def sweep():
    t = np.arange(int(SWEEP * RATE)) / RATE
    k = np.log(F2 / F1)
    x = np.sin(2 * np.pi * F1 * SWEEP / k * (np.exp(t / SWEEP * k) - 1))
    return x * np.minimum(1, np.minimum(t, SWEEP - t) / 0.02) * LEVEL


def signal():
    parts = [np.zeros(int(LEAD * RATE)), sweep(), np.zeros(int(GAP * RATE))]
    for f in TONES:
        t = np.arange(RATE) / RATE
        parts += [np.sin(2 * np.pi * f * t) * np.minimum(1, np.minimum(t, 1 - t) / 0.02) * LEVEL, np.zeros(int(0.3 * RATE))]
    return np.concatenate(parts)


def write(path, x):
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes((x * 32767).astype("<i2").tobytes())


def read(path):
    with wave.open(path) as w:
        return np.frombuffer(w.readframes(w.getnframes()), "<i2").astype(float) / 32768


PAGE = b"""<!doctype html><meta name=viewport content="width=device-width,initial-scale=1"><title>Speaker test</title>
<body style="font:20px -apple-system;text-align:center;padding:2em;background:#111;color:#fff">
<button id=b style="font-size:24px;padding:1em 2em">Tap once to get ready</button><p id=s></p>
<script>
let a=new Audio(), seen=null;
b.onclick=async()=>{const blob=await(await fetch('/test.wav')).blob(); a.src=URL.createObjectURL(blob);
 a.muted=true; await a.play(); a.pause(); a.muted=false; b.hidden=true; s.textContent='Ready. Leave this page open, volume up.';
 setInterval(async()=>{const c=await(await fetch('/cmd')).json(); if(seen===null)seen=c.n; else if(c.n>seen){seen=c.n;a.currentTime=0;a.play();s.textContent='Playing test '+c.n}},500)};
</script>"""


def serve(out):
    write(os.path.join(out, "test.wav"), signal())
    state = {"n": 0, "polled": 0.0}

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def send(self, body, kind):
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path == "/test.wav":
                with open(os.path.join(out, "test.wav"), "rb") as f:
                    return self.send(f.read(), "audio/wav")
            if self.path == "/cmd":
                state["polled"] = time.time()
                return self.send(json.dumps({"n": state["n"]}).encode(), "application/json")
            if self.path in ("/play", "/ready"):
                if self.client_address[0] != "127.0.0.1":
                    return self.send_error(403)
                if self.path == "/play":
                    state["n"] += 1
                return self.send(json.dumps({"ready": time.time() - state["polled"] < 3}).encode(), "application/json")
            self.send(PAGE, "text/html")

    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()


def address():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.connect(("192.0.2.1", 9))  # nothing is sent; this only picks the outgoing interface
    return s.getsockname()[0]


def record(out, source, name, rest):
    path = os.path.join(out, name + ".wav")
    port = None
    if source == "board":
        import serial

        port = serial.Serial(os.environ.get("PORT", "/dev/cu.usbmodem101"), 115200, timeout=1)
        if rest:
            port.write(("vol %d\n" % int(rest[0])).encode())
        if len(rest) == 4:
            port.write(("tone %d %d %d\n" % tuple(int(v) for v in rest[1:])).encode())
        time.sleep(2)  # a command sent as the port opens can be lost
        port.reset_input_buffer()
    elif not json.load(urllib.request.urlopen("http://127.0.0.1:%d/ready" % PORT))["ready"]:
        sys.exit("The phone page is not open and ready")
    seconds = len(signal()) / RATE + (8 if port else 4)
    import sounddevice as sd  # ffmpeg drops samples from the Mac's microphone

    device = next(i for i, d in enumerate(sd.query_devices()) if MIC in d["name"] and d["max_input_channels"])
    take = sd.rec(int(seconds * RATE), samplerate=RATE, channels=1, device=device, dtype="float32")
    time.sleep(1.5)
    if port:
        port.write(("url http://%s:%d/test.wav\n" % (address(), PORT)).encode())
        until = time.time() + 6
        while b"player: playing" not in port.readline():
            if time.time() > until:
                sys.exit("The board did not start playing")
    else:
        urllib.request.urlopen("http://127.0.0.1:%d/play" % PORT).read()
    sd.wait()
    write(path, np.clip(take[:, 0], -1, 1))
    x = read(path)
    print("%s: peak %.0f%% of the microphone's range" % (name, 100 * abs(x).max()))


def align(x):
    ref = sweep()
    n = 1 << int(np.ceil(np.log2(len(x) + len(ref))))
    c = np.fft.irfft(np.fft.rfft(x, n) * np.conj(np.fft.rfft(ref, n)), n)[: len(x)]
    return int(np.argmax(np.abs(c)))  # where the sweep starts


def band_power(x, f, n):
    s = np.abs(np.fft.rfft(x, n)) ** 2
    freq = np.fft.rfftfreq(n, 1 / RATE)
    return s[(freq >= f / 2 ** (1 / 6)) & (freq < f * 2 ** (1 / 6))].sum()


def measure(path):
    x = read(path)
    start = align(x)
    length = int((SWEEP + 0.3) * RATE)
    heard, ref = x[start : start + length], sweep()
    quiet = x[max(0, start - int(0.4 * RATE)) : start]
    n = 1 << 20
    response, clear = [], []
    for f in BANDS:
        p = band_power(heard, f, n)
        noise = band_power(quiet, f, n) * len(heard) / max(1, len(quiet))
        response.append(10 * np.log10(max(p - noise, p * 0.05) / band_power(ref, f, n)))
        clear.append(p > 4 * noise)  # at least 6 dB above the room
    cal = os.environ.get("CAL")  # the microphone's calibration file: frequency and dB per line
    if cal:
        rows = [l.split() for l in open(cal) if l[:1].isdigit()]
        response = list(np.array(response) - np.interp(np.log(BANDS), np.log([float(r[0]) for r in rows]), [float(r[1]) for r in rows]))
    thd = []
    at = start + int((SWEEP + GAP) * RATE)
    for f in TONES:
        part = x[at + int(0.2 * RATE) : at + int(0.8 * RATE)]
        s = np.abs(np.fft.rfft(part * np.hanning(len(part)), RATE)) ** 2  # 1 Hz steps
        peak = lambda h: s[int(h) - 6 : int(h) + 7].sum()
        harmonics = sum(peak(f * k) for k in range(2, 7) if f * k < 20000)
        noise = np.median(s[f // 2 : f * 6]) * 13
        fundamental = peak(f)
        thd.append(100 * np.sqrt(harmonics / fundamental) if fundamental > 100 * noise else None)
        at += int(1.3 * RATE)
    return np.array(response), np.array(clear), thd


def filter_db(kind, f0, gain, freqs, q=0.707):
    """What one of the board's tone filters does, in dB (standard biquad shelf and peak)."""
    a, w0 = 10 ** (gain / 40), 2 * np.pi * f0 / RATE
    c, alpha = np.cos(w0), np.sin(w0) / (2 * q)
    r = 2 * np.sqrt(a) * alpha
    if kind == "peak":
        b, d = [1 + alpha * a, -2 * c, 1 - alpha * a], [1 + alpha / a, -2 * c, 1 - alpha / a]
    elif kind == "low":
        b = [a * ((a + 1) - (a - 1) * c + r), 2 * a * ((a - 1) - (a + 1) * c), a * ((a + 1) - (a - 1) * c - r)]
        d = [(a + 1) + (a - 1) * c + r, -2 * ((a - 1) + (a + 1) * c), (a + 1) + (a - 1) * c - r]
    else:
        b = [a * ((a + 1) + (a - 1) * c + r), -2 * a * ((a - 1) + (a + 1) * c), a * ((a + 1) + (a - 1) * c - r)]
        d = [(a + 1) - (a - 1) * c + r, 2 * ((a - 1) - (a + 1) * c), (a + 1) - (a - 1) * c - r]
    z = np.exp(-2j * np.pi * freqs / RATE)
    return 20 * np.log10(np.abs((b[0] + b[1] * z + b[2] * z * z) / (d[0] + d[1] * z + d[2] * z * z)))


def suggest(want, weight):
    """The bass, mid and treble steps that bring the board closest to the difference wanted."""
    freqs = np.array(BANDS, float)
    steps = range(-12, 13, 2)
    low = {g: filter_db("low", 800, g, freqs) for g in steps}
    mid = {g: filter_db("peak", 1800, g, freqs) for g in steps}
    high = {g: filter_db("high", 6000, g, freqs) for g in steps}

    def error(c):
        d = want - (low[c[0]] + mid[c[1]] + high[c[2]])
        d = d - np.average(d, weights=weight)  # overall loudness is the volume control's job
        return np.sum(weight * d * d) + 0.02 * sum(g * g for g in c)

    best = min(((b, m, t) for b in steps for m in steps for t in steps), key=error)
    d = want - (low[best[0]] + mid[best[1]] + high[best[2]])
    return best, np.sqrt(np.average((d - np.average(d, weights=weight)) ** 2, weights=weight))


def compare(out, ref, names):
    results = {n: measure(os.path.join(out, n + ".wav")) for n in [ref] + names}
    middle = [i for i, f in enumerate(BANDS) if 500 <= f <= 4000]
    shape = {n: r[0] - r[0][middle].mean() for n, r in results.items()}
    print("Level in each band, dB relative to that speaker's own 500 Hz - 4 kHz average (* = too close to room noise)")
    print("  Hz   " + "".join("%10s" % n[:9] for n in results))
    for i, f in enumerate(BANDS):
        print("%6d " % f + "".join("%9.1f%s" % (shape[n][i], " " if results[n][1][i] else "*") for n in results))
    print("\nDistortion (harmonics as a share of the tone)")
    for i, f in enumerate(TONES):
        print("%6d " % f + "".join("%9s " % ("%.1f%%" % r[2][i] if r[2][i] is not None else "-") for r in results.values()))
    for n in names:
        usable = results[n][1] & results[ref][1]
        weight = np.where(usable, 1.0, 0.0) * np.where(np.array(BANDS) < 200, 0.25, 1.0)  # a tiny speaker can't be made to do deep bass
        best, left = suggest(shape[ref] - shape[n], weight)
        print("\n%s -> %s: change tone by bass %+d, mid %+d, treble %+d (typical difference left %.1f dB)" % ((n, ref) + best + (left,)))


if __name__ == "__main__":
    out, command = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    if command == "serve":
        serve(out)
    elif command == "record":
        record(out, sys.argv[3], sys.argv[4], sys.argv[5:])
    else:
        compare(out, sys.argv[3], sys.argv[4:])
