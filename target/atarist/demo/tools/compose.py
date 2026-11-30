#!/usr/bin/env python3
# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
#
# "Orb", the demo's music: an original trance track for an OPL3, written
# here as notes and turned into the register stream the demo's player
# sends through MD/SideBlaster's API (src/player.c), one bar a pattern.
#
#   compose.py OUT.h
#
# The stream is bytes:
#   rr vv   write vv to register rr ($00-$F5) of the current bank
#   F8 n    n time units pass (a unit is 250 us)
#   F9 h l  (h << 8 | l) units pass
#   FA      bank 0 from here on, FB bank 1
#   FF      the end of the pattern
# A pattern starts in bank 0. Identical bars are stored once.
#
# 125 BPM in 4/4: a sixteenth is 120 ms, 480 units; a bar is 7680.
# The chords are Am, F, C, G, a bar each. Channels: bank 0's 0-2 the
# chords on the left, 3-4 the arpeggio's left and right, 5 the echo's
# left, 6-8 the drums (rhythm mode); bank 1's 0-2 (9-11) the chords on
# the right, a shade sharp, 3 the bass, 4 the lead, 5 the echo's right.
import math
import sys

UNIT_US = 250
STEP = 480            # units a sixteenth
BAR = 16 * STEP
OPL_RATE = 49716.0

OPS = [0, 1, 2, 8, 9, 10, 16, 17, 18]  # a channel's modulator offset


def fnum_block(midi):
    f = 440.0 * 2 ** ((midi - 69) / 12.0)
    for block in range(8):
        fn = round(f * (1 << (20 - block)) / OPL_RATE)
        if fn < 1024:
            return fn, block
    return 1023, 7


def freq_regs(f):
    """F-number and block for a frequency in Hz."""
    for block in range(8):
        fn = round(f * (1 << (20 - block)) / OPL_RATE)
        if fn < 1024:
            return fn, block
    return 1023, 7


def op(mult=1, tl=0, ar=15, dr=0, sl=0, rr=15, ws=0, am=0, vib=0, egt=1,
       ksr=0, ksl=0):
    return dict(mult=mult, tl=tl, ar=ar, dr=dr, sl=sl, rr=rr, ws=ws, am=am,
                vib=vib, egt=egt, ksr=ksr, ksl=ksl)


def inst(mod, car, fb=0, cnt=0):
    return dict(mod=mod, car=car, fb=fb, cnt=cnt)


# ---- the instruments --------------------------------------------------
PAD = inst(op(mult=1, tl=34, ar=5, dr=2, sl=3, rr=5, vib=1, ws=1),
           op(mult=1, tl=4, ar=5, dr=1, sl=2, rr=5, vib=1), fb=3)
STAB = inst(op(mult=2, tl=26, ar=15, dr=5, sl=6, rr=7, ws=1, egt=0),
            op(mult=1, tl=5, ar=15, dr=5, sl=5, rr=7, egt=0), fb=4)
ARP = inst(op(mult=1, tl=30, ar=15, dr=6, sl=8, rr=6, egt=0),
           op(mult=2, tl=8, ar=15, dr=6, sl=7, rr=6, ws=2, egt=0), fb=3)
BASS = inst(op(mult=1, tl=22, ar=15, dr=3, sl=4, rr=9),
            op(mult=1, tl=3, ar=15, dr=3, sl=3, rr=9), fb=6)
LEAD = inst(op(mult=1, tl=24, ar=15, dr=1, sl=2, rr=6, vib=1),
            op(mult=1, tl=3, ar=14, dr=1, sl=2, rr=6, vib=1), fb=5)
ECHO = inst(LEAD["mod"], dict(LEAD["car"], tl=13), fb=5)
# The drums, rhythm mode: the bass drum is channel 6's two operators, the
# hi-hat and snare channel 7's, the tom and cymbal channel 8's.
KICK = inst(op(mult=1, tl=14, ar=15, dr=8, sl=15, rr=8, egt=0),
            op(mult=1, tl=2, ar=15, dr=5, sl=15, rr=5, egt=0), fb=4)
HAT_OP = op(mult=1, tl=6, ar=15, dr=9, sl=15, rr=9, egt=0)
SNARE_OP = op(mult=1, tl=0, ar=15, dr=7, sl=15, rr=7, egt=0)
CYM_OP = op(mult=1, tl=4, ar=15, dr=5, sl=15, rr=5, egt=0)
TOM_OP = op(mult=1, tl=63, ar=15, dr=6, sl=15, rr=6, egt=0)

# ---- the score ----------------------------------------------------------
CHORDS = [  # (pad voicing, bass root, arpeggio tones)
    ([57, 60, 64], 33, [57, 60, 64]),   # Am
    ([57, 60, 65], 29, [53, 57, 60]),   # F
    ([55, 60, 64], 36, [55, 60, 64]),   # C
    ([55, 59, 62], 31, [55, 59, 62]),   # G
]
LEAD_BARS = [  # (note, sixteenths)
    [(81, 2), (76, 1), (81, 1), (84, 2), (83, 2), (81, 2), (76, 2), (79, 2),
     (76, 2)],
    [(77, 2), (72, 1), (77, 1), (81, 2), (79, 2), (77, 2), (72, 2), (76, 2),
     (72, 2)],
    [(76, 2), (72, 1), (76, 1), (79, 2), (77, 2), (76, 2), (72, 2), (74, 2),
     (76, 2)],
    [(74, 2), (71, 1), (74, 1), (79, 2), (81, 2), (79, 2), (74, 2), (71, 4)],
]
ARP_SHAPE = [0, 1, 2, 3, 2, 1, 0, 1, 2, 3, 2, 1, 0, 1, 2, 3]

# The sections: bars, and what plays.
SECTIONS = [
    ("intro", 8, {"pad", "arp_late", "hat_late"}),
    ("build", 8, {"pad_soft", "kick", "bass", "hat", "clap_late", "arp",
                  "roll_last"}),
    ("drop", 16, {"kick", "bass", "hat", "ohat", "clap", "stab", "lead",
                  "crash"}),
    ("break", 8, {"pad", "lead_soft", "arp", "roll_last"}),
    ("drop2", 16, {"kick", "bass", "hat", "ohat", "clap", "stab", "lead",
                   "arp", "crash"}),
    ("outro", 8, {"kick_early", "bass_early", "hat", "pad"}),
]


class Bar:
    def __init__(self):
        self.ev = []  # (time, order, bank, reg, val)
        self.n = 0

    def w(self, t, bank, reg, val):
        self.ev.append((t, self.n, bank, reg, val & 0xFF))
        self.n += 1

    def patch(self, t, bank, ch, ins, pan, tl_add=0):
        m, c = OPS[ch], OPS[ch] + 3
        for o, p in ((m, ins["mod"]), (c, ins["car"])):
            tl = p["tl"]
            if o == c or ins["cnt"]:
                tl = min(63, tl + tl_add)
            self.w(t, bank, 0x20 + o, p["am"] << 7 | p["vib"] << 6 |
                   p["egt"] << 5 | p["ksr"] << 4 | p["mult"])
            self.w(t, bank, 0x40 + o, p["ksl"] << 6 | tl)
            self.w(t, bank, 0x60 + o, p["ar"] << 4 | p["dr"])
            self.w(t, bank, 0x80 + o, p["sl"] << 4 | p["rr"])
            self.w(t, bank, 0xE0 + o, p["ws"])
        self.w(t, bank, 0xC0 + ch, pan | ins["fb"] << 1 | ins["cnt"])

    def note(self, t, length, bank, ch, midi, detune=0):
        fn, block = fnum_block(midi)
        fn = min(1023, fn + detune)
        self.w(t, bank, 0xA0 + ch, fn)
        self.w(t, bank, 0xB0 + ch, 0x20 | block << 2 | fn >> 8)
        self.w(t + length, bank, 0xB0 + ch, block << 2 | fn >> 8)


L, R, LR = 0x10, 0x20, 0x30


def drums_patch(b):
    b.patch(0, 0, 6, KICK, LR)
    for o, p in ((OPS[7], HAT_OP), (OPS[7] + 3, SNARE_OP),
                 (OPS[8], TOM_OP), (OPS[8] + 3, CYM_OP)):
        b.w(0, 0, 0x20 + o, p["egt"] << 5 | p["mult"])
        b.w(0, 0, 0x40 + o, p["tl"])
        b.w(0, 0, 0x60 + o, p["ar"] << 4 | p["dr"])
        b.w(0, 0, 0x80 + o, p["sl"] << 4 | p["rr"])
        b.w(0, 0, 0xE0 + o, 0)
    b.w(0, 0, 0xC7, LR)
    b.w(0, 0, 0xC8, LR)
    fn, block = freq_regs(3200)     # the hi-hat and snare's noise colour
    b.w(0, 0, 0xA7, fn)
    b.w(0, 0, 0xB7, block << 2 | fn >> 8)
    fn, block = freq_regs(4700)     # the cymbal's
    b.w(0, 0, 0xA8, fn)
    b.w(0, 0, 0xB8, block << 2 | fn >> 8)


def bar_events(chord, flags, bar_in_section, bars_in_section):
    b = Bar()
    pad, root, arp = CHORDS[chord]
    last = bar_in_section == bars_in_section - 1
    half = bar_in_section >= bars_in_section // 2

    b.w(0, 1, 0x05, 1)              # OPL3 mode, every bar (cheap insurance)
    drums_patch(b)

    # chords: a pad held for the bar, or offbeat stabs, left and right
    if "pad" in flags or "pad_soft" in flags:
        soft = 10 if "pad_soft" in flags else 0
        for v in range(3):
            b.patch(0, 0, v, PAD, L, soft)
            b.patch(0, 1, v, PAD, R, soft)
            b.note(0, BAR - 60, 0, v, pad[v])
            b.note(0, BAR - 60, 1, v, pad[v], detune=2)
    elif "stab" in flags:
        for v in range(3):
            b.patch(0, 0, v, STAB, L)
            b.patch(0, 1, v, STAB, R)
        for s in (2, 6, 10, 14):
            for v in range(3):
                b.note(s * STEP, STEP + STEP // 2, 0, v, pad[v] + 12)
                b.note(s * STEP, STEP + STEP // 2, 1, v, pad[v] + 12,
                       detune=2)

    # the arpeggio, a sixteenth at a time, left then right
    if "arp" in flags or ("arp_late" in flags and half):
        b.patch(0, 0, 3, ARP, L, 4)
        b.patch(0, 0, 4, ARP, R, 4)
        tones = arp + [arp[0] + 12]
        for s in range(16):
            ch = 3 + (s & 1)
            b.note(s * STEP, STEP - 40, 0, ch, tones[ARP_SHAPE[s]] + 12)

    # the bass, rolling: the three sixteenths after each kick
    if "bass" in flags or ("bass_early" in flags and not half):
        b.patch(0, 1, 3, BASS, LR)
        for beat in range(4):
            for k, up in ((1, 0), (2, 12), (3, 0)):
                s = beat * 4 + k
                b.note(s * STEP, STEP - 90, 1, 3, root + 12 + up)

    # the lead, and its echo a dotted eighth later, ping-ponging
    if "lead" in flags or "lead_soft" in flags:
        soft = 8 if "lead_soft" in flags else 0
        b.patch(0, 1, 4, LEAD, LR, soft)
        b.patch(0, 0, 5, ECHO, L, soft)
        b.patch(0, 1, 5, ECHO, R, soft + 4)
        s = 0
        for midi, n in LEAD_BARS[chord]:
            t, length = s * STEP, n * STEP - 60
            b.note(t, length, 1, 4, midi)
            if t + 3 * STEP + length < BAR:
                b.note(t + 3 * STEP, length, 0, 5, midi)
            if t + 6 * STEP + length < BAR:
                b.note(t + 6 * STEP, length, 1, 5, midi)
            s += n

    # the drums: one register keys all five, so its value is worked out
    # from every drum's hits, a key-on at each and a key-off just before
    # the next (the envelopes decay by themselves meanwhile)
    hits = {}  # bit -> [(time, tl or None)]
    kick = "kick" in flags or ("kick_early" in flags and not last)
    if kick:
        hits[0x10] = [(s * STEP, None) for s in (0, 4, 8, 12)]
    if "hat" in flags or ("hat_late" in flags and half):
        hits[0x01] = [(s * STEP, 4 if s % 2 == 0 else 14)
                      for s in range(16) if not ("ohat" in flags and
                                                 s % 4 == 2)]
    if "clap" in flags or ("clap_late" in flags and half):
        hits[0x08] = [(s * STEP, 0) for s in (4, 12)]
    if "roll_last" in flags and last:
        hits[0x08] = [(s * STEP, max(0, 20 - s * 2))
                      for s in range(16)]
    cym = []
    if "ohat" in flags:
        cym = [(s * STEP, 12) for s in (2, 6, 10, 14)]
    if "crash" in flags and bar_in_section in (0, 8):
        cym = [(0, 6)] + [c for c in cym if c[0] > 0]
    if cym:
        hits[0x02] = cym

    regs = {0x01: 0x51, 0x08: 0x54, 0x02: 0x55}  # their level registers
    changes = []  # (time, bit, on, tl)
    for bit, hl in hits.items():
        for i, (t, tl) in enumerate(hl):
            nxt = hl[i + 1][0] if i + 1 < len(hl) else BAR
            changes.append((t, 1, bit, tl))
            changes.append((max(t + 8, nxt - 8), 0, bit, None))
    changes.sort(key=lambda c: (c[0], c[1]))
    state = 0
    for t, on, bit, tl in changes:
        if on:
            if tl is not None and bit in regs:
                b.w(t, 0, regs[bit], tl)
            if bit == 0x10:
                # the kick's pitch falls from about 150 Hz to 48
                for dt, f in ((0, 150), (8, 118), (20, 92), (40, 70),
                              (80, 56), (160, 48)):
                    fn, block = freq_regs(f)
                    b.w(t + dt, 0, 0xA6, fn)
                    b.w(t + dt, 0, 0xB6, block << 2 | fn >> 8)
            state |= bit
        else:
            state &= ~bit
        b.w(t, 0, 0xBD, 0x20 | state)
    if not changes:
        b.w(0, 0, 0xBD, 0x20)
    return b


def encode(b):
    out = bytearray()
    bank, now = 0, 0
    for t, _, bk, reg, val in sorted(b.ev):
        t = min(t, BAR - 1)
        d = t - now
        while d > 0:
            if d <= 255:
                out += bytes((0xF8, d))
                d = 0
            else:
                k = min(d, 0xFFFF)
                out += bytes((0xF9, k >> 8, k & 0xFF))
                d -= k
        now = t
        if bk != bank:
            out.append(0xFA + bk)
            bank = bk
        out += bytes((reg, val))
    d = BAR - now
    out += bytes((0xF9, d >> 8, d & 0xFF, 0xFF))
    return bytes(out)


def main():
    patterns, index, order = [], {}, []
    for name, bars, flags in SECTIONS:
        for i in range(bars):
            data = encode(bar_events(i % 4, flags, i, bars))
            if data not in index:
                index[data] = len(patterns)
                patterns.append(data)
            order.append(index[data])

    blob, offsets = bytearray(), []
    for p in patterns:
        offsets.append(len(blob))
        blob += p
    with open(sys.argv[1], "w") as f:
        f.write("/* Generated by tools/compose.py: do not edit. */\n")
        f.write("/* SPDX-License-Identifier: GPL-3.0-or-later */\n\n")
        f.write(f"#define SONG_PATTERNS {len(patterns)}\n")
        f.write(f"#define SONG_ORDERS {len(order)}\n")
        f.write(f"#define SONG_UNIT_US {UNIT_US}\n\n")
        f.write("static const uint16_t songOffset[] = {\n")
        for i in range(0, len(offsets), 10):
            f.write("  " + ", ".join(str(o) for o in offsets[i:i + 10]) +
                    ",\n")
        f.write("};\n\nstatic const uint8_t songOrder[] = {\n")
        for i in range(0, len(order), 16):
            f.write("  " + ", ".join(str(o) for o in order[i:i + 16]) + ",\n")
        f.write("};\n\nstatic const uint8_t songData[] = {\n")
        for i in range(0, len(blob), 16):
            f.write("  " + ", ".join(f"0x{v:02X}" for v in blob[i:i + 16]) +
                    ",\n")
        f.write("};\n")
    print(f"compose: {len(order)} bars, {len(patterns)} patterns, "
          f"{len(blob)} bytes", file=sys.stderr)


if __name__ == "__main__":
    main()
