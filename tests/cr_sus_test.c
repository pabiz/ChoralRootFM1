/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 ChoralRoot FM-1 contributors (a fork of Felucca) */
/* Host test of the FM-1 MIDI sustain (cr_out.c cr_ext_sus) -- built on cr_trans_test.c.
 * Host test of TRANSPOSE (firmware/src/cr_out.c: the part's P_TRANS applied where the engine's streams enter the
 * parts; docs/VA.md, docs/INTEGRATION.md): the sound side through tests/hostsim.c (HOST_CR_OUT), the ChoralRoot engine and
 * cr_out.c as the emulator includes them; the stream callbacks driven directly.
 *   sh tests/run_cr_tests.sh
 * Checks: +12 / -24 / 0 move the part's voices, clamped to 0..127; the MIDI out is not transposed; a P_TRANS change
 * while notes sound keeps them (their note-offs end them) and applies to the next chord; panic; the other part keeps
 * its own; a re-routed note still ends. */
#define HOST_CR_OUT 1                                /* as choralroot.c: cr_out.c's events_block (below) */
#define main hostsim_main
#include "hostsim.c"
#undef main
#define cr_param_t cr_eparam_t
#include "../firmware/src/cr_engine.h"
#include "../firmware/src/cr_engine.c"
#undef cr_param_t
#include "../firmware/src/cr_loop.h"
#include "../firmware/src/cr_loop.c"
static void fm1_irq_off(void) {}                 /* (the HAL's: no ISR on the host) */
static void fm1_irq_on(void) {}
#include "../firmware/src/cr_out.c"

static int fails, checks;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        checks++;                                                       \
        if (!(c)) {                                                     \
            fails++;                                                    \
            printf("  FAIL %s:%d: ", __FILE__, __LINE__);               \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
        }                                                               \
    } while (0)

static int gated(const track_t *t, uint32_t note)   /* a voice of the part holds note */
{
    uint32_t i;
    for (i = 0; i < NVOICE; i++)
        if (t->v[i].active && t->v[i].gate && t->v[i].note == note)
            return 1;
    return 0;
}
static uint32_t ngated(const track_t *t)
{
    uint32_t i, n = 0;
    for (i = 0; i < NVOICE; i++)
        n += t->v[i].active && t->v[i].gate;
    return n;
}
static uint32_t midi_last_note(void)             /* the latest note-on in the USB MIDI out queue, 0xFF = none */
{
    uint32_t i, n = 0xFFu;
    for (i = mo_r; i != mo_w; i++)
        if ((midi_out_q[i % MQ] & 0x0Fu) == 0x09u)
            n = (midi_out_q[i % MQ] >> 16) & 0x7Fu;
    mo_r = mo_w;
    return n;
}

/* (hostsim.c's host_tracks_init / host_preset: not with HOST_CR_OUT) */
static void t_tracks_init(void)                  /* the defaults, as felucca_init */
{
    uint32_t i, k;
    for (i = 0; i < G_COUNT; i++)
        song.g[i] = GP[i].def;
    for (k = 0; k < NTRK; k++)
        for (i = 0; i < P_E0; i++)
            trk[k].p[i] = TP[i].def;
    song.master_q12 = 4096;
}
static void t_preset(track_t *t, uint32_t e, uint32_t pi)   /* engine e's factory preset pi, switched at once */
{
    const preset_t *p = &ENGINES[e]->presets[pi];
    uint32_t i;
    t->eng_req = t->engine = (uint8_t)e;
    t->preset = (uint8_t)pi;
    for (i = 0; i < 8u; i++)
        t->p[P_E0 + i] = p->e[i];
    t->p[P_ATK] = p->env[0];
    t->p[P_DEC] = p->env[1];
    t->p[P_SUS] = p->env[2];
    t->p[P_REL] = p->env[3];
    t->p[P_ED_FLT] = p->fenv;
}


int main(void)
{
    track_t *c = &trk[CR_PART_CHORD], *b = &trk[CR_PART_BASS];
    t_tracks_init();
    usb.config = 1;
    t_preset(c, 7, 0);
    t_preset(b, 7, 0);
    c->p[P_VOICE] = V_POLY;
    b->p[P_VOICE] = V_MONO;
    /* no pedal: a key let go ends */
    cr_cb_note_on(0, CR_STREAM_MAIN, 60, 100);
    cr_cb_note_off(0, CR_STREAM_MAIN, 60);
    CHECK(!ngated(c), "no pedal: released");
    /* CC 64 down on the Perform channel (part 0): the FM-1's keys are held */
    midi_event(0xB0u, 0, 64, 127);
    CHECK(cr_smk_sus_on, "CC 64 127 on Perform: sustain on");
    cr_cb_note_on(0, CR_STREAM_MAIN, 60, 100);
    cr_cb_note_on(0, CR_STREAM_MAIN, 64, 100);
    cr_cb_note_on(0, CR_STREAM_BASS, 36, 100);
    cr_cb_note_off(0, CR_STREAM_MAIN, 60);
    cr_cb_note_off(0, CR_STREAM_MAIN, 64);
    cr_cb_note_off(0, CR_STREAM_BASS, 36);
    CHECK(gated(c, 60) && gated(c, 64) && gated(b, 36), "pedal down: chord and bass keep sounding after release");
    /* the same key again: it restarts, one note */
    cr_cb_note_on(0, CR_STREAM_MAIN, 60, 100);
    cr_cb_note_off(0, CR_STREAM_MAIN, 60);
    CHECK(gated(c, 60), "pedal down: re-struck key still held");
    /* Bass channel also down, Perform up: still held */
    midi_event(0xB0u, 1, 64, 127);
    midi_event(0xB0u, 0, 64, 0);
    CHECK(cr_smk_sus_on && gated(c, 64), "Perform up, Bass still down: held");
    /* both up: everything ends */
    midi_event(0xB0u, 1, 64, 0);
    CHECK(!cr_smk_sus_on && !ngated(c) && !ngated(b), "both up: all held notes end (%u %u)", ngated(c), ngated(b));
    /* a key still down when the pedal comes up keeps sounding until let go */
    midi_event(0xB0u, 0, 64, 127);
    cr_cb_note_on(0, CR_STREAM_MAIN, 67, 100);
    midi_event(0xB0u, 0, 64, 0);
    CHECK(gated(c, 67), "key still down at pedal up: sounds on");
    cr_cb_note_off(0, CR_STREAM_MAIN, 67);
    CHECK(!ngated(c), "then let go: ends");
    /* MIDI notes on Perform: pedal holds them too (unchanged) */
    midi_event(0xB0u, 0, 64, 127);
    midi_event(0x90u, 0, 72, 100);
    midi_event(0x80u, 0, 72, 0);
    CHECK(gated(c, 72), "MIDI note held by CC 64 as before");
    midi_event(0xB0u, 0, 64, 0);
    CHECK(!gated(c, 72), "MIDI note released with the pedal");
    /* panic under pedal clears held marks */
    midi_event(0xB0u, 0, 64, 127);
    cr_cb_note_on(0, CR_STREAM_MAIN, 60, 100);
    cr_cb_note_off(0, CR_STREAM_MAIN, 60);
    cr_cb_all_off(0, CR_STREAM_MAIN);
    CHECK(!ngated(c), "panic under pedal: off");
    cr_cb_note_on(0, CR_STREAM_MAIN, 62, 100);
    midi_event(0xB0u, 0, 64, 0);
    CHECK(gated(c, 62), "after panic: a key down keeps sounding at pedal up");
    cr_cb_note_off(0, CR_STREAM_MAIN, 62);
    /* CC 121 resets the pedal */
    midi_event(0xB0u, 0, 64, 127);
    cr_cb_note_on(0, CR_STREAM_MAIN, 65, 100);
    cr_cb_note_off(0, CR_STREAM_MAIN, 65);
    midi_event(0xB0u, 0, 121, 0);
    CHECK(!cr_smk_sus_on && !ngated(c), "CC 121: pedal up, held notes end");

    /* the arpeggiator: with CC 64 down, the arp runs on after the keys are let go (the engine latches) */
    {
        static uint32_t ons;
        uint32_t t = 0, before, i;
        cr_init(&cr, &CR_OUT);
        cr_set_tempo(&cr, 120);
        cr_set_perform_mode(&cr, CR_PM_ARP);
        cr_set_perform(&cr, 1);
        cr_tick(&cr, t);
        cr_mod(&cr, CR_MOD_MAJ, 1);
        cr_key(&cr, 60, 100, 1);
        for (i = 0; i < 200; i++) cr_tick(&cr, t += 5);
        midi_event(0xB0u, 0, 64, 127);
        CHECK(cr.sticky, "pedal down: the engine latches");
        cr_key(&cr, 60, 100, 0);
        cr_mod(&cr, CR_MOD_MAJ, 0);
        before = cr_out_notes;
        for (i = 0; i < 400; i++) cr_tick(&cr, t += 5);   /* 2 s */
        CHECK(cr_out_notes > before + 3, "pedal down, keys up: the arp keeps playing (%u new notes)", cr_out_notes - before);
        CHECK(ngated(c) <= 1u, "pedal down, arp: its steps are not held into a pad (%u voices gated)", ngated(c));
        midi_event(0xB0u, 0, 64, 0);
        CHECK(!cr.sticky, "pedal up: latch back off");
        for (i = 0; i < 20; i++) cr_tick(&cr, t += 5);
        before = cr_out_notes;
        for (i = 0; i < 400; i++) cr_tick(&cr, t += 5);
        CHECK(cr_out_notes == before && !ngated(c), "pedal up: the arp stops (%u notes, %u held)", cr_out_notes - before, ngated(c));
        /* the UI's LATCH stays on through a pedal */
        {
            cr_ev_in_t e = {0};
            e.op = CRE_STICKY; e.v = 1; cr_apply(&e);
            midi_event(0xB0u, 0, 64, 127); midi_event(0xB0u, 0, 64, 0);
            CHECK(cr.sticky, "UI LATCH on: still latched after the pedal");
            e.v = 0; cr_apply(&e);
            CHECK(!cr.sticky, "UI LATCH off");
        }
        (void)ons;
    }
    printf("cr_sus_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
