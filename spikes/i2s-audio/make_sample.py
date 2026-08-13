#!/usr/bin/env python3
"""Generate sounds/sample.wav — a stand-in until we have real audio to try.

Deliberately NOT a sine. A pure tone is the best test of *clock* problems and
the worst test of everything else: it has one frequency, so distortion has
almost nothing to smear. This writes plucked notes with six harmonics and a
fast decay, which is much closer to what a voice or a chirp actually asks of
an amplifier — and distortion on a harmonic stack is obvious to any ear.

    python3 make_sample.py

16 kHz mono 16-bit, which is what the voice loop wants anyway (it is the rate
cloud speech-to-text expects, so the buddy never has to resample).
"""
import math
import struct
import wave
from pathlib import Path

RATE = 16000
OUT = Path(__file__).parent / "sounds" / "sample.wav"

# A short phrase, (frequency Hz, duration s). Do-mi-sol-do, then back down.
NOTES = [(523.25, 0.32), (659.25, 0.32), (783.99, 0.32), (1046.50, 0.45),
         (783.99, 0.28), (523.25, 0.55)]

# Harmonic amplitudes: fundamental plus five overtones, falling off. This is
# what makes it a plucked string rather than a test tone.
HARMONICS = [1.0, 0.45, 0.28, 0.16, 0.09, 0.05]

PEAK = 0.62          # headroom on purpose: clipping would be our fault, not
                     # the amplifier's, and we are trying to judge the amp


def note(freq, secs):
    n = int(RATE * secs)
    out = []
    for i in range(n):
        t = i / RATE
        # Exponential decay, plus a short fade at the very end so the sample
        # never stops mid-swing (a step into silence is a click).
        env = math.exp(-3.2 * t / secs)
        tail = min(1.0, (n - i) / (0.01 * RATE))
        v = sum(a * math.sin(2 * math.pi * freq * h * t)
                for h, a in enumerate(HARMONICS, start=1))
        v /= sum(HARMONICS)
        out.append(v * env * tail)
    return out


def main():
    samples = []
    for freq, secs in NOTES:
        samples += note(freq, secs)
    samples += [0.0] * int(0.15 * RATE)

    peak = max(abs(s) for s in samples) or 1.0
    scaled = [int(max(-1.0, min(1.0, s / peak * PEAK)) * 32767) for s in samples]

    OUT.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(OUT), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<h", s) for s in scaled))

    print(f"{OUT}: {len(scaled)} frames, {len(scaled)/RATE:.2f} s, "
          f"{OUT.stat().st_size} B")


if __name__ == "__main__":
    main()
