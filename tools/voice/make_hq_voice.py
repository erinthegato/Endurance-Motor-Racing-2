#!/usr/bin/env python3
"""The headquarters voice: the team's voice in the office and the R&D hall (not the radio, so no filter).
Reads tools/voice/hq_lines.txt (name|words) and writes DATA/sfx/hq_<name>.raw for each line: 'ULW1',
8-bit mu-law, mono 22 050 Hz -- the same format as the setup engineer's voice (sound.cpp), so the words
sound like someone in the room.

It asks ElevenLabs for each line on its own, one request a line, and takes the raw PCM straight back
(pcm_22050): no ffmpeg and no numpy needed.

usage: make_hq_voice.py                       every line in hq_lines.txt -> DATA/sfx
       make_hq_voice.py --list                the lines and their text, nothing made
       make_hq_voice.py --only office,era     just those
       make_hq_voice.py --voice <id> --model eleven_multilingual_v2
       make_hq_voice.py --lines other.txt --out DATA/sfx --dry-run

the key: ELEVENLABS_API_KEY in the environment (or in .env in the project root -- this tool reads the
one value itself and never prints it). No key, no clips: it stops with a one-line message.
"""
import json, os, struct, sys, urllib.error, urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_LINES = os.path.join(ROOT, "tools", "voice", "hq_lines.txt")
DEFAULT_OUT = os.path.join(ROOT, "DATA", "sfx")
DEFAULT_VOICE = "6pePhCBvwi0Dte0AkHf3"          # the engineer the game's other voices were made with
DEFAULT_MODEL = "eleven_multilingual_v2"
API = "https://api.elevenlabs.io/v1/text-to-speech/"


def api_key():
    """ELEVENLABS_API_KEY from the environment, else from the project's .env (read here, never printed)"""
    k = os.environ.get("ELEVENLABS_API_KEY", "").strip()
    if k:
        return k
    path = os.path.join(ROOT, ".env")
    try:
        with open(path) as f:
            for line in f:
                line = line.strip()
                if line.startswith("ELEVENLABS_API_KEY="):
                    v = line.split("=", 1)[1].strip().strip('"').strip("'")
                    if v:
                        return v
    except OSError:
        pass
    return ""


def lines(path):
    out = []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            if "|" not in line:
                sys.exit(f"{path}: needs name|words, got: {line}")
            name, text = line.split("|", 1)
            out.append((name.strip(), text.strip()))
    return out


def say(text, voice, model, key, rate):
    """one line from ElevenLabs: raw 16-bit mono PCM at `rate`, plus the rate it came back at"""
    body = json.dumps({"text": text, "model_id": model,
                       "voice_settings": {"stability": 0.5, "similarity_boost": 0.75}}).encode()
    req = urllib.request.Request(f"{API}{voice}?output_format=pcm_{rate}", data=body,
                                 headers={"xi-api-key": key, "Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=120) as r:
        return r.read(), rate


def pcm(raw):
    n = len(raw) // 2
    return list(struct.unpack("<%dh" % n, raw[: n * 2]))


def tidy(x, rate):
    """the spoken part only: leading and trailing silence off, a 6 ms fade each end, peak at 0.85"""
    loud = [i for i, s in enumerate(x) if abs(s) > 220]
    if loud:
        pad = int(0.04 * rate)
        x = x[max(0, loud[0] - pad): min(len(x), loud[-1] + pad)]
    k = max(1, int(0.006 * rate))
    for i in range(min(k, len(x))):
        x[i] = int(x[i] * i / k)
        x[-1 - i] = int(x[-1 - i] * i / k)
    peak = max(1, max(abs(s) for s in x))
    g = 0.85 * 32767 / peak
    return [int(s * g) for s in x]


def ulaw(x, rate):
    """'ULW1' file (G.711 mu-law, one byte a sample): magic, rate, samples, then the codes"""
    out = bytearray(len(x))
    for i, s in enumerate(x):
        sign = 0x80 if s < 0 else 0
        m = min(abs(s), 32635) + 0x84
        e = 7
        while e > 0 and m < (0x80 << e):
            e -= 1
        out[i] = (~(sign | (e << 4) | ((m >> (e + 3)) & 0x0F))) & 0xFF
    return b"ULW1" + struct.pack("<II", rate, len(x)) + bytes(out)


def main():
    args = sys.argv[1:]
    path, out = DEFAULT_LINES, DEFAULT_OUT
    voice, model, only, dry = DEFAULT_VOICE, DEFAULT_MODEL, None, False
    list_only = "--list" in args
    i = 0
    while i < len(args):
        a = args[i]
        if a == "--lines": path = args[i + 1]; i += 1
        elif a == "--out": out = args[i + 1]; i += 1
        elif a == "--voice": voice = args[i + 1]; i += 1
        elif a == "--model": model = args[i + 1]; i += 1
        elif a == "--only": only = set(args[i + 1].split(",")); i += 1
        elif a == "--dry-run": dry = True
        elif a != "--list": sys.exit(__doc__)
        i += 1
    lines_ = [(n, t) for n, t in lines(path) if not only or n in only]
    if list_only:
        for n, t in lines_:
            print(f"{n:14s} {t}")
        return 0
    print(f"{'would make' if dry else 'making'} {len(lines_)} headquarters lines in {out}")
    if dry:
        for n, t in lines_:
            print(f"  hq_{n:12s} {t}")
        return 0
    key = api_key()
    if not key:
        print("No key: put ELEVENLABS_API_KEY in the environment or in .env, then run this again.")
        return 1
    made = 0
    for n, t in lines_:
        try:
            raw, rate = say(t, voice, model, key, 22050)
        except urllib.error.HTTPError as e:
            detail = e.read()[:300].decode("utf-8", "replace")
            print(f"  hq_{n}: HTTP {e.code} {detail}")
            return 1
        except urllib.error.URLError as e:
            print(f"  hq_{n}: can't reach ElevenLabs ({e.reason})")
            return 1
        x = tidy(pcm(raw), rate)
        with open(os.path.join(out, f"hq_{n}.raw"), "wb") as f:
            f.write(ulaw(x, rate))
        made += 1
        print(f"  hq_{n:12s} {len(x) / rate:4.1f} s")
    print(f"{made} clips: DATA/sfx/hq_*.raw")
    return 0


if __name__ == "__main__":
    sys.exit(main())
