#!/usr/bin/env python3
"""The headquarters theme: composed by ElevenLabs' music model, cut into the .emu the game streams.

  python3 tools/music/make_hq_theme.py --loudness -16    (the rms the piece is brought to: the old
                                                         HQ themes sit near -15, the playlist near -15)



  python3 tools/music/make_hq_theme.py                    DATA/music/hq_theme.emu (take A)
  python3 tools/music/make_hq_theme.py --take b           another take (a new generation)
  python3 tools/music/make_hq_theme.py --from x.wav       encode a WAV already made (no credits spent)
  python3 tools/music/make_hq_theme.py --dry-run          the prompt only

The piece is asked for as 16-bit stereo PCM straight from the API (no ffmpeg, no numpy), then
  - the tail silence trimmed,
  - halved to 22050 Hz (what the music player runs at),
  - its last half second folded into its first (equal power), so the file loops without a click,
  - peaked at -1 dBFS,
  - written as IMA ADPCM by tools/music/adpcm_enc (the same encoder as the other menu music).
A .wav of the loop is left beside it for listening (--wav), and the level of every quarter second is
printed so the shape of the piece can be checked without ears.

The key: ELEVENLABS_API_KEY in the environment, or in .env in the project root (read here, never
printed). No key, no track: it stops with a one-line message.
"""
import array, json, math, os, struct, subprocess, sys, urllib.error, urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
API = "https://api.elevenlabs.io/v1/music"
DEFAULT_MODEL = "music_v2_5"
RATE = 22050                     # what sound.cpp runs the music at (adpcm_enc writes 22050 in its header)

# what the headquarters should sound like: modern, technical, electronics under an orchestra, and
# written rather than looped by a machine -- every cadence lands, nothing hangs in the air
PROMPT = (
    "Modern cinematic theme for a motorsport team headquarters: a hybrid of electronic production and "
    "a live orchestra, in D major at 100 BPM. Start with a warm analog pad, a felt piano figure and a "
    "precise arpeggiated synth sequencer; bring in tight programmed drums with real room ambience, "
    "staccato string ostinato, low brass swells and a soft sub bass as the piece opens out; add subtle "
    "technical textures, filtered sweeps and a restrained riser into a confident middle section, then "
    "return to the opening figure and end on a held D major chord. Optimistic, composed, clean and "
    "expensive-sounding, the feeling of stepping into a modern engineering headquarters. Functional "
    "harmony, every chord resolving cleanly, no unresolved suspensions or fade-outs. Played by people: "
    "small timing and velocity variation, human phrasing, no grid-quantised stiffness, dynamic but "
    "never bombastic. Instrumental only, no vocals, no lead singer, no rapping, no distorted guitars, "
    "no EDM drop, no dubstep, no lo-fi, no tape hiss, no clipping. Wide but clean stereo mix, restrained "
    "low end, seamless loop."
)
NEGATIVE = ("no vocals, no lyrics, no rap, no distorted guitar, no EDM drop, no dubstep, no trap hi-hats, "
            "no lo-fi, no noise, no clipping")


def api_key():
    k = os.environ.get("ELEVENLABS_API_KEY", "").strip()
    if k:
        return k
    try:
        with open(os.path.join(ROOT, ".env")) as f:
            for line in f:
                line = line.strip()
                if line.startswith("ELEVENLABS_API_KEY="):
                    v = line.split("=", 1)[1].strip().strip('"').strip("'")
                    if v:
                        return v
    except OSError:
        pass
    return ""


def compose(prompt, ms, model, key):
    """one generation: the raw audio back from ElevenLabs (PCM, 16-bit stereo 44 100 Hz)"""
    body = json.dumps({"prompt": prompt, "music_length_ms": ms, "model_id": model,
                       "force_instrumental": True}).encode()
    req = urllib.request.Request(f"{API}?output_format=pcm_44100", data=body,
                                 headers={"xi-api-key": key, "Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=600) as r:
        return r.read(), r.headers.get("song-id", "")


def samples(raw):
    a = array.array("h")
    a.frombytes(raw[: len(raw) // 2 * 2])
    if sys.byteorder != "little":
        a.byteswap()
    return a


def channels(a):
    """interleaved stereo as (left, right); a mono answer is spread to both sides"""
    n = len(a) // 2
    l = a[0:2 * n:2]
    r = a[1:2 * n:2]
    if not any(r) and any(l):            # (mono came back: the same on both sides)
        r = array.array("h", l)
    return l, r


def level_db(x):
    peak = max(abs(v) for v in x) if len(x) else 0
    rms = math.sqrt(sum(float(v) * v for v in x) / max(1, len(x)))
    return (20 * math.log10(peak / 32768.0) if peak else -120,
            20 * math.log10(rms / 32768.0) if rms else -120)


def trim(x, rate, gap=0.35, floor=28):
    """off the silence at the end (and a little off the front), leaving a short breath"""
    n = len(x)
    loud = [i for i in range(n - 1, -1, -1) if abs(x[i]) > floor]
    if loud:
        x = x[: min(n, loud[0] + int(gap * rate))]
    start = 0
    for i, v in enumerate(x):
        if abs(v) > floor:
            start = max(0, i - int(0.05 * rate))
            break
    return x[start:]


def halve(x, rate_in):
    """44 100 -> 22 050: two samples averaged (a gentle half-band filter), rate_in must be even"""
    n = len(x) // 2
    out = array.array("h", bytes(2 * n))
    for i in range(n):
        out[i] = (x[2 * i] + x[2 * i + 1]) >> 1
    return out


def limit(l, r, target_db, ceiling=0.891, look_ms=6, release_ms=250, rate=RATE):
    """bring the piece up to the other music's loudness (rms), with a look-ahead limiter on the peaks
    so the loudest moment lands just under full scale instead of clipping"""
    n = len(l)
    pk, rms = level_db(interleave(l, r))
    want = 10 ** (target_db / 20.0) * 32768.0
    got = 10 ** (rms / 20.0) * 32768.0
    makeup = max(1.0, min(12.0, want / max(got, 1e-6)))
    # the gain each sample needs to stay under the ceiling, from the louder of the two sides
    need = [1.0] * n
    ceil = ceiling * 32768.0
    for i in range(n):
        m = max(abs(l[i]), abs(r[i])) * makeup
        if m > ceil:
            need[i] = ceil / m
    # the smallest gain in the next look_ms (so the gain is already down when a peak arrives)
    look = max(1, int(look_ms * rate / 1000.0))
    gmin = [1.0] * n
    from collections import deque
    dq = deque()
    for i in range(n + look):
        if i < n:
            while dq and need[dq[-1]] >= need[i]:
                dq.pop()
            dq.append(i)
        j = i - look
        if j >= 0:
            while dq[0] < j:
                dq.popleft()
            gmin[j] = need[dq[0]]
    if gmin and gmin[-1] >= 1.0:
        gmin[-1] = need[-1]
    # gain comes back up gently, never in a step (a slow open after a hit)
    up = 1.0 - math.exp(-1.0 / max(1.0, release_ms * rate / 1000.0))
    g = 1.0
    outl = array.array("h", bytes(2 * n))
    outr = array.array("h", bytes(2 * n))
    for i in range(n):
        target = gmin[i]
        g = target if target < g else g + (1.0 - g) * up
        if g < target:
            g = target
        a = l[i] * makeup * g
        b = r[i] * makeup * g
        outl[i] = 32767 if a > 32767 else (-32768 if a < -32768 else int(a))
        outr[i] = 32767 if b > 32767 else (-32768 if b < -32768 else int(b))
    return outl, outr, makeup


def loop_fold(l, r, fold, taper=5):
    """the last `fold` frames laid equal-power over the first ones, so the end runs into the start;
    then a few milliseconds off each end of the seam, so the file loops without a tick"""
    n = len(l)
    for i in range(fold):
        a = i / float(fold)
        w = math.sin(a * math.pi / 2)             # 0 -> 1: the head comes up as the tail goes down
        t = n - fold + i
        l[i] = int(l[i] * w + l[t] * (1 - w))
        r[i] = int(r[i] * w + r[t] * (1 - w))
    l, r = l[: n - fold], r[: n - fold]
    m = len(l)
    k = max(1, int(taper * RATE / 1000.0))
    for i in range(k):
        w = 0.5 - 0.5 * math.cos(math.pi * i / k)
        l[i] = int(l[i] * w); r[i] = int(r[i] * w)
        l[m - 1 - i] = int(l[m - 1 - i] * w); r[m - 1 - i] = int(r[m - 1 - i] * w)
    return l, r


def interleave(l, r):
    out = array.array("h", bytes(4 * len(l)))
    out[0::2] = l
    out[1::2] = r
    return out


def wav(path, l, r, rate):
    data = interleave(l, r).tobytes()
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt ")
        f.write(struct.pack("<IHHIIHH", 16, 1, 2, rate, rate * 4, 4, 16))
        f.write(b"data" + struct.pack("<I", len(data)) + data)


def read_wav(path):
    with open(path, "rb") as f:
        b = f.read()
    if b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        sys.exit(f"{path}: not a WAV")
    pos, rate, ch = 12, 0, 2
    while pos + 8 <= len(b):
        tag, size = b[pos:pos + 4], struct.unpack("<I", b[pos + 4:pos + 8])[0]
        if tag == b"fmt ":
            _, ch, rate = struct.unpack("<HHI", b[pos + 8:pos + 16])
        elif tag == b"data":
            a = samples(b[pos + 8: pos + 8 + size])
            if ch == 1:
                a = interleave(a, array.array("h", a))
            return a, rate
        pos += 8 + size + (size & 1)
    sys.exit(f"{path}: no data chunk")


def encoder():
    exe = os.path.join(ROOT, "tools", "music", "adpcm_enc")
    src = exe + ".c"
    if not (os.path.exists(exe) and os.access(exe, os.X_OK)):
        subprocess.run(["gcc", "-O2", "-o", exe, src], check=True)
    return exe


def main():
    args = sys.argv[1:]
    out = os.path.join(ROOT, "DATA", "music", "hq_theme.emu")
    take, secs, model, src, dry, wavout, fold, prompt_file = "a", 96.0, DEFAULT_MODEL, None, False, None, 0.6, None
    loud = -16.0
    i = 0
    while i < len(args):
        a = args[i]
        if a == "--out": out = args[i + 1]; i += 1
        elif a == "--take": take = args[i + 1].lower(); i += 1
        elif a == "--secs": secs = float(args[i + 1]); i += 1
        elif a == "--model": model = args[i + 1]; i += 1
        elif a == "--from": src = args[i + 1]; i += 1
        elif a == "--wav": wavout = args[i + 1]; i += 1
        elif a == "--fold": fold = float(args[i + 1]); i += 1
        elif a == "--loudness": loud = float(args[i + 1]); i += 1
        elif a == "--prompt-file": prompt_file = args[i + 1]; i += 1
        elif a == "--dry-run": dry = True
        else: sys.exit(__doc__)
        i += 1
    prompt = PROMPT
    if prompt_file:
        with open(prompt_file) as f:
            prompt = f.read().strip()
    if dry:
        print(f"prompt ({len(prompt)} chars, {secs:.0f} s, {model}):\n{prompt}\n\navoid: {NEGATIVE}")
        return 0

    if src:
        a, rate = read_wav(src)
        print(f"{src}: {len(a) // 2 / rate:.1f} s at {rate} Hz")
    else:
        key = api_key()
        if not key:
            print("No key: put ELEVENLABS_API_KEY in the environment or in .env, then run this again.")
            return 1
        print(f"composing take {take}: {secs:.0f} s, {model}")
        try:
            raw, sid = compose(prompt, int(secs * 1000), model, key)
        except urllib.error.HTTPError as e:
            print(f"  HTTP {e.code} {e.read()[:300].decode('utf-8', 'replace')}")
            return 1
        except urllib.error.URLError as e:
            print(f"  can't reach ElevenLabs ({e.reason})")
            return 1
        a = samples(raw)
        rate = 44100
        print(f"  got {len(a) // 2 / rate:.1f} s ({len(raw) / 1e6:.1f} MB){', song ' + sid if sid else ''}")
        if rate % RATE:
            sys.exit(f"the piece came back at {rate} Hz, which does not halve to {RATE}")
        if wavout is None:
            wavout = os.path.join(ROOT, ".preview", f"hq_theme_take{take}.wav")
        os.makedirs(os.path.dirname(wavout), exist_ok=True)
        wav(wavout, *channels(a), rate)
        print(f"  full take: {wavout}")

    l, r = channels(a)
    l, r = trim(l, rate), trim(r, rate)
    n = min(len(l), len(r))
    l, r = l[:n], r[:n]
    if rate != RATE:
        steps = 0
        while rate != RATE and rate % 2 == 0 and steps < 4:
            l, r, rate, steps = halve(l, rate), halve(r, rate), rate // 2, steps + 1
        if rate != RATE:
            sys.exit(f"can't resample {rate} Hz to {RATE}")
        print(f"  resampled to {rate} Hz")
    before = level_db(interleave(l, r))[1]
    l, r, makeup = limit(l, r, loud)
    print(f"  loudness: rms {before:.1f} -> {level_db(interleave(l, r))[1]:.1f} dBFS (x{makeup:.2f}, target {loud:.0f})")
    if fold > 0:
        f = min(int(fold * RATE), len(l) // 4)
        l, r = loop_fold(l, r, f)
        print(f"  loop: last {f / RATE:.2f} s folded into the start")
    pk, rms = level_db(interleave(l, r))
    secs_loop = len(l) / RATE

    # the shape of it: level every quarter second (a quick look at the dynamics without ears)
    q = int(0.25 * RATE)
    bars = []
    for k in range(0, len(l), q):
        seg = interleave(l[k:k + q], r[k:k + q])
        bars.append(level_db(seg)[1])
    top = max(bars) if bars else -60
    print(f"  loop {secs_loop:.1f} s, peak {pk:.1f} dBFS, rms {rms:.1f} dBFS, {len(l) / RATE:.1f} MB as PCM")
    print("  level (0.25 s a column, each 3 dB):")
    for row in range(0, 18):
        th = top - row * 3
        print(f"  {th:6.0f} |" + "".join("#" if b >= th else " " for b in bars))
    seam = abs(l[0] - l[-1]) + abs(r[0] - r[-1])
    print(f"  seam step {seam} (0 is perfect)")

    enc = encoder()
    pcm = interleave(l, r).tobytes()
    res = subprocess.run([enc, out, "2"], input=pcm)
    if res.returncode:
        print("adpcm_enc failed")
        return 1
    print(f"{out}: {os.path.getsize(out) / 1e6:.2f} MB")
    if wavout:
        wav(wavout + ".loop.wav", l, r, RATE)
        print(f"loop preview: {wavout}.loop.wav")
    return 0


if __name__ == "__main__":
    sys.exit(main())
