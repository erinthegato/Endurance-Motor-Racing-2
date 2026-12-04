#!/usr/bin/env python3
"""Small sounds made in code (no recordings): the headquarters stairs and the R&D simulator's gates.

usage: make_ui_sfx.py DATA/sfx            (the Vita set: ULW1, 22050 Hz)
       make_ui_sfx.py --hq PC/sfx       (the PC and the PS3: 'PCM1', 16-bit 44100 Hz -- the same recipes,
                                         made at the full rate; read before DATA/sfx)
writes (ULW1: 8-bit mu-law, mono 22050 Hz, like the other short clips):
  hq_stairs_down.raw  eight footsteps going down a flight (hard soles on a stone stair, a little room echo)
  hq_stairs_up.raw    the same going up (a touch slower, the last steps heavier)
  sim_gate.raw        a gate driven through: a bright two-note chime
  sim_miss.raw        a gate missed: a short low buzz
  step_1..3.raw       one footstep on a hard floor (concrete: the garages, the R&D building), three takes
  stepsoft_1..3.raw   on the headquarters' office floor: muffled, no click
  steptar_1..3.raw    on the pit lane's tarmac: a grittier scuff
Every sound is made from a fixed random seed, so running it again writes the same files.
"""
import os, sys, struct
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "radio"))
import make_radio as R

HQ = "--hq" in sys.argv
SR = 44100 if HQ else 22050


def lowpass(x, cutoff):
    """one-pole low-pass"""
    a = np.exp(-2 * np.pi * cutoff / SR)
    y = np.zeros_like(x); s = 0.0
    for i, v in enumerate(x):
        s = (1 - a) * v + a * s
        y[i] = s
    return y


def step(rng, heavy=1.0, bright=1.0):
    """one footstep: the heel's thump (a low decaying tone) and the sole's scuff (filtered noise)"""
    n = int(0.16 * SR)
    t = np.arange(n) / SR
    thump = np.sin(2 * np.pi * (95 + rng.uniform(-8, 8)) * t) * np.exp(-t * 38) * 0.9 * heavy
    click = lowpass(rng.standard_normal(n), 2600 * bright) * np.exp(-t * 70) * 0.7
    scuff = lowpass(rng.standard_normal(n), 1200) * np.exp(-((t - 0.035) ** 2) / 0.0004) * 0.25
    return thump + click + scuff


def soft_step(rng, heavy=1.0):
    """an office floor: the thump, rounder and lower, the click filtered right down"""
    n = int(0.14 * SR); t = np.arange(n) / SR
    thump = np.sin(2 * np.pi * (80 + rng.uniform(-6, 6)) * t) * np.exp(-t * 30) * 0.8 * heavy
    pad = lowpass(lowpass(rng.standard_normal(n), 700), 900) * np.exp(-t * 45) * 0.9
    return thump + pad


def tarmac_step(rng, heavy=1.0):
    """tarmac: the heel, then grit under the sole (a longer, brighter scuff)"""
    n = int(0.16 * SR); t = np.arange(n) / SR
    thump = np.sin(2 * np.pi * (100 + rng.uniform(-8, 8)) * t) * np.exp(-t * 42) * 0.7 * heavy
    grit = (rng.standard_normal(n) - lowpass(rng.standard_normal(n), 900)) * np.exp(-((t - 0.05) ** 2) / 0.0012) * 0.35
    click = lowpass(rng.standard_normal(n), 3200) * np.exp(-t * 80) * 0.5
    return thump + grit + click


def stairs(rng, up):
    """eight steps on a flight: going down they quicken a little, going up they slow and land harder"""
    total = np.zeros(int(2.4 * SR))
    at = 0.04
    for k in range(8):
        gap = (0.26 + k * 0.004) if up else (0.25 - k * 0.006)
        heavy = (0.8 + k * 0.03) if up else (1.0 - k * 0.03)
        s = step(rng, heavy, 0.9 + 0.05 * (k % 2))
        i = int(at * SR)
        total[i:i + len(s)] += s[:len(total) - i]
        at += gap + rng.uniform(-0.012, 0.012)
    # a small stairwell: two faint early echoes
    out = total.copy()
    for d, g in ((0.031, 0.22), (0.067, 0.12)):
        k = int(d * SR); out[k:] += total[:-k] * g
    return out[:int((at + 0.25) * SR)]


def chime():
    """two notes a fifth apart, the second after the first, each with a soft attack and a ring"""
    n = int(0.42 * SR); t = np.arange(n) / SR
    out = np.zeros(n)
    for f, start, g in ((1318.5, 0.0, 0.55), (1975.5, 0.07, 0.5)):
        tt = np.clip(t - start, 0, None)
        env = np.where(t >= start, (1 - np.exp(-tt * 400)) * np.exp(-tt * 9), 0)
        out += (np.sin(2 * np.pi * f * tt) + 0.25 * np.sin(2 * np.pi * 2 * f * tt)) * env * g
    return out


def buzz():
    """a short low buzz (a square-ish tone with a fast fade)"""
    n = int(0.22 * SR); t = np.arange(n) / SR
    tone = np.tanh(3 * np.sin(2 * np.pi * 140 * t)) * 0.5 + np.tanh(3 * np.sin(2 * np.pi * 147 * t)) * 0.3
    return lowpass(tone, 1800) * np.exp(-t * 14) * np.minimum(1, t * 300)


def write(out, name, y, level=0.85):
    y = y / max(1e-6, np.max(np.abs(y))) * level
    with open(os.path.join(out, name + ".raw"), "wb") as f:
        if HQ:   # 'PCM1', u32 rate, u32 samples, 16-bit little-endian samples
            pcm = np.round(np.clip(y, -1, 1) * 32767).astype("<i2")
            f.write(b"PCM1" + struct.pack("<II", SR, len(pcm)) + pcm.tobytes())
        else:
            f.write(R.ulaw((np.clip(y, -1, 1) * 32767).astype("<i2"), SR))
    print(f"  {name:16s} {len(y) / SR:4.2f} s")


def main():
    args = [a for a in sys.argv[1:] if a != "--hq"]
    if not args:
        sys.exit(__doc__)
    out = args[0]
    os.makedirs(out, exist_ok=True)
    rng = np.random.default_rng(2027)
    # (the stairs are gone: their two sounds are not written any more, but still made, so the random numbers
    # the sounds after them get stay as they were)
    stairs(rng, False)
    stairs(rng, True)
    write(out, "sim_gate", chime(), 0.7)
    write(out, "sim_miss", buzz(), 0.6)
    for k in range(3):
        s = step(rng, 0.85 + 0.1 * k, 0.95 + 0.05 * k)
        write(out, f"step_{k + 1}", s[:int(0.14 * SR)], 0.8)
    for k in range(3):
        write(out, f"stepsoft_{k + 1}", soft_step(rng, 0.85 + 0.1 * k), 0.7)
    for k in range(3):
        write(out, f"steptar_{k + 1}", tarmac_step(rng, 0.85 + 0.1 * k)[:int(0.15 * SR)], 0.75)


if __name__ == "__main__":
    main()
