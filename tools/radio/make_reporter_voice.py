#!/usr/bin/env python3
"""The career's pit-lane reporter (interview.cpp): cut her ElevenLabs take (voice Sarah, EXAVITQu4vr4xnSDxMaL,
eleven_v4, the lines below in order with [long pause] between) into clips.
usage: make_reporter_voice.py take.mp3 DATA/sfx      writes DATA/sfx/iv_<line>.raw (ULW1, mono 22050 Hz)"""
import os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_radio as R

LINES = ["hello", "q_win", "q_podium", "q_points", "q_back", "q_dnf", "q_rain", "q_long", "q_team", "q_next",
         "r_good", "r_bold", "r_down", "bye"]


def main():
    take, out = sys.argv[1], sys.argv[2]
    times = None
    if "@" in take: take, times = take.split("@", 1)
    x = R.load(take)
    clips = R.cut_at(x, times, len(LINES)) if times else R.segments(x, len(LINES))
    if len(clips) != len(LINES): sys.exit(f"found {len(clips)} lines, want {len(LINES)}: cut with take.mp3@times.txt")
    for name, c in zip(LINES, clips):
        y = R.band(c, 80, 10000, 2)
        y = R.fade(y.astype(np.float32), 6)
        y = y / max(1e-6, np.max(np.abs(y))) * 0.85
        with open(os.path.join(out, f"iv_{name}.raw"), "wb") as f:
            f.write(R.ulaw((np.clip(y, -1, 1) * 32767).astype("<i2"), R.SR))
        print(f"  iv_{name:10s} {len(c) / R.SR:4.1f} s")


if __name__ == "__main__":
    main()
