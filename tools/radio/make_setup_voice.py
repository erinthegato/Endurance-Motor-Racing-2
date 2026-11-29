#!/usr/bin/env python3
"""The setup engineer (a different person from the race engineer, in the garage -- no radio): cut her
ElevenLabs take (flow "EMR2 setup engineer", voice Alice, the lines below in order with pauses) into clips.
usage: make_setup_voice.py take.mp3 DATA/sfx      writes DATA/sfx/setup_<line>.raw (ULW1, mono 22050 Hz)
       make_setup_voice.py setup2=take2.mp3 DATA/sfx   the second take (LINES2)"""
import os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_radio as R

LINES = ["greet", "need_laps", "balanced", "gear_longer", "gear_shorter", "wing_more", "wing_less",
         "susp_softer", "susp_stiffer", "bias_rear", "bias_fwd", "tyre_harder", "tyre_softer",
         "under_entry", "over_exit", "applied", "anything"]
# a second take (setup2=<take>): the rule for clean laps, and the lead-in to her strategy (the numbers are subtitles)
LINES2 = ["need_rule", "strategy"]


def main():
    # make_setup_voice.py take.mp3 DATA/sfx            the main take (LINES)
    # make_setup_voice.py setup2=take2.mp3 DATA/sfx    the second take (LINES2)
    take, out = sys.argv[1], sys.argv[2]
    names = LINES
    if take.startswith("setup2="): take, names = take[len("setup2="):], LINES2
    times = None
    if "@" in take: take, times = take.split("@", 1)       # take.mp3@times.txt: cut at given line times
    clips = R.cut_at(R.load(take), times, len(names)) if times else R.segments(R.load(take), len(names))
    for name, x in zip(names, clips):
        y = R.band(x, 70, 10000, 2)                       # just tidy the ends of the band; no radio
        y = R.fade(y.astype(np.float32), 6)
        y = y / max(1e-6, np.max(np.abs(y))) * 0.85
        with open(os.path.join(out, f"setup_{name}.raw"), "wb") as f:
            f.write(R.ulaw((np.clip(y, -1, 1) * 32767).astype("<i2"), R.SR))
        print(f"  setup_{name:14s} {len(x) / R.SR:4.1f} s")


if __name__ == "__main__":
    main()
