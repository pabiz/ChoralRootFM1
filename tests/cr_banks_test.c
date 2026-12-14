/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 ChoralRoot FM-1 contributors (a fork of Felucca) */
/* Host test of PRESETS going on through the engines (pabiz 0.46-hold-banks, cr_ui.c cu_sound_turn), on the firmware
 * as the emulator builds it:
 * - inside an engine: one place a detent, as before (INIT not on the way);
 * - past the last preset: the next engine of the picker's order, its first preset; before the first: the previous
 *   engine's last; after the last engine: the first again (round through every engine);
 * - an engine left is remembered: OPT + PRESETS back to it lands where PRESETS left it;
 * - OPT held + PRESETS is still the engine picker (nothing loaded until OPT's release);
 * - the favourites filter: only engines with chord favourites, and their favourites; one engine with favourites
 *   alone: round in it, as before. */
#include <os/lock.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../tools/emu/emu_hooks.h"

emu_hal_t emu_hal;
const int8_t emu_keymap[6][EMU_NCOL] = {
    {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    { 5, 11,  4, 10,  3,  9,  2,  8, -1, -1, -1},
    {34, 35, 36, 37, 38, 40, 39, 13,  7,  6, 12},
    {23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33},
    { 0,  1, 15, 14, 17, 16, 19, 18, 20, 21, 22},
    {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
};

#include "../tools/emu/emu_firmware.h"

static int fails, checks;
#define OK(c, ...)                                                      \
    do {                                                                \
        checks++;                                                       \
        if (!(c)) {                                                     \
            fails++;                                                    \
            printf("  FAIL %s:%d: ", __FILE__, __LINE__);               \
        } else {                                                        \
            printf("ok   ");                                            \
        }                                                               \
        printf(__VA_ARGS__);                                            \
        printf("\n");                                                   \
    } while (0)

static uint32_t ceng(void) { return trk[CR_PART_CHORD].eng_req % NENGINES; }
static uint32_t eng_at(int32_t i)                /* the picker's engine i, round */
{
    uint32_t n;
    cu_engine_at(0, &n);
    return cu_engine_at((uint32_t)((i % (int32_t)n + (int32_t)n) % (int32_t)n), 0);
}

int main(void)
{
    uint32_t n, i, last, e1, e_1, k, seen = 0, bad = 0;
    int32_t r;

    emu_flash_open();
    memset(emu_flash, 0xFF, sizeof emu_flash);
    cr_bank_boot();
    cr_settings_boot();
    cr_ui_init();
    cu.page = PG_NONE;
    cu_engine_at(0, &n);
    for (i = 0; i < n; i++)
        printf("    engine %u: %s, %u presets\n", (unsigned)i, ENGINES[eng_at((int32_t)i)]->name,
               (unsigned)pool_count(eng_at((int32_t)i)) - 1u);

    /* inside the engine */
    cu_pool_load(0, eng_at(0), 1);
    r = cu_engine_rank(ceng());
    cu_knob(EN_PRESET, +1);
    OK(ceng() == eng_at(r) && cu_part_pos(0) == 2u, "inside an engine: +1 from 01 is 02 (%s)", ENGINES[ceng()]->name);

    /* past the last preset: the next engine's first */
    last = pool_count(ceng()) - 1u;
    cu_pool_load(0, eng_at(r), last);
    e1 = eng_at(r + 1);
    cu_knob(EN_PRESET, +1);
    OK(ceng() == e1 && cu_part_pos(0) == 1u, "past %s's last (%u): %s 01 (now %s %02u)", ENGINES[eng_at(r)]->name,
       (unsigned)last, ENGINES[e1]->name, ENGINES[ceng()]->name, (unsigned)cu_part_pos(0));

    /* before the first: the previous engine's last */
    cu_knob(EN_PRESET, -1);
    OK(ceng() == eng_at(r) && cu_part_pos(0) == last, "-1 from %s 01: back to %s %u", ENGINES[e1]->name,
       ENGINES[eng_at(r)]->name, (unsigned)last);
    cu_pool_load(0, eng_at(0), 1);
    e_1 = eng_at(-1);
    cu_knob(EN_PRESET, -1);
    OK(ceng() == e_1 && cu_part_pos(0) == pool_count(e_1) - 1u, "-1 from the first engine's 01: the last engine (%s), its last preset",
       ENGINES[e_1]->name);
    cu_knob(EN_PRESET, +1);
    OK(ceng() == eng_at(0) && cu_part_pos(0) == 1u, "+1 from the last engine's last: round to the first engine's 01");

    /* from INIT (00): +1 is 01, -1 the previous engine's last */
    cu_pool_load(0, eng_at(1), 0);
    cu_knob(EN_PRESET, +1);
    bad = ceng() != eng_at(1) || cu_part_pos(0) != 1u;
    cu_pool_load(0, eng_at(1), 0);
    cu_knob(EN_PRESET, -1);
    OK(!bad && ceng() == eng_at(0) && cu_part_pos(0) == pool_count(eng_at(0)) - 1u,
       "on INIT: +1 is 01 of the same engine, -1 the previous engine's last preset");

    /* round through everything, one detent at a time: every engine with presets visited, INIT never */
    cu_pool_load(0, eng_at(0), 1);
    bad = 0;
    for (k = 0, i = 0; i < n; i++)
        k += pool_count(eng_at((int32_t)i)) - 1u;
    for (i = 0; i < k; i++) {
        cu_knob(EN_PRESET, +1);
        seen |= 1u << (uint32_t)cu_engine_rank(ceng());
        bad |= cu_part_pos(0) == 0u;
    }
    OK(!bad && ceng() == eng_at(0) && cu_part_pos(0) == 1u, "%u detents (every preset once): round to the start, INIT never, engines seen 0x%x",
       (unsigned)k, (unsigned)seen);

    /* a fast turn: several detents across the end */
    cu_pool_load(0, eng_at(0), pool_count(eng_at(0)) - 2u);
    cu_knob(EN_PRESET, +3);
    OK(ceng() == eng_at(1) && cu_part_pos(0) == 2u, "+3 from the second-last: the next engine's 02");

    /* the engine left is remembered: OPT + PRESETS back lands there */
    cu_pool_load(0, eng_at(0), 3);
    cu_knob(EN_PRESET, +1);                        /* 04 */
    cu_pool_load(0, eng_at(0), pool_count(eng_at(0)) - 1u);
    cu_knob(EN_PRESET, +1);                        /* the next engine's 01 */
    cu_knob(EN_PRESET, +1);                        /* 02 */
    cu_btn_press(BT_OPT);
    cu_knob(EN_PRESET, -1);
    bad = ceng() != eng_at(1);                     /* (the picker: nothing loaded while OPT is held) */
    cu_btn_release(BT_OPT);
    OK(!bad && ceng() == eng_at(0) && cu_part_pos(0) == pool_count(eng_at(0)) - 1u,
       "OPT + PRESETS still the picker; back on %s it lands where PRESETS left it (its last)", ENGINES[eng_at(0)]->name);
    cu_btn_press(BT_OPT);
    cu_knob(EN_PRESET, +1);
    cu_btn_release(BT_OPT);
    OK(ceng() == eng_at(1) && cu_part_pos(0) == 2u, "OPT + PRESETS to %s: its 02, as PRESETS left it", ENGINES[eng_at(1)]->name);

    /* the favourites filter: favourites in two engines only */
    {
        uint32_t ea = eng_at(0), eb = eng_at(2), tag, id;
        pool_ent_t en;
        (void)crf_unpack(0, 0);
        en = pool_entry(ea, 2);
        if (cu_fav_key(ea, en.kind, en.fk, en.slot, &tag, &id))
            (void)crf_set(tag, id, 1);
        en = pool_entry(ea, 4);
        if (cu_fav_key(ea, en.kind, en.fk, en.slot, &tag, &id))
            (void)crf_set(tag, id, 1);
        en = pool_entry(eb, 3);
        if (cu_fav_key(eb, en.kind, en.fk, en.slot, &tag, &id))
            (void)crf_set(tag, id, 1);
        (void)crf_set_filter(1);
        cu_pool_load(0, ea, 2);
        cu_knob(EN_PRESET, +1);
        bad = ceng() != ea || cu_part_pos(0) != 4u;
        cu_knob(EN_PRESET, +1);
        bad |= ceng() != eb || cu_part_pos(0) != 3u;
        printf("    filter: %s %02u\n", ENGINES[ceng()]->name, (unsigned)cu_part_pos(0));
        cu_knob(EN_PRESET, +1);
        OK(!bad && ceng() == ea && cu_part_pos(0) == 2u,
           "filter on: %s 02 -> 04 -> %s 03 (the engine between has none: passed) -> %s 02 (round)", ENGINES[ea]->name,
           ENGINES[eb]->name, ENGINES[ea]->name);
        cu_knob(EN_PRESET, -1);
        OK(ceng() == eb && cu_part_pos(0) == 3u, "filter on, -1 from the first favourite: the previous engine's last favourite");
        /* one engine with favourites: round in it, as before */
        en = pool_entry(eb, 3);
        if (cu_fav_key(eb, en.kind, en.fk, en.slot, &tag, &id))
            (void)crf_set(tag, id, 0);
        cu_pool_load(0, ea, 4);
        cu_knob(EN_PRESET, +1);
        OK(ceng() == ea && cu_part_pos(0) == 2u, "filter on, favourites in one engine only: round in it (04 -> 02)");
        (void)crf_unpack(0, 0);
        crf_dirty = 0;
    }

    /* the bass part: ALGORITHM on through the engines, OFF once round */
    {
        uint32_t lastb = eng_at(-1);
        cs.bass_on = 1;
        cu_pool_load(1, eng_at(0), pool_count(eng_at(0)) - 1u);
        cs.bass_sound = (uint16_t)(cu_part_pos(1) + 1u);
        cu_knob(EN_ALGO, +1);
        OK(trk[CR_PART_BASS].eng_req % NENGINES == eng_at(1) && cu_part_pos(1) == 1u && cs.bass_sound == 2u && cs.bass_on,
           "ALGORITHM past %s's last: %s 01", ENGINES[eng_at(0)]->name, ENGINES[eng_at(1)]->name);
        cu_knob(EN_ALGO, -1);
        OK(trk[CR_PART_BASS].eng_req % NENGINES == eng_at(0) && cu_part_pos(1) == pool_count(eng_at(0)) - 1u,
           "ALGORITHM -1 from %s 01: %s's last", ENGINES[eng_at(1)]->name, ENGINES[eng_at(0)]->name);
        cu_pool_load(1, eng_at(0), 1);
        cs.bass_sound = 2;
        cu_knob(EN_ALGO, -1);
        bad = cs.bass_sound != 0u;
        cu_knob(EN_ALGO, -1);
        OK(!bad && trk[CR_PART_BASS].eng_req % NENGINES == lastb && cu_part_pos(1) == pool_count(lastb) - 1u && cs.bass_sound,
           "ALGORITHM -1 from the first engine's 01: OFF; -1 again: the last engine (%s), its last", ENGINES[lastb]->name);
        cu_knob(EN_ALGO, +1);
        bad = cs.bass_sound != 0u;
        cu_knob(EN_ALGO, +1);
        OK(!bad && trk[CR_PART_BASS].eng_req % NENGINES == eng_at(0) && cu_part_pos(1) == 1u,
           "ALGORITHM +1 from the last engine's last: OFF; +1: the first engine's 01");
        cu_knob(EN_ALGO, +1);
        OK(trk[CR_PART_BASS].eng_req % NENGINES == eng_at(0) && cu_part_pos(1) == 2u, "inside the bass engine: 01 -> 02");
        /* the BASS layer's SOUND (wrap 0): stops at the ends, OFF the low one */
        cu_sound_turn(1, -5, 0);
        bad = cs.bass_sound != 0u;
        cu_sound_turn(1, -1, 0);
        bad |= cs.bass_sound != 0u;
        cu_pool_load(1, lastb, pool_count(lastb) - 1u);
        cs.bass_sound = (uint16_t)(cu_part_pos(1) + 1u);
        cu_sound_turn(1, +2, 0);
        bad |= trk[CR_PART_BASS].eng_req % NENGINES != lastb || cu_part_pos(1) != pool_count(lastb) - 1u;
        cu_sound_turn(1, -1, 0);
        bad |= cu_part_pos(1) != pool_count(lastb) - 2u;
        cu_pool_load(1, eng_at(1), pool_count(eng_at(1)) - 1u);
        cs.bass_sound = (uint16_t)(cu_part_pos(1) + 1u);
        cu_sound_turn(1, +1, 0);
        OK(!bad && trk[CR_PART_BASS].eng_req % NENGINES == eng_at(2) && cu_part_pos(1) == 1u,
           "BASS layer SOUND: down to OFF and stays; the last engine's last stays; across engines in between");
    }

    printf("cr_banks_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
