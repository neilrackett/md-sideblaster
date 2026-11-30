#!/usr/bin/env python3
# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Check the sound of SBEXIT.PRG and SBTEST.PRG (target/atarist/blaster/
# test), recorded from EmuMD by emu/sbtest.sh. SBTEST times every step
# with adlibDelay, so what is checked here is that the steps come out
# where it put them, relative to its first note: that is the stream's
# timing, end to end. Also the pitches, the OPL2's mono and the OPL3's
# stereo, and that SBEXIT's note stopped when SBEXIT ended.
#
#   emu/sbtest.py RECORDING.wav
import sys

import numpy as np
from scipy.io import wavfile

STEP = 0.005  # seconds an envelope point
TICK = 0.02   # SBTEST's music tick: a VBL


def env(x, sr):
    hop = int(sr * STEP)
    n = len(x) // hop
    return np.sqrt(np.mean(x[: n * hop].reshape(n, hop) ** 2, axis=1))


def pitch(x, sr):
    spec = np.abs(np.fft.rfft(x * np.hanning(len(x))))
    k = np.argmax(spec[1:]) + 1
    return k * sr / len(x)


def main():
    sr, x = wavfile.read(sys.argv[1])
    x = x.astype(float)
    left, right = x[:, 0], x[:, 1]
    el, er = env(left, sr), env(right, sr)
    loud = (el + er) > 200
    fails = 0

    def check(ok, what):
        nonlocal fails
        print(("PASS " if ok else "FAIL ") + what)
        if not ok:
            fails += 1

    def seg(t0, t1):
        a, b = int(t0 * sr), int(t1 * sr)
        return left[a:b], right[a:b]

    def onset(after, limit=4.0, last=0.1):
        """The first sound lasting `last` seconds, at or after `after`:
        not the click as the DMA starts, which Hatari's output filter
        turns into 30 ms of DC."""
        i0, need = int(after / STEP), int(last / STEP)
        for i in range(i0, min(len(loud), i0 + int(limit / STEP))):
            if loud[i:i + need].all():
                return i * STEP
        return None

    def quiet_from(t, need=0.15):
        """The start of the first stretch of `need` seconds of quiet."""
        i, run = int(t / STEP), 0
        while i < len(loud):
            run = 0 if loud[i] else run + 1
            if run * STEP >= need:
                return (i - run + 1) * STEP
            i += 1
        return None

    # SBEXIT's note, then quiet while SBTEST detects, then its A4.
    t_exit = onset(0.0, 60.0)
    if t_exit is None:
        print("FAIL no sound at all")
        return 1
    t_exit_end = quiet_from(t_exit)
    check(t_exit_end - t_exit < 1.0,
          f"SBEXIT's note stops when it ends ({t_exit_end - t_exit:.2f} s)")
    t0 = onset(t_exit_end + 0.3)
    print(f"     SBTEST's first note at {t0:.3f} s")

    # 0: A4, OPL2, both sides
    l, r = seg(t0 + 0.1, t0 + 0.4)
    f = pitch(l, sr)
    check(abs(f - 440) < 9, f"OPL2 A4 is 440 Hz ({f:.1f})")
    check(np.allclose(l, r), "OPL2 is the same on both sides")

    # 37 ticks: the drums, the first hit where the level jumps most
    exp = t0 + 37 * TICK
    e = el + er
    lo, hi = int((exp - 0.1) / STEP), int((exp + 0.1) / STEP)
    jump = e[lo + 1:hi + 1] - e[lo:hi]
    t_dr = (lo + 1 + int(np.argmax(jump))) * STEP
    check(abs(t_dr - exp) < 0.025,
          f"the drums start on time ({(t_dr - exp) * 1000:+.0f} ms)")
    l, r = seg(t_dr, t_dr + 1.0)
    check(np.mean(np.abs(l)) > 100, "the drums are heard")

    # 94 ticks: OPL3, A4 on the left only; 119: E5 on the right only
    for start, name, side, other, hz in (
            (94, "left", 0, 1, 440), (119, "right", 1, 0, 659)):
        exp = t0 + start * TICK
        lo = int((exp - 0.06) / STEP)
        hi = int((exp + 0.06) / STEP)
        e = (el, er)[side]
        rise = next((i for i in range(lo, hi) if e[i] > 600), None)
        got = rise * STEP if rise is not None else None
        check(got is not None and abs(got - exp) < 0.025,
              f"OPL3 {name} note on time ("
              f"{(got - exp) * 1000:+.0f} ms)" if got else
              f"OPL3 {name} note on time (not found)")
        l, r = seg(exp + 0.1, exp + 0.4)
        a, b = (l, r)[side], (l, r)[other]
        f = pitch(a, sr)
        check(abs(f - hz) < hz * 0.02, f"OPL3 {name}: {hz} Hz ({f:.1f})")
        db = 20 * np.log10((np.sqrt(np.mean(b ** 2)) + 1) /
                           (np.sqrt(np.mean(a ** 2)) + 1))
        check(db < -30, f"OPL3 {name} only ({db:.0f} dB on the other side)")

    print(f"SBTEST-SOUND {fails}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
