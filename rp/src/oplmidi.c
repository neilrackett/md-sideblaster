//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2005-2014 Simon Howard
// Copyright(C) 2026 Neil Rackett
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// SPDX-License-Identifier: GPL-2.0-or-later
//
// DESCRIPTION:
//   MIDI on MD/SideBlaster's OPL3 (oplmidi.h). The voices are Chocolate
//   Doom's i_oplmusic.c, which follows DMX as Doom 1.9 used it, in its
//   OPL3 mode: eighteen voices, a double-voice instrument taking two, and
//   a new note taking the voice of the highest channel playing when none
//   is free. The stereo is the right way round, which DMX's was not.
//   What is new here is the parser in front of them: they were driven
//   from a MIDI file's events, and here from the bytes of a MIDI cable.
//

#include "oplmidi.h"

#include <stddef.h>
#include <string.h>

#include "genmidi.h"

#define GENMIDI_NUM_INSTRS 128
#define GENMIDI_FLAG_FIXED 0x0001 // fixed pitch
#define GENMIDI_FLAG_2VOICE 0x0004 // double voice

#define REGS_TREMOLO 0x20
#define REGS_LEVEL 0x40
#define REGS_ATTACK 0x60
#define REGS_SUSTAIN 0x80
#define REGS_FREQ_1 0xA0
#define REGS_FREQ_2 0xB0
#define REGS_FEEDBACK 0xC0
#define REGS_WAVEFORM 0xE0
#define REG_WAVEFORM_ENABLE 0x01
#define REG_FM_MODE 0x08
#define REG_NEW 0x105
#define NUM_OPERATORS 21

#define PERCUSSION_CHANNEL 9 // MIDI's channel 10

// The lump's layout, little-endian as the RP2040 is. Packed, so each
// field is where the lump has it; the compiler reads them a byte at a
// time where they are not aligned.
typedef struct __attribute__((packed)) {
  uint8_t tremolo;
  uint8_t attack;
  uint8_t sustain;
  uint8_t waveform;
  uint8_t scale;
  uint8_t level;
} genmidi_op;

typedef struct __attribute__((packed)) {
  genmidi_op modulator;
  uint8_t feedback;
  genmidi_op carrier;
  uint8_t unused;
  int16_t base_note_offset;
} genmidi_voice;

struct __attribute__((packed)) oplmidi_instr {
  uint16_t flags;
  uint8_t fine_tuning;
  uint8_t fixed_note;
  genmidi_voice voices[2];
};

_Static_assert(sizeof(struct oplmidi_instr) == 36, "a GENMIDI instrument");

#define MAIN_INSTRS ((const struct oplmidi_instr *)genmidi)
#define PERCUSSION_INSTRS (MAIN_INSTRS + GENMIDI_NUM_INSTRS)

// Operators used by the different voices.

static const uint8_t voice_operators[2][9] = {
    {0x00, 0x01, 0x02, 0x08, 0x09, 0x0a, 0x10, 0x11, 0x12},
    {0x03, 0x04, 0x05, 0x0b, 0x0c, 0x0d, 0x13, 0x14, 0x15}};

// Frequency values to use for each note.

static const uint16_t frequency_curve[] = {

    0x133, 0x133, 0x134, 0x134, 0x135, 0x136, 0x136, 0x137,   // -1
    0x137, 0x138, 0x138, 0x139, 0x139, 0x13a, 0x13b, 0x13b,
    0x13c, 0x13c, 0x13d, 0x13d, 0x13e, 0x13f, 0x13f, 0x140,
    0x140, 0x141, 0x142, 0x142, 0x143, 0x143, 0x144, 0x144,

    0x145, 0x146, 0x146, 0x147, 0x147, 0x148, 0x149, 0x149,   // -2
    0x14a, 0x14a, 0x14b, 0x14c, 0x14c, 0x14d, 0x14d, 0x14e,
    0x14f, 0x14f, 0x150, 0x150, 0x151, 0x152, 0x152, 0x153,
    0x153, 0x154, 0x155, 0x155, 0x156, 0x157, 0x157, 0x158,

    // These are used for the first seven MIDI note values:

    0x158, 0x159, 0x15a, 0x15a, 0x15b, 0x15b, 0x15c, 0x15d,   // 0
    0x15d, 0x15e, 0x15f, 0x15f, 0x160, 0x161, 0x161, 0x162,
    0x162, 0x163, 0x164, 0x164, 0x165, 0x166, 0x166, 0x167,
    0x168, 0x168, 0x169, 0x16a, 0x16a, 0x16b, 0x16c, 0x16c,

    0x16d, 0x16e, 0x16e, 0x16f, 0x170, 0x170, 0x171, 0x172,   // 1
    0x172, 0x173, 0x174, 0x174, 0x175, 0x176, 0x176, 0x177,
    0x178, 0x178, 0x179, 0x17a, 0x17a, 0x17b, 0x17c, 0x17c,
    0x17d, 0x17e, 0x17e, 0x17f, 0x180, 0x181, 0x181, 0x182,

    0x183, 0x183, 0x184, 0x185, 0x185, 0x186, 0x187, 0x188,   // 2
    0x188, 0x189, 0x18a, 0x18a, 0x18b, 0x18c, 0x18d, 0x18d,
    0x18e, 0x18f, 0x18f, 0x190, 0x191, 0x192, 0x192, 0x193,
    0x194, 0x194, 0x195, 0x196, 0x197, 0x197, 0x198, 0x199,

    0x19a, 0x19a, 0x19b, 0x19c, 0x19d, 0x19d, 0x19e, 0x19f,   // 3
    0x1a0, 0x1a0, 0x1a1, 0x1a2, 0x1a3, 0x1a3, 0x1a4, 0x1a5,
    0x1a6, 0x1a6, 0x1a7, 0x1a8, 0x1a9, 0x1a9, 0x1aa, 0x1ab,
    0x1ac, 0x1ad, 0x1ad, 0x1ae, 0x1af, 0x1b0, 0x1b0, 0x1b1,

    0x1b2, 0x1b3, 0x1b4, 0x1b4, 0x1b5, 0x1b6, 0x1b7, 0x1b8,   // 4
    0x1b8, 0x1b9, 0x1ba, 0x1bb, 0x1bc, 0x1bc, 0x1bd, 0x1be,
    0x1bf, 0x1c0, 0x1c0, 0x1c1, 0x1c2, 0x1c3, 0x1c4, 0x1c4,
    0x1c5, 0x1c6, 0x1c7, 0x1c8, 0x1c9, 0x1c9, 0x1ca, 0x1cb,

    0x1cc, 0x1cd, 0x1ce, 0x1ce, 0x1cf, 0x1d0, 0x1d1, 0x1d2,   // 5
    0x1d3, 0x1d3, 0x1d4, 0x1d5, 0x1d6, 0x1d7, 0x1d8, 0x1d8,
    0x1d9, 0x1da, 0x1db, 0x1dc, 0x1dd, 0x1de, 0x1de, 0x1df,
    0x1e0, 0x1e1, 0x1e2, 0x1e3, 0x1e4, 0x1e5, 0x1e5, 0x1e6,

    0x1e7, 0x1e8, 0x1e9, 0x1ea, 0x1eb, 0x1ec, 0x1ed, 0x1ed,   // 6
    0x1ee, 0x1ef, 0x1f0, 0x1f1, 0x1f2, 0x1f3, 0x1f4, 0x1f5,
    0x1f6, 0x1f6, 0x1f7, 0x1f8, 0x1f9, 0x1fa, 0x1fb, 0x1fc,
    0x1fd, 0x1fe, 0x1ff, 0x200, 0x201, 0x201, 0x202, 0x203,

    // First note of looped range used for all octaves:

    0x204, 0x205, 0x206, 0x207, 0x208, 0x209, 0x20a, 0x20b,   // 7
    0x20c, 0x20d, 0x20e, 0x20f, 0x210, 0x210, 0x211, 0x212,
    0x213, 0x214, 0x215, 0x216, 0x217, 0x218, 0x219, 0x21a,
    0x21b, 0x21c, 0x21d, 0x21e, 0x21f, 0x220, 0x221, 0x222,

    0x223, 0x224, 0x225, 0x226, 0x227, 0x228, 0x229, 0x22a,   // 8
    0x22b, 0x22c, 0x22d, 0x22e, 0x22f, 0x230, 0x231, 0x232,
    0x233, 0x234, 0x235, 0x236, 0x237, 0x238, 0x239, 0x23a,
    0x23b, 0x23c, 0x23d, 0x23e, 0x23f, 0x240, 0x241, 0x242,

    0x244, 0x245, 0x246, 0x247, 0x248, 0x249, 0x24a, 0x24b,   // 9
    0x24c, 0x24d, 0x24e, 0x24f, 0x250, 0x251, 0x252, 0x253,
    0x254, 0x256, 0x257, 0x258, 0x259, 0x25a, 0x25b, 0x25c,
    0x25d, 0x25e, 0x25f, 0x260, 0x262, 0x263, 0x264, 0x265,

    0x266, 0x267, 0x268, 0x269, 0x26a, 0x26c, 0x26d, 0x26e,   // 10
    0x26f, 0x270, 0x271, 0x272, 0x273, 0x275, 0x276, 0x277,
    0x278, 0x279, 0x27a, 0x27b, 0x27d, 0x27e, 0x27f, 0x280,
    0x281, 0x282, 0x284, 0x285, 0x286, 0x287, 0x288, 0x289,

    0x28b, 0x28c, 0x28d, 0x28e, 0x28f, 0x290, 0x292, 0x293,   // 11
    0x294, 0x295, 0x296, 0x298, 0x299, 0x29a, 0x29b, 0x29c,
    0x29e, 0x29f, 0x2a0, 0x2a1, 0x2a2, 0x2a4, 0x2a5, 0x2a6,
    0x2a7, 0x2a9, 0x2aa, 0x2ab, 0x2ac, 0x2ae, 0x2af, 0x2b0,

    0x2b1, 0x2b2, 0x2b4, 0x2b5, 0x2b6, 0x2b7, 0x2b9, 0x2ba,   // 12
    0x2bb, 0x2bd, 0x2be, 0x2bf, 0x2c0, 0x2c2, 0x2c3, 0x2c4,
    0x2c5, 0x2c7, 0x2c8, 0x2c9, 0x2cb, 0x2cc, 0x2cd, 0x2ce,
    0x2d0, 0x2d1, 0x2d2, 0x2d4, 0x2d5, 0x2d6, 0x2d8, 0x2d9,

    0x2da, 0x2dc, 0x2dd, 0x2de, 0x2e0, 0x2e1, 0x2e2, 0x2e4,   // 13
    0x2e5, 0x2e6, 0x2e8, 0x2e9, 0x2ea, 0x2ec, 0x2ed, 0x2ee,
    0x2f0, 0x2f1, 0x2f2, 0x2f4, 0x2f5, 0x2f6, 0x2f8, 0x2f9,
    0x2fb, 0x2fc, 0x2fd, 0x2ff, 0x300, 0x302, 0x303, 0x304,

    0x306, 0x307, 0x309, 0x30a, 0x30b, 0x30d, 0x30e, 0x310,   // 14
    0x311, 0x312, 0x314, 0x315, 0x317, 0x318, 0x31a, 0x31b,
    0x31c, 0x31e, 0x31f, 0x321, 0x322, 0x324, 0x325, 0x327,
    0x328, 0x329, 0x32b, 0x32c, 0x32e, 0x32f, 0x331, 0x332,

    0x334, 0x335, 0x337, 0x338, 0x33a, 0x33b, 0x33d, 0x33e,   // 15
    0x340, 0x341, 0x343, 0x344, 0x346, 0x347, 0x349, 0x34a,
    0x34c, 0x34d, 0x34f, 0x350, 0x352, 0x353, 0x355, 0x357,
    0x358, 0x35a, 0x35b, 0x35d, 0x35e, 0x360, 0x361, 0x363,

    0x365, 0x366, 0x368, 0x369, 0x36b, 0x36c, 0x36e, 0x370,   // 16
    0x371, 0x373, 0x374, 0x376, 0x378, 0x379, 0x37b, 0x37c,
    0x37e, 0x380, 0x381, 0x383, 0x384, 0x386, 0x388, 0x389,
    0x38b, 0x38d, 0x38e, 0x390, 0x392, 0x393, 0x395, 0x397,

    0x398, 0x39a, 0x39c, 0x39d, 0x39f, 0x3a1, 0x3a2, 0x3a4,   // 17
    0x3a6, 0x3a7, 0x3a9, 0x3ab, 0x3ac, 0x3ae, 0x3b0, 0x3b1,
    0x3b3, 0x3b5, 0x3b7, 0x3b8, 0x3ba, 0x3bc, 0x3bd, 0x3bf,
    0x3c1, 0x3c3, 0x3c4, 0x3c6, 0x3c8, 0x3ca, 0x3cb, 0x3cd,

    // The last note has an incomplete range, and loops round back to
    // the start.  Note that the last value is actually a buffer overrun
    // and does not fit with the other values.

    0x3cf, 0x3d1, 0x3d2, 0x3d4, 0x3d6, 0x3d8, 0x3da, 0x3db,   // 18
    0x3dd, 0x3df, 0x3e1, 0x3e3, 0x3e4, 0x3e6, 0x3e8, 0x3ea,
    0x3ec, 0x3ed, 0x3ef, 0x3f1, 0x3f3, 0x3f5, 0x3f6, 0x3f8,
    0x3fa, 0x3fc, 0x3fe, 0x36c,
};

// Mapping from MIDI volume level to OPL level value.

static const uint8_t volume_mapping_table[] = {
    0,   1,   3,   5,   6,   8,   10,  11,  13,  14,  16,  17,  19,
    20,  22,  23,  25,  26,  27,  29,  30,  32,  33,  34,  36,  37,
    39,  41,  43,  45,  47,  49,  50,  52,  54,  55,  57,  59,  60,
    61,  63,  64,  66,  67,  68,  69,  71,  72,  73,  74,  75,  76,
    77,  79,  80,  81,  82,  83,  84,  84,  85,  86,  87,  88,  89,
    90,  91,  92,  92,  93,  94,  95,  96,  96,  97,  98,  99,  99,
    100, 101, 101, 102, 103, 103, 104, 105, 105, 106, 107, 107, 108,
    109, 109, 110, 110, 111, 112, 112, 113, 113, 114, 114, 115, 115,
    116, 117, 117, 118, 118, 119, 119, 120, 120, 121, 121, 122, 122,
    123, 123, 123, 124, 124, 125, 125, 126, 126, 127, 127};

static void put_reg(oplmidi *m, uint16_t reg, uint8_t val) {
  m->write(reg, val);
}

// One bank as OPL_InitRegisters left it for Doom: every operator silent,
// everything else cleared (registers that do not exist included, as Doom
// did).
static void init_bank(oplmidi *m, uint16_t bank) {
  for (uint16_t r = REGS_LEVEL; r <= REGS_LEVEL + NUM_OPERATORS; ++r)
    put_reg(m, bank | r, 0x3f);
  for (uint16_t r = REGS_ATTACK; r <= REGS_WAVEFORM + NUM_OPERATORS; ++r)
    put_reg(m, bank | r, 0x00);
  for (uint16_t r = 1; r < REGS_LEVEL; ++r) put_reg(m, bank | r, 0x00);
}

// What OPL_InitRegisters did in Doom's OPL3 mode, in its order: the first
// bank, the waveforms enabled, the OPL3 on, the second bank (which turns
// it off again), keyboard split, and the OPL3 on to stay.
static void init_registers(oplmidi *m) {
  init_bank(m, 0);
  put_reg(m, REG_WAVEFORM_ENABLE, 0x20);
  put_reg(m, REG_NEW, 0x01);
  init_bank(m, 0x100);
  put_reg(m, REG_FM_MODE, 0x40);
  put_reg(m, REG_NEW, 0x01);
}

static void init_channel(oplmidi_channel *channel) {
  channel->instrument = &MAIN_INSTRS[0];
  channel->volume = 100;
  channel->pan = 0x30;
  channel->bend = 0;
}

static void init_voices(oplmidi *m) {
  m->free_num = OPLMIDI_VOICES;
  m->alloced_num = 0;
  for (int i = 0; i < OPLMIDI_VOICES; ++i) {
    oplmidi_voice *voice = &m->voices[i];
    memset(voice, 0, sizeof *voice);
    voice->index = (uint8_t)(i % 9);
    voice->op1 = voice_operators[0][i % 9];
    voice->op2 = voice_operators[1][i % 9];
    voice->array = (uint16_t)((i / 9) << 8);
    m->free_list[i] = voice;
  }
}

// Get the next available voice from the freelist.

static oplmidi_voice *get_free_voice(oplmidi *m) {
  if (m->free_num == 0) return NULL;
  oplmidi_voice *result = m->free_list[0];
  m->free_num--;
  for (int i = 0; i < m->free_num; i++) m->free_list[i] = m->free_list[i + 1];
  m->alloced_list[m->alloced_num++] = result;
  return result;
}

static void voice_key_off(oplmidi *m, oplmidi_voice *voice) {
  put_reg(m, (REGS_FREQ_2 + voice->index) | voice->array,
        (uint8_t)(voice->freq >> 8));
}

// Release a voice back to the freelist.

static void release_voice(oplmidi *m, int index) {
  oplmidi_voice *voice = m->alloced_list[index];

  voice_key_off(m, voice);
  voice->channel = NULL;
  voice->note = 0;

  m->alloced_num--;
  for (int i = index; i < m->alloced_num; i++)
    m->alloced_list[i] = m->alloced_list[i + 1];

  // Search to the end of the freelist (This is how Doom behaves!)
  m->free_list[m->free_num++] = voice;
}

// Load data to the specified operator

static void load_operator_data(oplmidi *m, uint16_t op, const genmidi_op *data,
                               bool max_level, uint8_t *volume) {
  // The scale and level fields must be combined for the level register.
  // For the carrier wave we always set the maximum level.
  uint8_t level = data->scale;

  if (max_level)
    level |= 0x3f;
  else
    level |= data->level;

  *volume = level;

  put_reg(m, REGS_LEVEL + op, level);
  put_reg(m, REGS_TREMOLO + op, data->tremolo);
  put_reg(m, REGS_ATTACK + op, data->attack);
  put_reg(m, REGS_SUSTAIN + op, data->sustain);
  put_reg(m, REGS_WAVEFORM + op, data->waveform);
}

// Set the instrument for a particular voice.

static void set_voice_instrument(oplmidi *m, oplmidi_voice *voice,
                                 const struct oplmidi_instr *instr,
                                 uint8_t instr_voice) {
  // Instrument already set for this channel?
  if (voice->instr == instr && voice->instr_voice == instr_voice) return;

  voice->instr = instr;
  voice->instr_voice = instr_voice;

  const genmidi_voice *data = &instr->voices[instr_voice];

  // Are we using modulated feedback mode?
  bool modulating = (data->feedback & 0x01) == 0;

  // Doom loads the second operator first, then the first. The carrier
  // is set to minimum volume until the voice volume is set in
  // set_voice_volume (below). If we are not using modulating mode, we
  // must set both to minimum volume.
  load_operator_data(m, voice->op2 | voice->array, &data->carrier, true,
                     &voice->car_volume);
  load_operator_data(m, voice->op1 | voice->array, &data->modulator,
                     !modulating, &voice->mod_volume);

  // The connection between the two operators, and the OPL3's outputs.
  put_reg(m, (REGS_FEEDBACK + voice->index) | voice->array,
        data->feedback | voice->reg_pan);
}

static void set_voice_volume(oplmidi *m, oplmidi_voice *voice,
                             unsigned volume) {
  const genmidi_voice *opl_voice = &voice->instr->voices[voice->instr_voice];

  voice->note_volume = (uint8_t)volume;

  // Multiply note volume and channel volume to get the actual volume.
  unsigned midi_volume =
      2 * (volume_mapping_table[voice->channel->volume] + 1u);
  unsigned full_volume =
      (volume_mapping_table[voice->note_volume] * midi_volume) >> 9;

  // The volume value to use in the register:
  unsigned car_volume = 0x3f - full_volume;

  // Update the volume register(s) if necessary.
  if (car_volume != (voice->car_volume & 0x3fu)) {
    voice->car_volume = (uint8_t)(car_volume | (voice->car_volume & 0xc0));

    put_reg(m, (REGS_LEVEL + voice->op2) | voice->array, voice->car_volume);

    // If we are using non-modulated feedback mode, we must set the
    // volume for both voices.
    if ((opl_voice->feedback & 0x01) != 0 &&
        opl_voice->modulator.level != 0x3f) {
      unsigned mod_volume = opl_voice->modulator.level;
      if (mod_volume < car_volume) mod_volume = car_volume;

      mod_volume |= voice->mod_volume & 0xc0u;

      if (mod_volume != voice->mod_volume) {
        voice->mod_volume = (uint8_t)mod_volume;
        put_reg(m, (REGS_LEVEL + voice->op1) | voice->array,
              (uint8_t)(mod_volume | (opl_voice->modulator.scale & 0xc0u)));
      }
    }
  }
}

static void set_voice_pan(oplmidi *m, oplmidi_voice *voice, uint8_t pan) {
  const genmidi_voice *opl_voice = &voice->instr->voices[voice->instr_voice];

  voice->reg_pan = pan;
  put_reg(m, (REGS_FEEDBACK + voice->index) | voice->array,
        opl_voice->feedback | pan);
}

// DMX works on MUS's channel numbers, whose percussion is 15 rather than
// MIDI's 9, and the voices give way by channel number.
static oplmidi_channel *channel_for(oplmidi *m, unsigned channel_num) {
  if (channel_num == 9)
    channel_num = 15;
  else if (channel_num == 15)
    channel_num = 9;
  return &m->channels[channel_num];
}

static void key_off_event(oplmidi *m, unsigned channel_num, unsigned key) {
  oplmidi_channel *channel = channel_for(m, channel_num);

  // Turn off voices being used to play this key. If it is a double
  // voice instrument there will be two.
  for (int i = 0; i < m->alloced_num; i++) {
    if (m->alloced_list[i]->channel == channel &&
        m->alloced_list[i]->key == key) {
      release_voice(m, i);
      i--;
    }
  }
}

// When all voices are in use, we must discard an existing voice to play
// a new note. Find and free an existing voice. A voice playing the
// second voice of an instrument goes first, as second voices are
// non-essential; then the highest-numbered channel's, so MIDI channel 1
// is never discarded for MIDI channel 2.

static void replace_existing_voice(oplmidi *m) {
  int result = 0;

  for (int i = 0; i < m->alloced_num; i++) {
    if (m->alloced_list[i]->instr_voice != 0 ||
        m->alloced_list[i]->channel >= m->alloced_list[result]->channel) {
      result = i;
    }
  }

  release_voice(m, result);
}

static uint16_t frequency_for_voice(const oplmidi_voice *voice) {
  const genmidi_voice *gm_voice = &voice->instr->voices[voice->instr_voice];
  int note = voice->note;

  // Apply note offset. Don't apply offset if the instrument is a fixed
  // note instrument.
  if ((voice->instr->flags & GENMIDI_FLAG_FIXED) == 0)
    note += gm_voice->base_note_offset;

  // Avoid possible overflow due to base note offset:
  while (note < 0) note += 12;
  while (note > 95) note -= 12;

  int freq_index = 64 + 32 * note + voice->channel->bend;

  // If this is the second voice of a double voice instrument, the
  // frequency index can be adjusted by the fine tuning field.
  if (voice->instr_voice != 0)
    freq_index += (voice->instr->fine_tuning / 2) - 64;

  if (freq_index < 0) freq_index = 0;

  // The first 7 notes use the start of the table, while consecutive
  // notes loop around the latter part.
  if (freq_index < 284) return frequency_curve[freq_index];

  unsigned sub_index = (unsigned)(freq_index - 284) % (12 * 32);
  unsigned octave = (unsigned)(freq_index - 284) / (12 * 32);

  // Once the seventh octave is reached, things break down. We can only
  // go up to octave 7 as a maximum anyway (the OPL register only has
  // three bits for octave number), but for the notes in octave 7, the
  // first five bits have octave=7, the following notes have octave=6.
  // This 7/6 pattern repeats in following octaves (which are
  // technically impossible to represent anyway).
  if (octave >= 7) octave = 7;

  // Calculate the resulting register value to use for the frequency.
  return (uint16_t)(frequency_curve[sub_index + 284] | (octave << 10));
}

// Update the frequency that a voice is programmed to use.

static void update_voice_frequency(oplmidi *m, oplmidi_voice *voice) {
  uint16_t freq = frequency_for_voice(voice);

  if (voice->freq != freq) {
    put_reg(m, (REGS_FREQ_1 + voice->index) | voice->array, freq & 0xff);
    put_reg(m, (REGS_FREQ_2 + voice->index) | voice->array,
          (uint8_t)((freq >> 8) | 0x20));
    voice->freq = freq;
  }
}

// Program a single voice for an instrument. For a double voice
// instrument (GENMIDI_FLAG_2VOICE), this is called twice for each key on
// event.

static void voice_key_on(oplmidi *m, oplmidi_channel *channel,
                         const struct oplmidi_instr *instrument,
                         uint8_t instrument_voice, unsigned note, unsigned key,
                         unsigned volume) {
  oplmidi_voice *voice = get_free_voice(m);

  if (voice == NULL) return;

  voice->channel = channel;
  voice->key = (uint8_t)key;

  // Work out the note to use. This is normally the same as the key,
  // unless it is a fixed pitch instrument.
  if ((instrument->flags & GENMIDI_FLAG_FIXED) != 0)
    voice->note = instrument->fixed_note;
  else
    voice->note = (uint8_t)note;

  // Program the voice with the instrument data. A voice that already
  // has it keeps its registers, the last note's pan among them, which
  // may have been another channel's: DMX left that so, and it is put
  // right here.
  if (voice->instr == instrument && voice->instr_voice == instrument_voice &&
      voice->reg_pan != channel->pan)
    set_voice_pan(m, voice, channel->pan);
  voice->reg_pan = channel->pan;
  set_voice_instrument(m, voice, instrument, instrument_voice);

  // Set the volume level.
  set_voice_volume(m, voice, volume);

  // Write the frequency value to turn the note on.
  voice->freq = 0;
  update_voice_frequency(m, voice);
}

static void key_on_event(oplmidi *m, unsigned channel_num, unsigned key,
                         unsigned volume) {
  const struct oplmidi_instr *instrument;
  unsigned note = key;

  // A volume of zero means key off.
  if (volume == 0) {
    key_off_event(m, channel_num, key);
    return;
  }

  oplmidi_channel *channel = channel_for(m, channel_num);

  // Percussion channel is treated differently.
  if (channel_num == PERCUSSION_CHANNEL) {
    if (key < 35 || key > 81) return;
    instrument = &PERCUSSION_INSTRS[key - 35];
    note = 60;
  } else {
    instrument = channel->instrument;
  }

  bool double_voice = (instrument->flags & GENMIDI_FLAG_2VOICE) != 0;

  if (m->free_num == 0) replace_existing_voice(m);

  // Find and program a voice for this instrument. If this is a double
  // voice instrument, we must do this twice.
  voice_key_on(m, channel, instrument, 0, note, key, volume);
  if (double_voice) voice_key_on(m, channel, instrument, 1, note, key, volume);
}

static void set_channel_volume(oplmidi *m, oplmidi_channel *channel,
                               unsigned volume) {
  channel->volume = (uint8_t)volume;

  // Update all voices that this channel is using.
  for (int i = 0; i < OPLMIDI_VOICES; ++i) {
    if (m->voices[i].channel == channel)
      set_voice_volume(m, &m->voices[i], m->voices[i].note_volume);
  }
}

static void set_channel_pan(oplmidi *m, oplmidi_channel *channel,
                            unsigned pan) {
  uint8_t reg_pan;

  // The OPL3's first output ($10) is the left. DMX had them backwards,
  // and its "-reverse" put them right, as this does.
  pan = 144 - pan;
  if (pan >= 96)
    reg_pan = 0x10;
  else if (pan <= 48)
    reg_pan = 0x20;
  else
    reg_pan = 0x30;

  if (channel->pan != reg_pan) {
    channel->pan = reg_pan;
    for (int i = 0; i < OPLMIDI_VOICES; i++) {
      if (m->voices[i].channel == channel)
        set_voice_pan(m, &m->voices[i], reg_pan);
    }
  }
}

static void all_notes_off(oplmidi *m, oplmidi_channel *channel) {
  for (int i = 0; i < m->alloced_num; i++) {
    if (m->alloced_list[i]->channel == channel) {
      release_voice(m, i);
      i--;
    }
  }
}

static void pitch_bend(oplmidi *m, oplmidi_channel *channel, int bend) {
  oplmidi_voice *updated[OPLMIDI_VOICES];
  oplmidi_voice *not_updated[OPLMIDI_VOICES];
  int updated_num = 0, not_updated_num = 0;

  channel->bend = (int8_t)bend;

  // Update all voices for this channel, and move them to the end of the
  // allocated list, as Doom does.
  for (int i = 0; i < m->alloced_num; ++i) {
    if (m->alloced_list[i]->channel == channel) {
      update_voice_frequency(m, m->alloced_list[i]);
      updated[updated_num++] = m->alloced_list[i];
    } else {
      not_updated[not_updated_num++] = m->alloced_list[i];
    }
  }
  for (int i = 0; i < not_updated_num; i++) m->alloced_list[i] = not_updated[i];
  for (int i = 0; i < updated_num; i++)
    m->alloced_list[i + not_updated_num] = updated[i];
}

static void controller_event(oplmidi *m, unsigned channel_num,
                             unsigned controller, unsigned param) {
  oplmidi_channel *channel = channel_for(m, channel_num);

  switch (controller) {
  case 7: // volume
    set_channel_volume(m, channel, param);
    break;
  case 10: // pan
    set_channel_pan(m, channel, param);
    break;
  case 120: // all sound off: these voices have no more sound than notes
  case 123: // all notes off
    all_notes_off(m, channel);
    break;
  case 121: // reset all controllers: of the ones here, the bend
    pitch_bend(m, channel, 0);
    break;
  default:
    break;
  }
}

static void message(oplmidi *m, uint8_t status, uint8_t p1, uint8_t p2) {
  unsigned channel_num = status & 0x0f;

  if (!m->ready) {
    init_registers(m);
    m->ready = true;
  }
  switch (status & 0xf0) {
  case 0x80:
    key_off_event(m, channel_num, p1);
    break;
  case 0x90:
    key_on_event(m, channel_num, p1, p2);
    break;
  case 0xb0:
    controller_event(m, channel_num, p1, p2);
    break;
  case 0xc0:
    // Voices already playing keep the instrument they started with.
    channel_for(m, channel_num)->instrument = &MAIN_INSTRS[p1];
    break;
  case 0xe0:
    // Only the top seven bits: this is what Doom does.
    pitch_bend(m, channel_for(m, channel_num), p2 - 64);
    break;
  default: // aftertouch, channel pressure
    break;
  }
}

void oplmidi_reset(oplmidi *m) {
  m->ready = false;
  m->status = 0;
  m->have = 0;
  m->sysex = false;
  for (int i = 0; i < OPLMIDI_CHANNELS; i++) init_channel(&m->channels[i]);
  init_voices(m);
}

void oplmidi_init(oplmidi *m, oplmidi_write_fn write_fn) {
  m->write = write_fn;
  oplmidi_reset(m);
}

void oplmidi_byte(oplmidi *m, uint8_t b) {
  if (b >= 0xf8) return; // real time: a clock, start, stop; anywhere
  if (b & 0x80) {
    m->have = 0;
    m->sysex = b == 0xf0;
    // System exclusive and common cancel running status; what follows
    // them, up to the next status byte, is dropped.
    m->status = b < 0xf0 ? b : 0;
    return;
  }
  if (m->sysex || m->status == 0) return;
  m->data[m->have++] = b;
  // Program change and channel pressure have one data byte.
  if (m->have < ((m->status & 0xe0) == 0xc0 ? 1 : 2)) return;
  m->have = 0;
  message(m, m->status, m->data[0], m->data[1]);
}
