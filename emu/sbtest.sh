#!/bin/sh
# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# MD/SideBlaster's OPL in Hatari, with EmuMD (emu/emumd), from the ST's
# side: SBEXIT.PRG opens the device and ends without closing it, then
# SBTEST.PRG checks detection, the levels and that SBEXIT was closed for
# it, and plays notes and drums timed with adlibDelay
# (target/atarist/blaster/test). The machine is an STE, whose DMA plays
# the OPL; emu/sbtest.py checks the recording. Needs stcmd, mtools,
# ffmpeg and python3 with numpy and scipy.
#
#   emu/sbtest.sh        (MDFW=.../tools/mdfw for another EmuMD)

set -eu
cd "$(dirname "$0")/.."
MDFW=${MDFW:-emu/emumd/tools/mdfw}

$MDFW build
env STCMD_NO_TTY=1 ST_WORKING_FOLDER="$PWD" stcmd make -s -C target/atarist/blaster >/dev/null

# Kept after the run, so a failure can be looked into.
WORK=build/emu-sbtest
rm -rf "$WORK"
mkdir -p "$WORK"

mformat -i "$WORK/test.st" -f 720 -C ::
mmd -i "$WORK/test.st" ::AUTO
mcopy -i "$WORK/test.st" target/atarist/blaster/dist/SBEXIT.PRG ::AUTO/
mcopy -i "$WORK/test.st" target/atarist/blaster/dist/SBTEST.PRG ::AUTO/

# emu/pads.txt connects a pad, so the terminal's countdown leaves for the
# desktop by itself and the floppy's AUTO folder runs.
$MDFW run --headless --no-user-config --frames 2500 --timeout 600 \
    --log "$WORK/hatari.log" --record "$WORK/sb.avi" \
    -O "pads=$PWD/emu/pads.txt" -- --disk-a "$WORK/test.st" --conout 2 \
    > "$WORK/out.txt" 2>&1 || { tail -40 "$WORK/out.txt"; exit 1; }

tr -d '\r' < "$WORK/out.txt" | grep -E '^(PASS|FAIL|SBTEST|SBEXIT)' | awk '!seen[$0]++'
grep -q 'SBTEST-DONE 0' "$WORK/out.txt" || { echo "sbtest: the ST's checks failed"; exit 1; }

ffmpeg -loglevel error -y -i "$WORK/sb.avi" -vn -ac 2 "$WORK/sb.wav"
python3 emu/sbtest.py "$WORK/sb.wav"
