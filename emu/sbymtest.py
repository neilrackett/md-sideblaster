#!/usr/bin/env python3
# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Checks emu/sbymtest.sh's recording of SBYM.PRG on a plain ST: the same
# music twice, as the OPL's notes on the YM and then as an 8 kHz stream
# through it (target/atarist/blaster/test/sbym.c says what and when).
# The notes' pitches and the drums' and second note's timing, from each
# section's first note; and a stream's pitch to a tenth of a hertz,
# because a stream that loses Timer A interrupts plays slow, and flat.
#
#   python3 emu/sbymtest.py build/emu-sbym/sb.wav

import sys

import numpy as np
from scipy.io import wavfile

from sbaudio import TICK, Recording, env, pitch, rise


def main():
    sr, x = wavfile.read(sys.argv[1])
    x = x.astype(float)
    mono = x[:, 0] if x.ndim > 1 else x
    rec = Recording(env(mono, sr) > 200)
    check, onset, quiet_from = rec.check, rec.onset, rec.quiet_from

    def seg(t0, t1):
        return mono[int(t0 * sr):int(t1 * sr)]

    t_exit = onset(0.0, 60.0)
    if t_exit is None:
        print("FAIL nothing was heard")
        print("SBYM-SOUND 1")
        return 1
    t_exit_end = quiet_from(t_exit)
    check(t_exit_end - t_exit < 0.8,
          f"the child's note stops when it ends ({t_exit_end - t_exit:.2f} s)")

    t = t_exit_end + 0.05
    for name, exact in (("notes", 1.0), ("8 kHz stream", 0.1)):
        t0 = onset(t)
        if t0 is None:
            check(False, f"{name}: heard")
            break
        print(f"     {name}: first note at {t0:.3f} s")
        for note, start, hz in (("A4", 0, 440.0), ("E5", 37, 659.3)):
            exp = t0 + start * TICK
            if start:
                rec.on_time(f"{name}: {note}", rise(rec.loud, exp), exp, 0.03)
            f = pitch(seg(exp + 0.05, exp + 0.45), sr)
            check(abs(f - hz) < hz * 0.02 and abs(f - hz) < exact * 4,
                  f"{name}: {note} at {f:.1f} Hz ({hz:.1f})")
        exp = t0 + 74 * TICK
        rec.on_time(f"{name}: the drums", rise(rec.loud, exp), exp, 0.03)
        check(np.mean(np.abs(seg(exp, exp + 1.0))) > 100, f"{name}: the drums heard")
        t = quiet_from(exp + 1.0) + 0.05
        if name != "notes":
            # 141 ticks in: 5 kHz, which an 8 kHz stream cannot carry. The
            # low-pass should leave next to nothing; folded back, it would
            # be at 2.98 kHz and about as loud as a note.
            exp = t0 + 141 * TICK
            a4 = np.std(seg(t0 + 0.05, t0 + 0.45))
            hi = seg(exp + 0.05, exp + 0.45)
            db = 20 * np.log10((np.std(hi) + 1) / a4)
            check(db < -30, f"{name}: a 5 kHz note is filtered out "
                  f"({db:.0f} dB against A4, strongest at {pitch(hi, sr):.0f} Hz)")

    print(f"SBYM-SOUND {rec.fails}")
    return 1 if rec.fails else 0


if __name__ == "__main__":
    sys.exit(main())
