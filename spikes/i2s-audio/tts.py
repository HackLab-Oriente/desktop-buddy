#!/usr/bin/env python3
"""Generate the buddy's test audio with OpenAI TTS, ready to flash.

    export OPENAI_API_KEY=sk-...
    python3 tts.py "Hola, soy tu buddy. ¿Qué tal suena mi voz?"
    idf.py build flash

Writes TWO files, because the speaker measurement said we should compare them:
  sounds/a_raw.wav   the voice as it comes back
  sounds/b_hp.wav    the same, high-passed at 400 Hz, level-matched

The driver in front of us is 20-30 dB down below 500 Hz. That bass never
becomes sound; it just moves the cone, and a cone near the end of its travel
distorts everything else going through it. Removing what cannot be reproduced
usually makes a small speaker sound CLEANER. Level-matched so the comparison
is about tone and not loudness.

Asks the API for **wav**, not mp3. That is the whole reason the firmware needs
no audio decoder: PCM in a RIFF container is a header parse and nothing else.
Worth remembering when the real voice loop is built — the decoder everyone
assumes is mandatory is avoidable by just asking for the right format.

The key is read from the environment and never written anywhere. What leaves
this machine is exactly the text you pass on the command line.
"""
import argparse
import json
import os
import subprocess
import sys
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).parent
SOUNDS = HERE / "sounds"
API = "https://api.openai.com/v1/audio/speech"

# Rough budget: the spike's app partition is 1 MB and the code is ~280 kB, so
# two 16 kHz mono files have about 300 kB each to play with = ~9 s of speech.
MAX_SECONDS = 9.0


def synth(text, model, voice, instructions):
    key = os.environ.get("OPENAI_API_KEY")
    if not key:
        sys.exit("OPENAI_API_KEY is not set.\n"
                 "  export OPENAI_API_KEY=sk-...   (it is never stored by this script)")

    body = {"model": model, "voice": voice, "input": text, "response_format": "wav"}
    if instructions:
        body["instructions"] = instructions

    req = urllib.request.Request(
        API, data=json.dumps(body).encode(),
        headers={"Authorization": f"Bearer {key}", "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.read()
    except urllib.error.HTTPError as e:
        # Print what the API actually said. Model and voice names move around,
        # and a legible error beats a guess about which one went stale.
        detail = e.read().decode("utf-8", "replace")[:600]
        sys.exit(f"OpenAI returned HTTP {e.code}:\n{detail}\n\n"
                 f"If the model name was rejected, try:  --model tts-1")
    except urllib.error.URLError as e:
        sys.exit(f"could not reach the API: {e.reason}")


def ffmpeg(args):
    r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", *args],
                       capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"ffmpeg failed:\n{r.stderr}")


def level_match(paths, target=0.75):
    """Scale each file to the same peak, so A/B compares tone, not volume."""
    import struct
    import wave
    for p in paths:
        with wave.open(str(p)) as w:
            sr, n = w.getframerate(), w.getnframes()
            pcm = list(struct.unpack(f"<{n}h", w.readframes(n)))
        peak = max(abs(s) for s in pcm) or 1
        k = target * 32767 / peak
        pcm = [max(-32768, min(32767, int(s * k))) for s in pcm]
        with wave.open(str(p), "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr)
            w.writeframes(struct.pack(f"<{len(pcm)}h", *pcm))
        print(f"  {p.name}: {len(pcm)/sr:.2f} s, {p.stat().st_size} B")
        if len(pcm) / sr > MAX_SECONDS:
            print(f"  ! {len(pcm)/sr:.1f} s may not fit the app partition — "
                  f"shorten the text or raise the partition size")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("text")
    ap.add_argument("--model", default="gpt-4o-mini-tts")
    ap.add_argument("--voice", default="nova")
    ap.add_argument("--instructions", default=None,
                    help="style hint, e.g. 'warm, playful, like a small robot'")
    a = ap.parse_args()

    SOUNDS.mkdir(exist_ok=True)
    print(f"asking OpenAI for {a.model} / {a.voice}...")
    raw = SOUNDS / "_tts.wav"
    raw.write_bytes(synth(a.text, a.model, a.voice, a.instructions))

    # 16 kHz mono: what the voice loop will use anyway, since it is the rate
    # cloud speech-to-text expects.
    ffmpeg(["-i", str(raw), "-ac", "1", "-ar", "16000", "-sample_fmt", "s16",
            str(SOUNDS / "a_raw.wav")])
    ffmpeg(["-i", str(raw), "-ac", "1", "-ar", "16000", "-sample_fmt", "s16",
            "-af", "highpass=f=400:poles=2,highpass=f=400:poles=2",
            str(SOUNDS / "b_hp.wav")])
    raw.unlink()

    level_match([SOUNDS / "a_raw.wav", SOUNDS / "b_hp.wav"])
    print("\nnow:  idf.py build flash monitor")


if __name__ == "__main__":
    main()
