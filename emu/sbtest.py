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

from sbaudio import STEP, TICK, Recording, env, pitch, rise


def main():
    sr, x = wavfile.read(sys.argv[1])
    x = x.astype(float)
    left, right = x[:, 0], x[:, 1]
    el, er = env(left, sr), env(right, sr)
    rec = Recording((el + er) > 200)
    check, onset, quiet_from = rec.check, rec.onset, rec.quiet_from

    def seg(t0, t1):
        a, b = int(t0 * sr), int(t1 * sr)
        return left[a:b], right[a:b]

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
    rec.on_time("the drums start", t_dr, exp)
    l, r = seg(t_dr, t_dr + 1.0)
    check(np.mean(np.abs(l)) > 100, "the drums are heard")

    # 94 ticks: OPL3, A4 on the left only; 119: E5 on the right only
    for start, name, side, other, hz in (
            (94, "left", 0, 1, 440), (119, "right", 1, 0, 659)):
        exp = t0 + start * TICK
        rec.on_time(f"OPL3 {name} note", rise((el, er)[side] > 600, exp), exp)
        l, r = seg(exp + 0.1, exp + 0.4)
        a, b = (l, r)[side], (l, r)[other]
        f = pitch(a, sr)
        check(abs(f - hz) < hz * 0.02, f"OPL3 {name}: {hz} Hz ({f:.1f})")
        db = 20 * np.log10((np.sqrt(np.mean(b ** 2)) + 1) /
                           (np.sqrt(np.mean(a ** 2)) + 1))
        check(db < -30, f"OPL3 {name} only ({db:.0f} dB on the other side)")

    print(f"SBTEST-SOUND {rec.fails}")
    return 1 if rec.fails else 0


if __name__ == "__main__":
    sys.exit(main())
