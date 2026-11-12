#!/usr/bin/env python3
# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Run DMATEST under Hatari, with or without BLASTER, and relay its output.

Adapted from atarist-xpad's test/run-hatari.py. Both programs go in the
AUTO folder of a floppy image, BLASTER first, because TOS 1.02 cannot
autostart a program from the desktop (Hatari's --auto needs 1.04) and
because a floppy keeps AUTO in the order the files were copied. DMATEST
ends with "DMATEST-DONE <failures>"; this waits for that line and exits
with the count.

    run-hatari.py --machine st --tos tos102uk.img          # ST + BLASTER
    run-hatari.py --machine ste --tos tos162uk.img --no-tsr  # the reference
    run-hatari.py --matrix                                  # all of them

The CPU is pinned to a cycle-exact 68000: the decoder depends on the
68000's bus error frame, and the default Hatari config here is a Mega
STE. A HOME of its own keeps the user's config out. $HATARI
names the emulator and $TOS_DIR the folder of TOS images if the guesses
are wrong. --record FILE.wav captures the sound from the first PASS
line to the end of the Microwire test, for listening to: the
single-shot tests at each rate, then the loop, latch and Timer A tests,
then 0.3 s at 0 dB and 0.3 s at -12 dB.
"""

import argparse
import glob
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading

HERE = os.path.dirname(os.path.abspath(__file__))
DIST = os.path.join(HERE, "..", "dist")
TIMEOUT = 180  # seconds of wall clock without output before giving up
SENTINEL = "DMATEST-DONE"

HATARI_GUESSES = [
    "/Applications/Hatari.app/Contents/MacOS/hatari",
    "/usr/local/bin/hatari",
    "/opt/homebrew/bin/hatari",
]

TOS_DIR_GUESSES = [
    os.path.join(HERE, "..", "..", "..", "..", "..", "atarist-chorensha",
                 "tmp", "tos"),
    os.path.join(HERE, "..", "..", "..", "..", "..", "atarist-rott", "tmp",
                 "tos"),
]

EMUTOS_GLOBS = [
    "~/.cache/emumd/emutos-256k-*/etos256uk.img",
    "~/Downloads/emutos-256k-*/etos256uk.img",
]

INSTALLED = "STE DMA sound on $FF8900"

# name, machine, TOS image, BLASTER in AUTO, warm reset and run again,
# a line BLASTER must print, the DMATEST failure count expected, and
# what else goes in AUTO: "hide" runs SNDCLR first to hide the DMA sound
# from _SND, "twice" runs BLASTER a second time
MATRIX = [
    # no cookie jar: BLASTER makes one, and a warm reset must not leave
    # _p_cookies pointing at it, or the second boot says "Already installed"
    ("ST, TOS 1.02, warm reset", "st", "tos102uk.img", True, True,
     INSTALLED, 0, ""),
    ("ST, TOS 1.04, BLASTER run twice", "st", "tos104uk.img", True, False,
     "Already installed", 0, "twice"),
    ("ST, EmuTOS", "st", "emutos", True, False, INSTALLED, 0, ""),
    ("STE, TOS 1.62 (reference)", "ste", "tos162uk.img", False, False,
     None, 0, ""),
    ("STE, TOS 1.62: _SND stops BLASTER", "ste", "tos162uk.img", True,
     False, "_SND already reports DMA sound", 0, ""),
    # With _SND hiding it, only the probe can tell. DMATEST then fails its
    # cookie check, which is the one failure expected.
    ("STE, TOS 1.62: the probe stops BLASTER", "ste", "tos162uk.img", True,
     False, "This machine has DMA sound", 1, "hide"),
]


def find_hatari():
    if os.environ.get("HATARI"):
        return os.environ["HATARI"]
    for path in HATARI_GUESSES:
        if os.path.isfile(path) and os.access(path, os.X_OK):
            return path
    return shutil.which("hatari")


def find_tos(name):
    if os.path.isfile(name):
        return name
    if name == "emutos":
        for pattern in EMUTOS_GLOBS:
            hits = sorted(glob.glob(os.path.expanduser(pattern)))
            if hits:
                return hits[0]
        return None
    dirs = [os.environ["TOS_DIR"]] if os.environ.get("TOS_DIR") else []
    for folder in dirs + TOS_DIR_GUESSES:
        path = os.path.join(folder, name)
        if os.path.isfile(path):
            return os.path.normpath(path)
    return None


def make_floppy(folder, tsr, hide_dma=False, twice=False):
    image = os.path.join(folder, "test.st")
    programs = ((["SNDCLR.PRG"] if hide_dma else []) +
                (["BLASTER.PRG"] if tsr else []) +
                (["BLASTER.PRG:BLAST2.PRG"] if twice else []) +
                ["DMATEST.PRG"])
    subprocess.run(["mformat", "-i", image, "-f", "720", "-C", "::"],
                   check=True)
    subprocess.run(["mmd", "-i", image, "::AUTO"], check=True)
    for entry in programs:
        name, _, as_name = entry.partition(":")
        path = os.path.join(DIST, name)
        if not os.path.isfile(path):
            sys.exit("no %s: build it first with make blaster" % path)
        subprocess.run(["mcopy", "-i", image, path,
                        "::AUTO/" + (as_name or name)], check=True)
    return image


def run(machine, tos, tsr, record=None, quiet=False, reset=False,
        expect=None, hide_dma=False, twice=False):
    """Boot, wait for the sentinel, return the failure count (or 2).

    With reset, warm-reset once DMATEST is done and run it all again: the
    second count is the one returned. With expect, BLASTER must print a
    line starting so on every boot, or the result is 2."""
    hatari = find_hatari()
    if not hatari:
        sys.exit("Hatari not found. Install it, or set $HATARI.")

    with tempfile.TemporaryDirectory() as tmp:
        image = make_floppy(tmp, tsr, hide_dma, twice)
        config = os.path.join(tmp, "hatari.cfg")
        fifo = os.path.join(tmp, "fifo") if record or reset else None

        with open(config, "w") as f:
            if record:
                f.write("[Sound]\nbEnableSound = TRUE\nnPlaybackFreq = 44100\n"
                        "szYMCaptureFileName = %s\n" % os.path.abspath(record))

        cmd = [
            hatari,
            "--configfile", config,
            "--machine", machine,
            "--cpulevel", "0", "--cpuclock", "8",
            "--compatible", "on", "--cpu-exact", "on",
            "--tos", tos,
            "--memsize", "1",
            "--disk-a", image,
            "--conout", "2",
            "--sound", "44100" if record else "off",
            "--fast-boot", "on",
            "--fast-forward", "off" if record else "on",
            "--confirm-quit", "off",
            "--log-level", "error",
        ]
        if fifo:
            cmd += ["--cmd-fifo", fifo]

        # HOME too: --configfile only adds to the user's own config, and
        # that one sets up a hard disk and a Mega STE.
        env = dict(os.environ, HOME=tmp, SDL_VIDEODRIVER="dummy",
                   SDL_AUDIODRIVER="dummy")

        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, env=env)
        lines = queue.Queue()

        def reader():
            for raw in proc.stdout:
                lines.put(raw.decode("latin-1", "replace").rstrip("\r\n"))
            lines.put(None)

        threading.Thread(target=reader, daemon=True).start()

        recording = False
        boots = 1 + reset
        seen = 0

        def shortcut(name):
            with open(fifo, "w") as f:
                f.write("hatari-shortcut %s\n" % name)

        rc = None
        try:
            while True:
                try:
                    line = lines.get(timeout=TIMEOUT)
                except queue.Empty:
                    print("timed out after %ds with no verdict" % TIMEOUT)
                    rc = 2
                    break
                if line is None:
                    break
                # Hatari's own chatter; the ST's console is what matters
                if line.startswith(("INFO :", "WARN :", "ERROR:", "TODO :")) \
                        or "ApplePersistence" in line:
                    continue
                if not quiet or line.startswith(("FAIL", "BENCH", SENTINEL,
                                                 "STE DMA", "Not ", "This ",
                                                 "_SND", "Already", "No ")):
                    print(line)
                if expect and line.startswith(expect):
                    seen += 1
                if record and line.startswith("PASS cookie") \
                        and not recording:
                    shortcut("recsound")
                    recording = True
                if record and recording and line.startswith(
                        ("PASS microwire", "FAIL microwire")):
                    shortcut("recsound")
                    recording = False
                if line.startswith(SENTINEL):
                    rc = int(line.split()[1])
                    boots -= 1
                    if not boots:
                        break
                    print("--- warm reset")
                    shortcut("warmreset")
        finally:
            proc.kill()
            proc.wait()

    if rc is None:
        print("emulator exited before reporting a verdict")
        rc = 2
    if expect and seen != 1 + reset:
        print("expected \"%s...\" on each of %d boots, saw it %d times"
              % (expect, 1 + reset, seen))
        rc = 2
    return rc


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--machine", default="st")
    ap.add_argument("--tos", default="tos104uk.img")
    ap.add_argument("--no-tsr", action="store_true")
    ap.add_argument("--record", metavar="WAV")
    ap.add_argument("--matrix", action="store_true")
    args = ap.parse_args()

    if not args.matrix:
        tos = find_tos(args.tos)
        if not tos:
            sys.exit("TOS image %s not found; set $TOS_DIR" % args.tos)
        return 1 if run(args.machine, tos, not args.no_tsr, args.record) else 0

    results = []
    for name, machine, tos_name, tsr, reset, expect, want, extra in MATRIX:
        tos = find_tos(tos_name)
        print("\n=== %s" % name)
        if not tos:
            print("SKIP: %s not found; set $TOS_DIR" % tos_name)
            results.append((name, None))
            continue
        rc = run(machine, tos, tsr, quiet=True, reset=reset, expect=expect,
                 hide_dma=extra == "hide", twice=extra == "twice")
        results.append((name, rc == want))

    print("\n=== Summary")
    bad = 0
    for name, ok in results:
        verdict = "skipped" if ok is None else "ok" if ok else "FAILED"
        print("%-45s %s" % (name, verdict))
        bad += ok is False
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
