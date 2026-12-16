/* SPDX-License-Identifier: MPL-2.0 */
/* FLORA on the FM-1: the panel, the screen, MIDI and the settings around the engine (flora_engine.c).
 *
 *   The keys:     F3 .. C4 (the eight lowest) are the chord buttons: DIM, MIN, MAJ, SUS, 6, m7, M7, 9.
 *                 C#4 .. G5 pick the root. Hold chord buttons, then play roots (or the other way round).
 *   The buttons:  ARP perform mode, SEQ hold, PLAY / REC the chord looper (REC held: clear), SEL bass,
 *                 GLO MIDI out, HOME all notes off, SAVE, OCT- / OCT+.
 *                 FX, ENV, LFO, EDIT held: K1..K4 edit that page of the sound.
 *   The encoders: SELECT key (off, C .. B), ALGO voicing, PRESET sound; K1 tempo, K2 rate, K3 tone, K4 space.
 *
 * Part of the unity build (device/unity.c, host/plat_host.c), after the platform: gfx.c and announce.c are in
 * scope. The engine is its own unit (fm1.toml o2). */
#include "flora_engine.h"

#define SET_MAGIC 0x464C5231u            /* "FLR1" */
typedef struct {
    uint32_t magic;
    fl_params_t p;
} settings_t;
static settings_t set;
static uint8_t set_dirty;

#define MOD_KEYS 8u                      /* keys 0..7: the chord buttons */
#define MOD_MASK 0xFFu
#define KEY_NOTE0 53                     /* key 0 is F3 */

static const char *const MOD_NAME[8] = {"DIM", "MIN", "MAJ", "SUS", "6", "m7", "M7", "9"};
static const char *const KEY_NAME[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
static const char *const DIV_NAME[6] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};

/* the knob pages: K1..K4 under each */
enum { PG_MAIN, PG_FX, PG_ENV, PG_LFO, PG_EDIT, NPG };
static const char *const PAGE_NAME[NPG] = {"PLAY", "FX", "ENV", "LFO", "EDIT"};
static const char *const KNOB_NAME[NPG][4] = {
    {"TEMPO", "RATE", "TONE", "SPACE"},
    {"CHORUS", "DELAY", "REVERB", "BASS"},
    {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"},
    {"VIBRATO", "WOBBLE", "LFO RATE", "LEVEL"},
    {"CUTOFF", "RESO", "ENV AMT", "COLOUR"},
};

/* ------------------------------------------------------------------ audio --- */
static void midi_hook(uint8_t st, uint8_t d1, uint8_t d2)   /* the engine's notes, out to USB (the render) */
{
    plat_midi_send((uint32_t)(st >> 4) | (uint32_t)st << 8 | (uint32_t)d1 << 16 | (uint32_t)d2 << 24, TO_USB);
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float buf[2u * APP_BLOCK];
    static float gain_now;
    float gain = (float)master_q12 / 4096.0f * 8300000.0f;
    uint32_t i, done = 0;
    while (done < n) {
        uint32_t m = n - done > APP_BLOCK ? APP_BLOCK : n - done;
        fl_render(buf, m);
        for (i = 0; i < m; i++) {
            gain_now += (gain - gain_now) * 0.004f;   /* MASTER glides: no click */
            lr[2u * (done + i)] = (int32_t)(buf[2u * i] * gain_now);
            lr[2u * (done + i) + 1u] = (int32_t)(buf[2u * i + 1u] * gain_now);
        }
        done += m;
    }
}

void app_panic(void) { fl_panic_now(); }

/* --------------------------------------------------------------- settings --- */
static void settings_defaults(void)
{
    set.magic = SET_MAGIC;
    fl_defaults(&set.p);
}

static void settings_load(void)
{
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || set.magic != SET_MAGIC ||
        !fl_params_valid(&set.p))
        settings_defaults();
    fl_params = set.p;
}

static void touch_setting(void)          /* the UI changed set.p: the engine follows, SAVE lights */
{
    fl_params = set.p;
    set_dirty = 1;
}

void app_init(void)
{
    fl_init();
    settings_load();
    fl_midi_hook = midi_hook;
}

/* --------------------------------------------------------------------- UI --- */
static struct {
    char msg[2][24];
    uint32_t msg_until;
    uint32_t keys, btn, mods, midi_mods;
    uint32_t rec_t;                      /* when REC went down */
    uint8_t rec_down;                    /* REC held and not acted on yet */
    uint32_t enc_t[NE];                  /* the last turn: fast turns step further */
    uint32_t page_used;                  /* a page button turned a knob while held (no message on release) */
    uint32_t serial;                     /* the engine's chord, as last drawn */
    uint32_t loop_drawn;
    uint8_t redraw;
} ui;

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

static void say_int(const char *what, int32_t v)
{
    char t[12];
    int_text(v, t);
    app_say(what, t);
}

static void rate_text(char *t)           /* what RATE means in this mode */
{
    t[0] = 0;
    switch (set.p.perf) {
    case FL_PERF_CHORD: text_cat(t, "-"); break;
    case FL_PERF_STRUM:
        int_text(5 + set.p.rate * 150 / 127, t);
        text_cat(t, "ms");
        break;
    case FL_PERF_PATTERN:
        text_cat(t, "PAT ");
        int_text(1 + set.p.rate * 8 / 128, t + 4);
        break;
    default: text_cat(t, DIV_NAME[set.p.rate * 6 / 128]); break;
    }
}

static void key_text(char *t)
{
    t[0] = 0;
    text_cat(t, set.p.key < 0 ? "OFF" : KEY_NAME[set.p.key]);
}

static void octave_text(char *t)
{
    t[0] = set.p.octave < 0 ? '-' : '+';
    t[1] = (char)('0' + (set.p.octave < 0 ? -set.p.octave : set.p.octave));
    t[2] = 0;
}

/* a screen reader that has just started listening (or asks) hears the whole screen */
static void speak(void)
{
    char t[120], r[12];
    if (ann_on() && ann_where()) {
        t[0] = 0;
        text_cat(t, APP_NAME ". ");
        text_cat(t, FL_PRESET_NAME[set.p.preset]);
        text_cat(t, ". ");
        text_cat(t, FL_PERF_NAME[set.p.perf]);
        rate_text(r);
        text_cat(t, " ");
        text_cat(t, r);
        text_cat(t, ". KEY ");
        key_text(r);
        text_cat(t, r);
        if (fl_view.name[0]) {
            text_cat(t, ". CHORD ");
            text_cat(t, (const char *)fl_view.name);
        }
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

static int page_now(void)                /* the page whose button is held (the first, if more) */
{
    if (ui.btn >> B_FX & 1u)
        return PG_FX;
    if (ui.btn >> B_ENV & 1u)
        return PG_ENV;
    if (ui.btn >> B_LFO & 1u)
        return PG_LFO;
    if (ui.btn >> B_EDIT & 1u)
        return PG_EDIT;
    return PG_MAIN;
}

static uint8_t *knob_ref(int page, int k)   /* the 0..127 byte a knob edits (MAIN's are handled apart) */
{
    fl_sound_t *s = &set.p.sound[set.p.preset];
    switch (page) {
    case PG_FX: return k == 0 ? &s->chorus : k == 1 ? &s->delay : k == 2 ? &s->reverb : &set.p.bass_level;
    case PG_ENV: return k == 0 ? &s->attack : k == 1 ? &s->decay : k == 2 ? &s->sustain : &s->release;
    case PG_LFO: return k == 0 ? &s->vib : k == 1 ? &s->lfo_filter : k == 2 ? &s->lfo_rate : &s->level;
    case PG_EDIT: return k == 0 ? &s->cutoff : k == 1 ? &s->reso : k == 2 ? &s->env_amt : &s->detune;
    default: return 0;
    }
}

static int32_t knob_value(int page, int k)
{
    if (page == PG_MAIN)
        return k == 0 ? set.p.bpm : k == 1 ? set.p.rate : k == 2 ? set.p.tone : set.p.space;
    return *knob_ref(page, k);
}

static void knob_turn(int page, int k, int32_t d)
{
    char t[12];
    if (page == PG_MAIN) {
        switch (k) {
        case 0:
            set.p.bpm = (uint8_t)clamp(set.p.bpm + d, 40, 240);
            say_int("TEMPO", set.p.bpm);
            break;
        case 1:
            set.p.rate = (uint8_t)clamp(set.p.rate + d, 0, 127);
            rate_text(t);
            app_say("RATE", t);
            break;
        case 2:
            set.p.tone = (int8_t)clamp(set.p.tone + d, -64, 63);
            say_int("TONE", set.p.tone);
            break;
        default:
            set.p.space = (uint8_t)clamp(set.p.space + d, 0, 127);
            say_int("SPACE", set.p.space);
            break;
        }
    } else {
        uint8_t *v = knob_ref(page, k);
        *v = (uint8_t)clamp(*v + d, 0, 127);
        say_int(KNOB_NAME[page][k], *v);
    }
    touch_setting();
}

static void wave_turn(int32_t d)         /* EDIT held + ALGO: the sound's wave / ratio / drawbars */
{
    static const uint8_t NWAVE[4] = {3, 8, 1, 2};   /* per engine */
    static const char *const VA_W[3] = {"SAW", "SQUARE", "SAW+SQR"};
    static const char *const FM_W[8] = {"1:1", "1:2", "1:3.5", "1:0.5", "1:7", "1:1.41", "1:3", "1:14"};
    static const char *const ORG_W[2] = {"4 BARS", "5 BARS"};
    fl_sound_t *s = &set.p.sound[set.p.preset];
    int n = NWAVE[s->engine];
    s->wave = (uint8_t)(((int)s->wave + d % n + n) % n);
    touch_setting();
    app_say("WAVE", s->engine == FL_ENG_VA ? VA_W[s->wave] : s->engine == FL_ENG_FM ? FM_W[s->wave]
                    : s->engine == FL_ENG_ORGAN ? ORG_W[s->wave] : "REED");
}

static void midi_in_poll(void)           /* MIDI in, any channel: F3..C4 the chord buttons, the rest roots */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = pkt >> 24;
        int on = (st & 0xF0u) == 0x90u && d2, off = (st & 0xF0u) == 0x80u || ((st & 0xF0u) == 0x90u && !d2);
        if (!on && !off)
            continue;
        if (d1 >= KEY_NOTE0 && d1 < KEY_NOTE0 + MOD_KEYS) {
            uint32_t bit = 1u << (d1 - KEY_NOTE0);
            ui.midi_mods = on ? ui.midi_mods | bit : ui.midi_mods & ~bit;
            fl_post(FL_EV_MODS, 0, (uint8_t)(ui.mods | ui.midi_mods));
        } else {
            fl_post(on ? FL_EV_ROOT_ON : FL_EV_ROOT_OFF, (uint8_t)d1, (uint8_t)(ui.mods | ui.midi_mods));
        }
    }
}

static void button_press(uint32_t k)
{
    char t[8];
    switch (k) {
    case B_ARP:
        set.p.perf = (uint8_t)((set.p.perf + 1u) % FL_NPERF);
        touch_setting();
        app_say("MODE", FL_PERF_NAME[set.p.perf]);
        break;
    case B_SEQ:
        set.p.hold ^= 1u;
        touch_setting();
        if (!set.p.hold)
            fl_post(FL_EV_HOLD_OFF, 0, 0);
        app_say("HOLD", set.p.hold ? "ON" : "OFF");
        break;
    case B_PLAY:
        fl_post(FL_EV_LOOP_PLAY, 0, 0);
        app_say("LOOP", fl_view.loop_state == 2 ? "STOP" : fl_view.loop_state ? "PLAY" : "EMPTY");
        break;
    case B_REC:
        ui.rec_t = plat_ms();            /* acts on release, or after a second held */
        ui.rec_down = 1;
        break;
    case B_SEL:
        set.p.bass = (uint8_t)((set.p.bass + 1u) % 3u);
        touch_setting();
        app_say("BASS", set.p.bass == 0 ? "OFF" : set.p.bass == 1 ? "ROOT" : "PULSE");
        break;
    case B_GLO:
        set.p.midi_out ^= 1u;
        touch_setting();
        app_say("MIDI OUT", set.p.midi_out ? "ON" : "OFF");
        break;
    case B_HOME:
        fl_post(FL_EV_PANIC, 0, 0);
        app_say("ALL", "NOTES OFF");
        break;
    case B_SAVE:
        set.magic = SET_MAGIC;
        if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
            set_dirty = 0;
            app_say("SAVED", "");
        } else {
            app_say("SAVE", "FAILED");
        }
        break;
    case B_OCTDN:
    case B_OCTUP:
        set.p.octave = (int8_t)clamp(set.p.octave + (k == B_OCTUP ? 1 : -1), -2, 2);
        touch_setting();
        octave_text(t);
        app_say("OCTAVE", t);
        break;
    default:                             /* FX, ENV, LFO, EDIT: pages while held */
        ui.page_used &= ~(1u << k);
        break;
    }
}

static void button_release(uint32_t k)
{
    if (k == B_REC && ui.rec_down) {
        ui.rec_down = 0;
        fl_post(FL_EV_LOOP_REC, 0, 0);
        app_say("LOOP", fl_view.loop_state == 1 ? "PLAY" : "REC");
    } else if ((k == B_FX || k == B_ENV || k == B_LFO || k == B_EDIT) && !(ui.page_used >> k & 1u)) {
        static const char *const HELP[NPG] = {"", "CHO DLY REV BASS", "A D S R", "VIB WOB RATE LVL",
                                              "CUT RES ENV COL"};
        app_say(PAGE_NAME[k == B_FX ? PG_FX : k == B_ENV ? PG_ENV : k == B_LFO ? PG_LFO : PG_EDIT],
                HELP[k == B_FX ? PG_FX : k == B_ENV ? PG_ENV : k == B_LFO ? PG_LFO : PG_EDIT]);
    }
}

static void input(void)
{
    uint32_t keys = plat_keys(), btn = plat_buttons(), k, mods, now = plat_ms();
    int32_t e;
    /* the chord buttons first: a root pressed in the same scan takes them */
    mods = keys & MOD_MASK;
    if (mods != ui.mods) {
        ui.mods = mods;
        fl_post(FL_EV_MODS, 0, (uint8_t)(mods | ui.midi_mods));
        if (mods & ~(ui.keys & MOD_MASK)) {   /* a chord button pressed with no root: name it, for learning */
            for (k = 0; k < MOD_KEYS; k++)
                if ((mods >> k & 1u) && !(ui.keys >> k & 1u) && !(ui.keys & ~MOD_MASK))
                    app_say("CHORD", MOD_NAME[k]);
        }
    }
    for (k = MOD_KEYS; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit))
            fl_post(FL_EV_ROOT_ON, (uint8_t)(KEY_NOTE0 + (int)k), (uint8_t)(mods | ui.midi_mods));
        else if (!(keys & bit) && (ui.keys & bit))
            fl_post(FL_EV_ROOT_OFF, (uint8_t)(KEY_NOTE0 + (int)k), 0);
    }
    midi_in_poll();
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if ((btn & bit) && !(ui.btn & bit))
            button_press(k);
        else if (!(btn & bit) && (ui.btn & bit))
            button_release(k);
    }
    ui.btn = btn;
    if (ui.rec_down && (btn >> B_REC & 1u) && (int32_t)(now - ui.rec_t) >= 1000) {   /* REC held a second: clear */
        ui.rec_down = 0;
        fl_post(FL_EV_LOOP_CLEAR, 0, 0);
        app_say("LOOP", "CLEARED");
    }
    for (k = 0; k < NE; k++) {
        int pg = page_now();
        int32_t step;
        if ((e = plat_enc((int)k)) == 0)
            continue;
        step = now - ui.enc_t[k] < 40u ? 4 : 1;     /* fast turns go further */
        ui.enc_t[k] = now;
        if (pg != PG_MAIN)
            ui.page_used |= 1u << (pg == PG_FX ? B_FX : pg == PG_ENV ? B_ENV : pg == PG_LFO ? B_LFO : B_EDIT);
        switch (k) {
        case EN_SELECT:
            set.p.key = (int8_t)clamp(set.p.key + e, -1, 11);
            touch_setting();
            app_say("KEY", set.p.key < 0 ? "OFF" : KEY_NAME[set.p.key]);
            break;
        case EN_ALGO:
            if (pg == PG_EDIT) {
                wave_turn(e);
            } else {
                set.p.voicing = (uint8_t)((set.p.voicing + (uint32_t)(e % FL_NVOICING) + FL_NVOICING) % FL_NVOICING);
                touch_setting();
                app_say("VOICING", FL_VOICING_NAME[set.p.voicing]);
            }
            break;
        case EN_PRESET:
            set.p.preset = (uint8_t)((set.p.preset + (uint32_t)(e % FL_NPRESETS) + FL_NPRESETS) % FL_NPRESETS);
            touch_setting();
            app_say("SOUND", FL_PRESET_NAME[set.p.preset]);
            break;
        default:
            knob_turn(pg, (int)(k - EN_K1), e * step);
            break;
        }
    }
    if (keys != ui.keys)
        ui.redraw = 1;
    ui.keys = keys;
    {
        uint32_t lit = (set_dirty ? 1u << B_SAVE : 0u) | (set.p.hold ? 1u << B_SEQ : 0u) |
                       (set.p.perf != FL_PERF_CHORD ? 1u << B_ARP : 0u) | (set.p.bass ? 1u << B_SEL : 0u) |
                       (set.p.midi_out ? 1u << B_GLO : 0u) | (fl_view.loop_state == 1 ? 1u << B_REC : 0u) |
                       (fl_view.loop_state == 2 ? LED_PLAY_GREEN : 0u) | (btn & ~(1u << B_PLAY));
        plat_lights(lit, keys, 0, MOD_MASK, 1);   /* the chord buttons glow: where they are, in the dark */
    }
}

void app_input_only(void) { input(); }

/* ----------------------------------------------------------------- screen --- */
static void note_text(int note, char *b)
{
    char o[6];
    b[0] = 0;
    text_cat(b, KEY_NAME[note % 12]);
    int_text(note / 12 - 1, o);
    text_cat(b, o);
}

static void draw_header(void)
{
    uint32_t now = plat_ms();
    cv_begin(240, 32, C_BLACK);
    if (now < ui.msg_until) {
        int32_t x = cv_text(8, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {
        const char *p = FL_PRESET_NAME[set.p.preset];
        cv_text(8, 6, &FONT_B, APP_NAME, C_WHITE);
        cv_text(232 - text_w(&FONT_B, p), 6, &FONT_B, p, C_HI);
    }
    cv_rect(0, 31, 240, 1, C_LINE);
    cv_blit(0, 0);
}

static void draw_chord(void)             /* the chord's name, big, and its notes */
{
    char t[64], n[8];
    const char *name = (const char *)fl_view.name;
    int i;
    cv_begin(240, 80, C_BLACK);
    if (name[0]) {
        int32_t w = text_w(&FONT_L, name);
        if (w <= 232)
            cv_text((240 - w) / 2, 8, &FONT_L, name, C_HI);
        else
            cv_text((240 - text_w(&FONT_B, name)) / 2, 16, &FONT_B, name, C_HI);
        t[0] = 0;
        for (i = 0; i < fl_view.nnotes; i++) {
            note_text(fl_view.notes[i], n);
            text_cat(t, n);
            text_cat(t, " ");
        }
        if (fl_view.bass_note) {
            text_cat(t, "/ ");
            note_text(fl_view.bass_note, n);
            text_cat(t, n);
        }
        cv_text((240 - text_w(&FONT_XS, t)) / 2, 62, &FONT_XS, t, C_GRAY);
    } else {
        /* nothing sounds: the chord buttons held, or how to start */
        uint32_t m = ui.mods | ui.midi_mods;
        t[0] = 0;
        for (i = 0; i < 8; i++)
            if (m >> i & 1u) {
                text_cat(t, MOD_NAME[i]);
                text_cat(t, " ");
            }
        if (t[0])
            cv_text((240 - text_w(&FONT_B, t)) / 2, 24, &FONT_B, t, C_AMB);
        else
            cv_text((240 - text_w(&FONT_XS, "CHORD KEYS F3-C4  +  A ROOT")) / 2, 32, &FONT_XS,
                    "CHORD KEYS F3-C4  +  A ROOT", C_DIM);
    }
    cv_blit(0, 32);
}

static void draw_keyboard(void)          /* C3 .. B5: the voicing lit, the bass marked under */
{
    static const uint8_t WHITE_PC[7] = {0, 2, 4, 5, 7, 9, 11};
    static const int8_t BLACK_AFTER[7] = {1, 1, 0, 1, 1, 1, 0};   /* a black key after this white one */
    int o, w, i;
    cv_begin(240, 40, C_BLACK);
    for (o = 0; o < 3; o++)
        for (w = 0; w < 7; w++) {
            int note = 48 + 12 * o + WHITE_PC[w], x = 4 + (o * 7 + w) * 11, lit = 0;
            for (i = 0; i < fl_view.nnotes; i++)
                lit |= fl_view.notes[i] == note;
            cv_rect(x, 4, 10, 30, lit ? C_HI : C_GRAY);
        }
    for (o = 0; o < 3; o++)
        for (w = 0; w < 7; w++) {
            int note = 48 + 12 * o + WHITE_PC[w] + 1, x = 4 + (o * 7 + w) * 11 + 7, lit = 0;
            if (!BLACK_AFTER[w])
                continue;
            for (i = 0; i < fl_view.nnotes; i++)
                lit |= fl_view.notes[i] == note;
            cv_rect(x, 4, 7, 18, lit ? C_AMB : C_LINE);
        }
    if (fl_view.bass_note) {             /* the bass's pitch class, a mark under its white / black key */
        int pc = fl_view.bass_note % 12, x = 4;
        for (w = 0; w < 7; w++)
            if (WHITE_PC[w] == pc)
                x = 4 + w * 11 + 2;
            else if (WHITE_PC[w] + 1 == pc)
                x = 4 + w * 11 + 8;
        cv_rect(x, 36, 6, 3, C_WHITE);
    }
    cv_blit(0, 112);
}

static void field(int32_t x, int32_t y, const char *label, const char *value)
{
    int32_t e = cv_text(x, y, &FONT_XS, label, C_GRAY);
    cv_text(e + 4, y, &FONT_XS, value, C_HI);
}

static void draw_status(void)            /* mode, rate, key, voicing, octave, tempo, hold, bass, the loop */
{
    char t[16];
    cv_begin(240, 48, C_BLACK);
    field(6, 2, "MODE", FL_PERF_NAME[set.p.perf]);
    rate_text(t);
    field(128, 2, "RATE", t);
    key_text(t);
    field(6, 16, "KEY", t);
    field(66, 16, "VOICE", FL_VOICING_NAME[set.p.voicing]);
    octave_text(t);
    field(178, 16, "OCT", t);
    int_text(set.p.bpm, t);
    field(6, 30, "BPM", t);
    field(66, 30, "HOLD", set.p.hold ? "ON" : "OFF");
    field(128, 30, "BASS", set.p.bass == 0 ? "OFF" : set.p.bass == 1 ? "ROOT" : "PULSE");
    /* the loop: a bar while it plays, red while it records */
    if (fl_view.loop_state) {
        uint32_t st = fl_view.loop_state;
        int32_t w = st == 2 ? (int32_t)(fl_view.loop_pos * 226u / 1024u) : 226;
        cv_rect(6, 44, 228, 3, C_LINE);
        cv_rect(7, 45, w, 1, st == 1 ? RGB(232, 60, 60) : st == 2 ? C_HI : C_DIM);
    }
    cv_blit(0, 152);
}

static void draw_knobs(void)             /* K1..K4 of the page held (PLAY's when none) */
{
    int pg = page_now(), k;
    char t[12];
    cv_begin(240, 40, C_BLACK);
    cv_rect(0, 0, 240, 1, C_LINE);
    for (k = 0; k < 4; k++) {
        int32_t x = 4 + k * 59, v = knob_value(pg, k);
        if (pg == PG_MAIN && k == 1)
            rate_text(t);
        else
            int_text(v, t);
        cv_text(x, 6, &FONT_XS, KNOB_NAME[pg][k], pg == PG_MAIN ? C_GRAY : C_AMB);
        cv_text(x, 20, &FONT_S, t, C_WHITE);
    }
    cv_blit(0, 200);
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw = 1;
}

void app_frame(void)
{
    static uint32_t last_btn, last_msg, last_set;
    uint32_t now = plat_ms(), sig;
    input();
    speak();
    /* what changed: the settings (a cheap sum), the chord, a message ending, the pages held, the loop */
    {
        const uint8_t *b = (const uint8_t *)&set.p;
        uint32_t i;
        sig = 0;
        for (i = 0; i < sizeof set.p; i++)
            sig = sig * 31u + b[i];
    }
    if (sig != last_set || ui.btn != last_btn) {
        last_set = sig;
        last_btn = ui.btn;
        ui.redraw = 1;
    }
    if (ui.msg_until && now >= ui.msg_until) {
        ui.msg_until = 0;
        ui.redraw = 1;
    }
    if (ui.redraw || fl_view.serial != ui.serial || (ui.msg_until != last_msg)) {
        ui.redraw = 0;
        ui.serial = fl_view.serial;
        last_msg = ui.msg_until;
        draw_header();
        draw_chord();
        draw_keyboard();
        draw_status();
        draw_knobs();
        ui.loop_drawn = now;
    } else if (fl_view.loop_state && now - ui.loop_drawn >= 66u) {   /* the loop's bar, 15 times a second */
        ui.loop_drawn = now;
        draw_status();
    }
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "preset"))
        *got = set.p.preset;
    else if (!strcmp(what, "perf"))
        *got = set.p.perf;
    else if (!strcmp(what, "hold"))
        *got = set.p.hold;
    else if (!strcmp(what, "octave"))
        *got = set.p.octave;
    else if (!strcmp(what, "key"))
        *got = set.p.key;
    else if (!strcmp(what, "bpm"))
        *got = set.p.bpm;
    else if (!strcmp(what, "dirty"))
        *got = set_dirty;
    else if (!strcmp(what, "notes"))     /* how many notes the chord sounding has */
        *got = fl_view.nnotes;
    else if (!strcmp(what, "lowest"))    /* its lowest note */
        *got = fl_view.nnotes ? fl_view.notes[0] : -1;
    else if (!strcmp(what, "loop"))
        *got = fl_view.loop_state;
    else if (!strcmp(what, "voices"))
        *got = fl_view.active_voices;
    else
        return 0;
    return 1;
}
#endif
