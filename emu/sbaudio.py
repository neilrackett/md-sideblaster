# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# What emu/sbtest.py and emu/sbymtest.py share: a recording's loudness a
# STEP at a time, where its sounds start and stop, a pitch to a fraction
# of an FFT bin, and the PASS and FAIL lines.

import numpy as np
from scipy import signal

STEP = 0.005  # seconds an envelope point
TICK = 0.02   # the test programs' music tick: a VBL


def env(x, sr):
    """The loudness a STEP at a time, DC aside (a YM held at a level is
    silent), with each point exactly STEP apart: a whole-sample hop at
    44.1 kHz drifted 40 ms in 20 s. The high-pass runs one way, since
    forwards and backwards it rang ahead of a bass drum's start."""
    x = signal.sosfilt(signal.butter(2, 20, "highpass", fs=sr,
                                     output="sos"), x)  # one way: no ringing before an onset
    w = int(sr * STEP)
    starts = (np.arange(int(len(x) / (sr * STEP)) - 1) * sr * STEP).astype(int)
    sq = np.concatenate(([0.0], np.cumsum(x * x)))
    return np.sqrt((sq[starts + w] - sq[starts]) / w)


def pitch(x, sr):
    """The strongest frequency, to a fraction of a bin: the spectrum
    zero-padded eight times, and a parabola through the peak's log."""
    n = len(x) * 8
    spec = np.abs(np.fft.rfft(x * np.hanning(len(x)), n)) + 1e-9
    k = int(np.argmax(spec[1:])) + 1
    a, b, c = np.log(spec[k - 1:k + 2])
    k += 0.5 * (a - c) / (a - 2 * b + c)
    return k * sr / n


def rise(mask, exp, within=0.06):
    """The first point within `within` seconds of `exp` where `mask`
    (a point a STEP) holds, in seconds, or None."""
    lo, hi = int((exp - within) / STEP), int((exp + within) / STEP)
    i = next((i for i in range(lo, hi) if mask[i]), None)
    return i * STEP if i is not None else None


class Recording:
    """Where a recording is loud (`loud`, a point a STEP), and the checks
    made against it."""

    def __init__(self, loud):
        self.loud = loud
        self.fails = 0

    def check(self, ok, what):
        print(("PASS " if ok else "FAIL ") + what)
        if not ok:
            self.fails += 1

    def onset(self, after, limit=6.0, last=0.1):
        """The first sound lasting `last` seconds, at or after `after`:
        not a click, such as the DMA's start, which Hatari's output
        filter turns into 30 ms of DC."""
        i0, need = int(after / STEP), int(last / STEP)
        for i in range(i0, min(len(self.loud), i0 + int(limit / STEP))):
            if self.loud[i:i + need].all():
                return i * STEP
        return None

    def quiet_from(self, t, need=0.15):
        """The start of the first stretch of `need` seconds of quiet, or
        the recording's end."""
        i, run = int(t / STEP), 0
        while i < len(self.loud):
            run = 0 if self.loud[i] else run + 1
            if run * STEP >= need:
                return (i - run + 1) * STEP
            i += 1
        return len(self.loud) * STEP

    def on_time(self, what, got, exp, within=0.025):
        """`got` (or None) was meant to be at `exp`."""
        if got is None:
            self.check(False, f"{what} on time (not found)")
        else:
            self.check(abs(got - exp) < within,
                       f"{what} on time ({(got - exp) * 1000:+.0f} ms)")
