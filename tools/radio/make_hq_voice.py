#!/usr/bin/env python3
"""The team principal at headquarters: the ElevenLabs lines he speaks in the office, cut and levelled
into the game's clips.

He only speaks at headquarters (src/walk.cpp, src/menu.cpp): the welcome as you walk in, a word for
each class as you look at its model car, the class once it is picked, and the two monitors (the records
board and the team's history).

usage: make_hq_voice.py DATA/sfx welcome=take.mp3 hyper=take.mp3 ...    (one take per line)
writes DATA/sfx/hq_<name>.raw (ULW1: 8-bit mu-law, mono 22050 Hz, like the setup engineer's clips)

The takes were generated with ElevenLabs text to speech (eleven_multilingual_v2, the "George" voice,
JBFqnCBsd6RMkjVDRZzb), one call per line, so no line times are needed: LINES has the words each clip
was made from. NOTHING here is radio-filtered -- he is in the room, not on the pit radio.
"""
import os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_radio as R

# what each clip says (the words the takes were generated from, in order)
LINES = {
    "welcome": "Welcome back. Everything's ready — the two cars are on the desk.",
    "hyper": "Hypercar. Our fastest programme — hybrid power, and a whole season in front of you.",
    "gt3": "GT3. Production-based, and the closest racing on the grid.",
    "chosen": "Right. Let's give the crew something to work with.",
    "records": "The records board. Our best laps, class by class.",
    "history": "The team's history. Every season we've run in this class.",
    "nocareer": "We haven't run a season in this class yet.",
}


def ffmpeg():
    """the ffmpeg to decode the takes: the system's, else imageio-ffmpeg's own binary"""
    from shutil import which
    exe = which("ffmpeg")
    if exe:
        return exe
    import imageio_ffmpeg
    return imageio_ffmpeg.get_ffmpeg_exe()


def load(path):
    import subprocess
    raw = subprocess.run([ffmpeg(), "-v", "error", "-i", path, "-ac", "1", "-ar", str(R.SR), "-f", "s16le", "-"],
                         check=True, capture_output=True).stdout
    return np.frombuffer(raw, np.int16).astype(np.float32) / 32768.0


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    out = sys.argv[1]
    for a in sys.argv[2:]:
        name, take = a.split("=", 1)
        if name not in LINES:
            sys.exit(f"{name}: no such line (one of {', '.join(LINES)})")
        x = load(take)
        y = R.band(x, 70, 10000, 2)                       # just tidy the ends of the band; no radio
        y = R.fade(y.astype(np.float32), 6)
        y = y / max(1e-6, np.max(np.abs(y))) * 0.85       # every line as loud as the next
        with open(os.path.join(out, f"hq_{name}.raw"), "wb") as f:
            f.write(R.ulaw((np.clip(y, -1, 1) * 32767).astype("<i2"), R.SR))
        print(f"  hq_{name:10s} {len(x) / R.SR:4.1f} s  {LINES[name]}")


if __name__ == "__main__":
    main()
