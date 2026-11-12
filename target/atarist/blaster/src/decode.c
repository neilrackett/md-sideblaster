/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * File: decode.c
 * Description: Emulate an instruction that bus-errored in the DMA sound
 * register window.
 *
 * A plain ST has nothing at $FF8900, so every access there bus-errors.
 * The 68000 cannot restart the instruction, so this finishes it instead:
 * find where it starts, decode it, do whatever part of it had not
 * happened yet against the register model, and resume after it.
 *
 * What the 68000 leaves behind is not consistent from one form to the
 * next (worked out from Hatari's cycle-exact 68000 core):
 *
 *   - The stacked PC is 2 to 10 bytes past the instruction's start.
 *     Usually by its length L; by L-2 for d16(An) reads and for every
 *     movep; by L+2 for byte and word -(An) reads and for every -(An)
 *     write.
 *   - IR is the faulting opcode, except after a byte or word move to
 *     -(An), where it already holds the next instruction's.
 *   - An may or may not have been stepped: (An)+ byte and long reads
 *     have not, word reads have; -(An) reads have; (An)+ writes and long
 *     -(An) writes are put back; byte and word -(An) writes are not. A
 *     source (An)+ or -(An) has been stepped by the time the destination
 *     faults.
 *   - A long goes high word first, except a move.l to -(An), which
 *     writes the low word first and so faults at EA+2.
 *
 * So nothing here trusts any one of those. Every place the instruction
 * could start is decoded, the faulting operand's address is worked out
 * both with and without the step, and the candidate whose address is
 * the one that faulted wins. IR and the predicted PC only break ties.
 * An is then set from the address, not adjusted from what was left in it.
 *
 * Everything lives on the stack: a VBL or MFP handler can fault in the
 * window while this is running for someone else.
 */

#include "decode.h"

#define CCR_C 0x01
#define CCR_V 0x02
#define CCR_Z 0x04
#define CCR_N 0x08

#define SSW_READ 0x10
#define SSW_FC 0x07
#define FC_SUPER_DATA 5

/* Small enough that a call costs more than the body, on a 68000. */
#define INLINE static inline __attribute__((always_inline))

enum {
  M_DN,
  M_AN,
  M_IND,
  M_POSTINC,
  M_PREDEC,
  M_D16,
  M_ABSW,
  M_ABSL,
  M_IMM,
};

enum { K_MOVE, K_MOVEA, K_MOVEP, K_BIT, K_CMP, K_CMPI, K_TST, K_CLR };

enum { BIT_TST, BIT_CHG, BIT_CLR, BIT_SET };

struct operand {
  uint8_t mode;
  uint8_t reg;
  uint32_t ext; /* displacement, absolute address or immediate */
};

struct insn {
  uint8_t kind;
  uint8_t size; /* operand size in bytes; movep: bytes moved */
  uint8_t len;  /* instruction length in bytes */
  uint8_t sub;  /* bit op; movep: 1 = register to memory */
  uint8_t dreg; /* cmp, movep and dynamic bit number register */
  uint8_t bitNum;
  uint8_t bitDyn;
  struct operand src;
  struct operand dst; /* for one-operand forms, the memory operand */
};

/* Code is never in the window, so on the ST it is read directly: this
 * runs a dozen times a fault. The host tests go through their fake bus. */
static uint16_t fetch(uint32_t addr) {
#ifdef __m68k__
  return *(const volatile uint16_t *)(addr & 0xFFFFFF);
#else
  return (uint16_t)bus_read(addr & 0xFFFFFF, 2);
#endif
}

INLINE uint32_t sizeMask(unsigned size) {
  return size == 1 ? 0xFF : size == 2 ? 0xFFFF : 0xFFFFFFFF;
}

INLINE uint32_t sizeMsb(unsigned size) {
  return size == 1 ? 0x80 : size == 2 ? 0x8000 : 0x80000000;
}

INLINE uint32_t sext16(uint16_t v) { return (uint32_t)(int32_t)(int16_t)v; }

INLINE int isMem(const struct operand *o) {
  return o->mode >= M_IND && o->mode <= M_ABSL;
}

/* Decode the effective address in mode/reg, taking its extension words
 * from *p and advancing it past them. Only the modes this emulator
 * supports: no index and no PC-relative forms. */
static int decodeEa(unsigned mode, unsigned reg, unsigned size, uint32_t *p,
                    struct operand *o, int allowImm) {
  o->reg = (uint8_t)reg;
  o->ext = 0;
  switch (mode) {
    case 0:
      o->mode = M_DN;
      return 1;
    case 1:
      o->mode = M_AN;
      return 1;
    case 2:
      o->mode = M_IND;
      return 1;
    case 3:
      o->mode = M_POSTINC;
      return 1;
    case 4:
      o->mode = M_PREDEC;
      return 1;
    case 5:
      o->mode = M_D16;
      o->ext = sext16(fetch(*p));
      *p += 2;
      return 1;
    case 7:
      if (reg == 0) {
        o->mode = M_ABSW;
        o->ext = sext16(fetch(*p));
        *p += 2;
        return 1;
      }
      if (reg == 1) {
        o->mode = M_ABSL;
        o->ext = ((uint32_t)fetch(*p) << 16) | fetch(*p + 2);
        *p += 4;
        return 1;
      }
      if (reg == 4 && allowImm) {
        o->mode = M_IMM;
        if (size == 4) {
          o->ext = ((uint32_t)fetch(*p) << 16) | fetch(*p + 2);
          *p += 4;
        } else {
          o->ext = fetch(*p) & sizeMask(size);
          *p += 2;
        }
        return 1;
      }
      return 0;
    default:
      return 0;
  }
}

/* Decode the instruction at s. 0 if it is not one this emulator does. */
static int decodeInsn(uint32_t s, struct insn *in) {
  uint16_t op = fetch(s);
  uint32_t p = s + 2;
  unsigned top = op >> 12;
  unsigned sz;

  in->sub = 0;
  in->dreg = 0;
  in->bitNum = 0;
  in->bitDyn = 0;
  in->src.mode = M_DN;

  if (top == 1 || top == 2 || top == 3) {
    in->size = top == 1 ? 1 : top == 3 ? 2 : 4;
    if (!decodeEa((op >> 3) & 7, op & 7, in->size, &p, &in->src, 1))
      return 0;
    if (in->size == 1 && in->src.mode == M_AN) return 0;
    if (((op >> 6) & 7) == 1) {
      if (in->size == 1) return 0;
      in->kind = K_MOVEA;
      in->dst.mode = M_AN;
      in->dst.reg = (op >> 9) & 7;
    } else {
      in->kind = K_MOVE;
      if (!decodeEa((op >> 6) & 7, (op >> 9) & 7, in->size, &p, &in->dst, 0))
        return 0;
      if (in->dst.mode == M_AN) return 0;
    }
  } else if (top == 0) {
    if ((op & 0x0138) == 0x0108) {
      /* movep: opmode 4-7 is .w/.l, memory to register, then back */
      unsigned opmode = (op >> 6) & 7;
      in->kind = K_MOVEP;
      in->size = (opmode & 1) ? 4 : 2;
      in->sub = opmode >= 6;
      in->dreg = (op >> 9) & 7;
      in->dst.mode = M_D16;
      in->dst.reg = op & 7;
      in->dst.ext = sext16(fetch(p));
      p += 2;
    } else if ((op & 0x0100) == 0x0100) {
      in->kind = K_BIT;
      in->size = 1;
      in->sub = (op >> 6) & 3;
      in->dreg = (op >> 9) & 7;
      in->bitDyn = 1;
      if (!decodeEa((op >> 3) & 7, op & 7, 1, &p, &in->dst, 0)) return 0;
    } else if ((op & 0xFF00) == 0x0800) {
      in->kind = K_BIT;
      in->size = 1;
      in->sub = (op >> 6) & 3;
      in->bitNum = (uint8_t)fetch(p);
      p += 2;
      if (!decodeEa((op >> 3) & 7, op & 7, 1, &p, &in->dst, 0)) return 0;
    } else if ((op & 0xFF00) == 0x0C00) {
      sz = (op >> 6) & 3;
      if (sz == 3) return 0;
      in->kind = K_CMPI;
      in->size = (uint8_t)(1 << sz);
      if (!decodeEa(7, 4, in->size, &p, &in->src, 1)) return 0;
      if (!decodeEa((op >> 3) & 7, op & 7, in->size, &p, &in->dst, 0))
        return 0;
    } else {
      return 0;
    }
  } else if (top == 0xB) {
    sz = (op >> 6) & 7;
    if (sz > 2) return 0; /* cmpa, cmpm and eor are not done */
    in->kind = K_CMP;
    in->size = (uint8_t)(1 << sz);
    in->dreg = (op >> 9) & 7;
    if (!decodeEa((op >> 3) & 7, op & 7, in->size, &p, &in->src, 1))
      return 0;
  } else if ((op & 0xFF00) == 0x4A00 || (op & 0xFF00) == 0x4200) {
    sz = (op >> 6) & 3;
    if (sz == 3) return 0; /* tas, move from sr */
    in->kind = (op & 0xFF00) == 0x4A00 ? K_TST : K_CLR;
    in->size = (uint8_t)(1 << sz);
    if (!decodeEa((op >> 3) & 7, op & 7, in->size, &p, &in->dst, 0)) return 0;
  } else {
    return 0;
  }

  in->len = (uint8_t)(p - s);
  return 1;
}

/* The operand this fault can be on, given the direction it faulted in. */
static const struct operand *faultOperand(const struct insn *in,
                                          int isRead) {
  switch (in->kind) {
    case K_MOVE:
      if (isRead) return isMem(&in->src) ? &in->src : 0;
      return isMem(&in->dst) ? &in->dst : 0;
    case K_MOVEA:
    case K_CMP:
      return isRead && isMem(&in->src) ? &in->src : 0;
    case K_MOVEP:
      return isRead == !in->sub ? &in->dst : 0;
    case K_CMPI:
    case K_TST:
      return isRead && isMem(&in->dst) ? &in->dst : 0;
    case K_BIT:
      if (!isMem(&in->dst)) return 0;
      return in->sub == BIT_TST && !isRead ? 0 : &in->dst;
    case K_CLR:
      /* the 68000 reads first, but accept either */
      return isMem(&in->dst) ? &in->dst : 0;
    default:
      return 0;
  }
}

INLINE uint32_t aReg(const struct berr_ctx *c, uint32_t sp, unsigned n) {
  return n == 7 ? sp : c->a[n];
}

INLINE unsigned stepOf(const struct insn *in, const struct operand *o) {
  return in->size == 1 && o->reg == 7 ? 2 : in->size;
}

/* Does the operand, at ea, lie wholly in the window? */
static int inWindow(const struct insn *in, uint32_t ea) {
  uint32_t last = in->kind == K_MOVEP ? ea + 2 * (in->size - 1u)
                                      : ea + in->size - 1u;
  return ea >= DMA_FIRST && last <= DMA_LAST;
}

/* Find the faulting operand's address: one where the access that
 * faulted is where it should be. (An)+ and -(An) are tried both as left
 * and as stepped, because the 68000 does not say. */
static int matchEa(const struct berr_ctx *c, uint32_t sp,
                   const struct insn *in, const struct operand *o,
                   uint32_t access, uint32_t *eaOut) {
  uint32_t cand[2];
  unsigned n = 0, i;

  switch (o->mode) {
    case M_IND:
      cand[n++] = aReg(c, sp, o->reg);
      break;
    case M_POSTINC:
    case M_PREDEC:
      /* A7 would mean moving the exception frame */
      if (o->reg == 7) return 0;
      cand[n++] = c->a[o->reg];
      cand[n++] = c->a[o->reg] - stepOf(in, o);
      break;
    case M_D16:
      cand[n++] = aReg(c, sp, o->reg) + o->ext;
      break;
    case M_ABSW:
    case M_ABSL:
      cand[n++] = o->ext;
      break;
    default:
      return 0;
  }

  for (i = 0; i < n; i++) {
    uint32_t ea = cand[i] & 0xFFFFFF;
    uint32_t delta = (access - ea) & 0xFFFFFF;
    int ok;

    if (in->kind == K_MOVEP)
      ok = !(delta & 1) && delta <= 2 * (in->size - 1u);
    else if (in->size == 4)
      ok = delta == 0 || delta == 2;
    else
      ok = delta == 0;

    /* a misaligned word or long would have been an address error */
    if (ok && in->kind != K_MOVEP && in->size > 1 && (ea & 1)) ok = 0;
    if (ok && inWindow(in, ea)) {
      /* All 32 bits: An gets its final value from this, and code that
       * did lea $ffff8905.w,a0 expects $ffff8906 back, not $ff8906. The
       * bus ignores the top byte. */
      *eaOut = cand[i];
      return 1;
    }
  }
  return 0;
}

/* Where the stacked PC is expected to be, past the instruction's start. */
static unsigned predictK(const struct insn *in, const struct operand *o,
                         int isRead) {
  unsigned k = in->len;

  if (in->kind == K_MOVEP) return k - 2;
  if (o->mode == M_D16 && isRead) return k - 2;
  if (o->mode == M_PREDEC && (!isRead || in->size < 4)) return k + 2;
  return k;
}

static void writeDn(struct berr_ctx *c, unsigned reg, unsigned size,
                    uint32_t v) {
  uint32_t m = sizeMask(size);
  c->d[reg] = (c->d[reg] & ~m) | (v & m);
}

INLINE uint16_t ccrNZ(uint16_t sr, uint32_t v, unsigned size) {
  sr &= (uint16_t)~(CCR_N | CCR_Z | CCR_V | CCR_C);
  if (!(v & sizeMask(size))) sr |= CCR_Z;
  if (v & sizeMsb(size)) sr |= CCR_N;
  return sr;
}

/* Flags of dst - src, as cmp sets them. X is left alone. */
INLINE uint16_t ccrCmp(uint16_t sr, uint32_t dst, uint32_t src,
                       unsigned size) {
  uint32_t m = sizeMask(size), msb = sizeMsb(size);
  uint32_t res = (dst - src) & m;

  dst &= m;
  src &= m;
  sr = ccrNZ(sr, res, size);
  if (src > dst) sr |= CCR_C;
  if ((dst ^ src) & (dst ^ res) & msb) sr |= CCR_V;
  return sr;
}

static void writeMem(uint32_t ea, unsigned size, uint32_t v, int predec) {
  if (size == 4 && predec) {
    /* move.l to -(An) writes the low word first */
    bus_write(ea + 2, 2, v & 0xFFFF);
    bus_write(ea, 2, v >> 16);
  } else {
    bus_write(ea, size, v);
  }
}

/* The address of the operand that did not fault, and what its An must
 * become. When the destination write faulted the source (An)+ or -(An)
 * has already been stepped; when the source read faulted the
 * destination has not been touched. */
static int otherEa(const struct berr_ctx *c, uint32_t sp,
                   const struct insn *in, const struct operand *o,
                   int faultIsWrite, uint32_t *ea, int *setAn,
                   uint32_t *newAn) {
  uint32_t an = aReg(c, sp, o->reg);
  unsigned step = stepOf(in, o);

  *setAn = 0;
  switch (o->mode) {
    case M_IND:
      *ea = an;
      break;
    case M_D16:
      *ea = an + o->ext;
      break;
    case M_ABSW:
    case M_ABSL:
      *ea = o->ext;
      break;
    case M_POSTINC:
      if (o->reg == 7) return 0;
      if (faultIsWrite) {
        *ea = an - step;
      } else {
        *ea = an;
        *setAn = 1;
        *newAn = an + step;
      }
      break;
    case M_PREDEC:
      if (o->reg == 7) return 0;
      if (faultIsWrite) {
        *ea = an;
      } else {
        *ea = an - step;
        *setAn = 1;
        *newAn = *ea;
      }
      break;
    default:
      return 0;
  }
  if (in->size > 1 && (*ea & 1)) return 0;
  return 1;
}

static uint32_t regOrImm(const struct berr_ctx *c, const struct operand *o,
                         unsigned size) {
  if (o->mode == M_DN) return c->d[o->reg] & sizeMask(size);
  if (o->mode == M_AN) return c->a[o->reg] & sizeMask(size);
  return o->ext;
}

static void logFault(const struct berr_ctx *c, uint32_t access) {
  struct blaster_logent *e =
      &blaster_log.ent[blaster_log.count % BLASTER_LOG_SIZE];

  e->pc = c->pc;
  e->addr = access;
  e->ir = c->ir;
  e->ssw = c->ssw & 0x1F;
  blaster_log.count++;
  blaster_stats.unsupported++;
}

/* Carry out what the instruction had not yet done. 0 on success. */
static int execute(struct berr_ctx *c, uint32_t sp, const struct insn *in,
                   const struct operand *f, uint32_t ea, uint32_t access,
                   int isRead) {
  uint16_t sr = c->sr;
  uint32_t v, oea = 0, newAn = 0, m;
  int setOther = 0;
  unsigned i, n;

  switch (in->kind) {
    case K_MOVE:
    case K_MOVEA:
      if (isRead) {
        v = bus_read(ea, in->size);
        if (in->kind == K_MOVEA) {
          c->a[in->dst.reg] = in->size == 2 ? sext16((uint16_t)v) : v;
          break;
        }
        if (in->dst.mode == M_DN) {
          writeDn(c, in->dst.reg, in->size, v);
        } else {
          if (!otherEa(c, sp, in, &in->dst, 0, &oea, &setOther, &newAn))
            return 1;
          writeMem(oea, in->size, v, in->dst.mode == M_PREDEC);
        }
      } else {
        if (isMem(&in->src)) {
          if (!otherEa(c, sp, in, &in->src, 1, &oea, &setOther, &newAn))
            return 1;
          v = bus_read(oea, in->size);
        } else {
          v = regOrImm(c, &in->src, in->size);
        }
        writeMem(ea, in->size, v, f->mode == M_PREDEC);
      }
      sr = ccrNZ(sr, v, in->size);
      /* only a destination still to be stepped: a source has been */
      if (setOther) c->a[in->dst.reg] = newAn;
      break;

    case K_MOVEP:
      n = in->size;
      if (in->sub) {
        v = c->d[in->dreg];
        for (i = ((access - ea) & 0xFFFFFF) / 2; i < n; i++)
          bus_write(ea + 2 * i, 1, (v >> (8 * (n - 1 - i))) & 0xFF);
      } else {
        v = 0;
        for (i = 0; i < n; i++) v = (v << 8) | bus_read(ea + 2 * i, 1);
        writeDn(c, in->dreg, n, v);
      }
      break;

    case K_BIT:
      m = 1u << ((in->bitDyn ? c->d[in->dreg] : in->bitNum) & 7);
      v = bus_read(ea, 1);
      sr &= (uint16_t)~CCR_Z;
      if (!(v & m)) sr |= CCR_Z;
      if (in->sub == BIT_TST) break;
      if (in->sub == BIT_CHG)
        v ^= m;
      else if (in->sub == BIT_CLR)
        v &= ~m;
      else
        v |= m;
      bus_write(ea, 1, v);
      break;

    case K_CMP:
      v = bus_read(ea, in->size);
      sr = ccrCmp(sr, c->d[in->dreg], v, in->size);
      break;

    case K_CMPI:
      v = bus_read(ea, in->size);
      sr = ccrCmp(sr, v, in->src.ext, in->size);
      break;

    case K_TST:
      v = bus_read(ea, in->size);
      sr = ccrNZ(sr, v, in->size);
      break;

    case K_CLR:
      writeMem(ea, in->size, 0, f->mode == M_PREDEC);
      sr = ccrNZ(sr, 0, in->size);
      break;

    default:
      return 1;
  }

  /* the faulting operand's own (An)+ or -(An), from its address */
  if (f->mode == M_POSTINC)
    c->a[f->reg] = ea + stepOf(in, f);
  else if (f->mode == M_PREDEC)
    c->a[f->reg] = ea;

  c->sr = sr;
  return 0;
}

/* The best a candidate can score: its opcode is IR (or IR is the next
 * opcode, after a -(An) write) and the PC is where it was predicted. */
#define SCORE_MAX 6

/* Decodes already worked out, by stacked PC. A program faults on the
 * same few instructions every frame, and finding the start is most of
 * the cost of a fault. An entry is used only if IR, the direction and
 * every word of the instruction are still the same, so a different
 * program loaded at the same address cannot inherit an old immediate;
 * the address is then worked out afresh from the registers. Entries are
 * read and written at IPL 7, because a fault can interrupt a fault. */
#define CACHE_SIZE 8
#define INSN_WORDS 5

struct cacheEnt {
  uint32_t pc; /* 0: empty */
  uint16_t ir;
  uint8_t isRead;
  uint8_t faultIsSrc;
  uint8_t back; /* pc - start */
  uint8_t pad;
  uint16_t words[INSN_WORDS];
  struct insn in;
};

static struct cacheEnt cache[CACHE_SIZE];

static struct cacheEnt *cacheSlot(uint32_t pc) {
  return &cache[(pc >> 1) & (CACHE_SIZE - 1)];
}

static int cacheHit(const struct berr_ctx *c, int isRead,
                    struct cacheEnt *e) {
  uint16_t sr = blaster_ipl7();
  unsigned i;

  *e = *cacheSlot(c->pc);
  blaster_iplRestore(sr);
  if (e->pc != c->pc || e->ir != c->ir || e->isRead != isRead) return 0;
  for (i = 0; i < e->in.len / 2u; i++)
    if (fetch(c->pc - e->back + 2 * i) != e->words[i]) return 0;
  return 1;
}

static void cacheStore(const struct berr_ctx *c, int isRead, uint32_t s,
                       const struct insn *in, const struct operand *f) {
  struct cacheEnt e;
  uint16_t sr;
  unsigned i;

  e.pc = c->pc;
  e.ir = c->ir;
  e.isRead = (uint8_t)isRead;
  e.faultIsSrc = f == &in->src;
  e.back = (uint8_t)(c->pc - s);
  e.pad = 0;
  for (i = 0; i < in->len / 2u; i++) e.words[i] = fetch(s + 2 * i);
  e.in = *in;
  sr = blaster_ipl7();
  *cacheSlot(c->pc) = e;
  blaster_iplRestore(sr);
}

int decode_fault(struct berr_ctx *c, uint32_t sp) {
  uint32_t access = c->addr & 0xFFFFFF;
  int isRead = (c->ssw & SSW_READ) != 0;
  struct insn best, in;
  struct cacheEnt hit;
  const struct operand *bestOp = 0;
  uint32_t bestEa = 0, bestS = 0;
  int bestScore = -1, tie = 0, pass;
  unsigned k;

  if ((c->ssw & SSW_FC) != FC_SUPER_DATA) return 1;

  if (cacheHit(c, isRead, &hit)) {
    const struct operand *f = hit.faultIsSrc ? &hit.in.src : &hit.in.dst;
    uint32_t ea;
    if (matchEa(c, sp, &hit.in, f, access, &ea) &&
        !execute(c, sp, &hit.in, f, ea, access, isRead)) {
      c->pc = c->pc - hit.back + hit.in.len;
      blaster_stats.handled++;
      return 0;
    }
  }

  /* Starts whose first word is IR first, since that is nearly always the
   * answer, and stop at a perfect score: a fault costs the program the
   * time this takes. */
  for (pass = 0; pass < 2 && bestScore < SCORE_MAX; pass++) {
    for (k = 2; k <= 10 && bestScore < SCORE_MAX; k += 2) {
      uint32_t s = c->pc - k, ea;
      const struct operand *f;
      int score = 0;

      if ((fetch(s) == c->ir) != (pass == 0)) continue;
      if (!decodeInsn(s, &in)) continue;
      if (k + 2 < in.len || k > in.len + 2u) continue;
      f = faultOperand(&in, isRead);
      if (!f || !matchEa(c, sp, &in, f, access, &ea)) continue;

      if (pass == 0) score += 4;
      if (in.kind == K_MOVE && !isRead && f->mode == M_PREDEC &&
          in.size < 4 && fetch(s + in.len) == c->ir)
        score += 4;
      if (k == predictK(&in, f, isRead)) score += 2;

      if (score > bestScore) {
        bestScore = score;
        best = in;
        /* f points into in, which is about to be reused */
        bestOp = f == &in.src ? &best.src : &best.dst;
        bestEa = ea;
        bestS = s;
        tie = 0;
      } else if (score == bestScore) {
        tie = 1;
      }
    }
  }

  if (bestScore < 0 || tie ||
      execute(c, sp, &best, bestOp, bestEa, access, isRead)) {
    logFault(c, access);
    return 1;
  }

  cacheStore(c, isRead, bestS, &best, bestOp);
  c->pc = bestS + best.len;
  blaster_stats.handled++;
  return 0;
}
