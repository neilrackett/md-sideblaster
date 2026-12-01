#!/bin/sh
# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# MD/SideBlaster's OPL on a plain ST, in Hatari with EmuMD (emu/emumd):
# SBEXIT.PRG opens the device and ends without closing it, then SBYM.PRG
# checks adlibOpenAs, plays the same music as the OPL's notes on the YM
# and as an 8 kHz stream through it, and measures what each costs the
# CPU (target/atarist/blaster/test/sbym.c); emu/sbymtest.py checks the
# recording. TOS= picks the TOS (default EmuMD's EmuTOS): one before 1.06,
# which has no cookie jar, checks the one the resident makes. Needs
# stcmd, mtools, ffmpeg and python3 with numpy and scipy.
#
#   emu/sbymtest.sh        (MDFW=.../tools/mdfw for another EmuMD)

set -eu
cd "$(dirname "$0")/.."
MDFW=${MDFW:-emu/emumd/tools/mdfw}

$MDFW build
env STCMD_NO_TTY=1 ST_WORKING_FOLDER="$PWD" stcmd make -s -C target/atarist/blaster >/dev/null

# Kept after the run, so a failure can be looked into.
WORK=build/emu-sbym
rm -rf "$WORK"
mkdir -p "$WORK"

mformat -i "$WORK/test.st" -f 720 -C ::
mmd -i "$WORK/test.st" ::AUTO
mcopy -i "$WORK/test.st" target/atarist/blaster/dist/SBEXIT.PRG ::AUTO/
mcopy -i "$WORK/test.st" target/atarist/blaster/dist/SBYM.PRG ::AUTO/

# emu/pads.txt connects a pad, so the terminal's countdown leaves for the
# desktop by itself and the floppy's AUTO folder runs. In real time: the
# notes are rendered only 40 ms ahead, which a fast-forwarded ST outruns
# (core 1 is a host thread, on the host's clock), and it would hear frames
# that are not there yet.
$MDFW run --headless --no-user-config --machine st ${TOS:+--tos "$TOS"} \
    --frames 2000 --timeout 600 \
    --log "$WORK/hatari.log" --record "$WORK/sb.avi" \
    -O "pads=$PWD/emu/pads.txt" -- --disk-a "$WORK/test.st" --conout 2 \
    --fast-forward off \
    > "$WORK/out.txt" 2>&1 || { tail -40 "$WORK/out.txt"; exit 1; }

tr -d '\r' < "$WORK/out.txt" | grep -E '^(PASS|FAIL|SBYM|SBEXIT)' | awk '!seen[$0]++'
grep -q 'SBYM-DONE 0' "$WORK/out.txt" || { echo "sbymtest: the ST's checks failed"; exit 1; }

ffmpeg -loglevel error -y -i "$WORK/sb.avi" -vn -ac 2 "$WORK/sb.wav"
python3 emu/sbymtest.py "$WORK/sb.wav"
