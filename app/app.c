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
#include "fastmath.h"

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
    uint8_t page;                        /* the page on screen (PG_*): a page button enters it, again or HOME leaves */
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

static int page_now(void) { return ui.page; }

static const uint8_t PAGE_BTN[NPG] = {B_HOME, B_FX, B_ENV, B_LFO, B_EDIT};   /* each page's button */

static void page_enter(int pg)           /* a page button: its page, or back to PLAY when it is already up */
{
    ui.page = (uint8_t)(ui.page == pg ? PG_MAIN : pg);
    ui.redraw = 1;
    app_say(PAGE_NAME[ui.page], "");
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
    case B_HOME:                         /* back to PLAY; on PLAY, all notes off */
        if (ui.page != PG_MAIN) {
            ui.page = PG_MAIN;
            ui.redraw = 1;
            app_say(PAGE_NAME[PG_MAIN], "");
        } else {
            fl_post(FL_EV_PANIC, 0, 0);
            app_say("ALL", "NOTES OFF");
        }
        break;
    case B_FX:
        page_enter(PG_FX);
        break;
    case B_ENV:
        page_enter(PG_ENV);
        break;
    case B_LFO:
        page_enter(PG_LFO);
        break;
    case B_EDIT:
        page_enter(PG_EDIT);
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
    default:
        break;
    }
}

static void button_release(uint32_t k)
{
    if (k == B_REC && ui.rec_down) {
        ui.rec_down = 0;
        fl_post(FL_EV_LOOP_REC, 0, 0);
        app_say("LOOP", fl_view.loop_state == 1 ? "PLAY" : "REC");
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
                       (fl_view.loop_state == 2 ? LED_PLAY_GREEN : 0u) | (btn & ~(1u << B_PLAY)) |
                       (ui.page != PG_MAIN ? 1u << PAGE_BTN[ui.page] : 0u);   /* the page's button stays lit */
        plat_lights(lit, keys, 0, MOD_MASK, 1);   /* the chord buttons glow: where they are, in the dark */
    }
}

void app_input_only(void) { input(); }

/* ----------------------------------------------------------------- screen --- */
/* Black, vector graphics, a colour per knob: K1 blue, K2 green, K3 white, K4 orange. Each page draws what its four
 * knobs shape in their colours (the envelope, the LFO, the filter, the effects), and four dials at the foot.
 *   y   0 ..  23  the bar: the page, the tempo, hold and the loop, the sound (or a message)
 *   y  24 .. 167  the page's picture
 *   y 168 .. 239  the four dials */
#define K_BLUE RGB(70, 140, 255)
#define K_GREEN RGB(64, 214, 112)
#define K_WHITE RGB(236, 236, 240)
#define K_ORANGE RGB(255, 118, 40)
#define G_LINE RGB(58, 58, 66)
#define G_DIM RGB(30, 30, 36)
#define G_TEXT RGB(140, 140, 152)
#define G_RED RGB(240, 60, 60)
static const uint16_t KCOL[4] = {K_BLUE, K_GREEN, K_WHITE, K_ORANGE};
static const uint16_t PAGE_COL[NPG] = {K_WHITE, K_BLUE, K_GREEN, K_ORANGE, RGB(190, 120, 255)};
#define PI_F 3.14159265f

static void note_text(int note, char *b)
{
    char o[6];
    b[0] = 0;
    text_cat(b, KEY_NAME[note % 12]);
    int_text(note / 12 - 1, o);
    text_cat(b, o);
}

static void disc(int32_t cx, int32_t cy, int32_t r, uint16_t c)   /* a filled circle */
{
    int32_t dy;
    for (dy = -r; dy <= r; dy++) {
        int32_t w = (int32_t)fm_sqrtf((float)(r * r - dy * dy) + 0.5f);
        cv_rect(cx - w, cy + dy, 2 * w + 1, 1, c);
    }
}

static void ring(int32_t cx, int32_t cy, int32_t r, uint16_t c)   /* a circle's outline (midpoint) */
{
    int32_t x = r, y = 0, err = 1 - r;
    while (x >= y) {
        cv_pset(cx + x, cy + y, c);
        cv_pset(cx + y, cy + x, c);
        cv_pset(cx - y, cy + x, c);
        cv_pset(cx - x, cy + y, c);
        cv_pset(cx - x, cy - y, c);
        cv_pset(cx - y, cy - x, c);
        cv_pset(cx + y, cy - x, c);
        cv_pset(cx + x, cy - y, c);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

static void line2(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c)   /* 2 px thick */
{
    cv_line(x0, y0, x1, y1, c);
    cv_line(x0, y0 + 1, x1, y1 + 1, c);
    cv_line(x0 + 1, y0, x1 + 1, y1, c);
}

static void text_mid(int32_t cx, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    cv_text(cx - text_w(f, s) / 2, y, f, s, c);
}

static float knob_norm(int pg, int k)    /* a knob's value, 0..1, for its dial */
{
    if (pg == PG_MAIN)
        return k == 0 ? (float)(set.p.bpm - 40) / 200.0f : k == 1 ? (float)set.p.rate / 127.0f
               : k == 2 ? (float)(set.p.tone + 64) / 127.0f : (float)set.p.space / 127.0f;
    return (float)knob_value(pg, k) / 127.0f;
}

static void knob_text(int pg, int k, char *t)
{
    if (pg == PG_MAIN && k == 1)
        rate_text(t);
    else
        int_text(knob_value(pg, k), t);
}

/* ---- the bar ---- */
static void draw_bar(void)
{
    uint32_t now = plat_ms();
    int32_t x, w = text_w(&FONT_XS, PAGE_NAME[ui.page]);
    char t[16];
    cv_begin(240, 24, C_BLACK);
    cv_rect(4, 4, w + 12, 16, PAGE_COL[ui.page]);
    cv_text(10, 4, &FONT_XS, PAGE_NAME[ui.page], C_BLACK);
    x = w + 24;
    if (now < ui.msg_until) {           /* a message, for a moment */
        x = cv_text(x, 4, &FONT_XS, ui.msg[0], K_WHITE);
        cv_text(x + 6, 4, &FONT_XS, ui.msg[1], K_ORANGE);
    } else {
        const char *p = FL_PRESET_NAME[set.p.preset];
        int_text(set.p.bpm, t);
        x = cv_text(x, 4, &FONT_XS, t, K_BLUE);
        x = cv_text(x + 3, 4, &FONT_XS, "BPM", G_TEXT);
        if (set.p.hold)
            x = cv_text(x + 8, 4, &FONT_XS, "HOLD", K_WHITE);
        if (fl_view.loop_state)          /* the loop: red while it records, green while it plays */
            disc(x + 12, 12, 4, fl_view.loop_state == 1 ? G_RED : fl_view.loop_state == 2 ? K_GREEN : G_LINE);
        cv_text(236 - text_w(&FONT_XS, p), 4, &FONT_XS, p, G_TEXT);
    }
    cv_blit(0, 0);
}

/* ---- PLAY: the chord ---- */
static void draw_play(void)
{
    static const uint8_t WHITE_PC[7] = {0, 2, 4, 5, 7, 9, 11};
    static const int8_t BLACK_AFTER[7] = {1, 1, 0, 1, 1, 1, 0};
    const char *name = (const char *)fl_view.name;
    char t[64], n[8];
    int i, o, w;
    cv_begin(240, 144, C_BLACK);
    if (name[0]) {
        if (text_w(&FONT_L, name) <= 232)
            text_mid(120, 0, &FONT_L, name, K_WHITE);
        else
            text_mid(120, 8, &FONT_B, name, K_WHITE);
        t[0] = 0;
        for (i = 0; i < fl_view.nnotes; i++) {
            note_text(fl_view.notes[i], n);
            text_cat(t, n);
            text_cat(t, "  ");
        }
        if (fl_view.bass_note) {
            text_cat(t, "/ ");
            note_text(fl_view.bass_note, n);
            text_cat(t, n);
        }
        text_mid(120, 36, &FONT_XS, t, G_TEXT);
    } else {
        uint32_t m = ui.mods | ui.midi_mods;
        t[0] = 0;
        for (i = 0; i < 8; i++)
            if (m >> i & 1u) {
                text_cat(t, MOD_NAME[i]);
                text_cat(t, " ");
            }
        if (t[0])
            text_mid(120, 8, &FONT_B, t, K_ORANGE);
        else
            text_mid(120, 14, &FONT_XS, "CHORD KEYS F3-C4  +  A ROOT", G_LINE);
    }
    /* three octaves, C3 .. B5: the chord's notes lit, the bass a mark under its key */
    for (o = 0; o < 3; o++)
        for (w = 0; w < 7; w++) {
            int note = 48 + 12 * o + WHITE_PC[w], x = 4 + (o * 7 + w) * 11, lit = 0;
            for (i = 0; i < fl_view.nnotes; i++)
                lit |= fl_view.notes[i] == note;
            cv_rect(x, 56, 10, 38, lit ? K_WHITE : G_DIM);
        }
    for (o = 0; o < 3; o++)
        for (w = 0; w < 7; w++) {
            int note = 48 + 12 * o + WHITE_PC[w] + 1, x = 4 + (o * 7 + w) * 11 + 7, lit = 0;
            if (!BLACK_AFTER[w])
                continue;
            for (i = 0; i < fl_view.nnotes; i++)
                lit |= fl_view.notes[i] == note;
            cv_rect(x - 1, 56, 9, 24, C_BLACK);
            cv_rect(x, 56, 7, 23, lit ? K_WHITE : G_LINE);
        }
    if (fl_view.bass_note) {
        int pc = fl_view.bass_note % 12, x = 4;
        for (w = 0; w < 7; w++)
            if (WHITE_PC[w] == pc)
                x = 4 + w * 11 + 2;
            else if (WHITE_PC[w] + 1 == pc)
                x = 4 + w * 11 + 8;
        cv_rect(x, 97, 6, 3, K_ORANGE);
    }
    /* how it plays: the mode and its rate (K2, green), the key, the voicing, the octave */
    {
        int32_t x = cv_text(6, 106, &FONT_XS, FL_PERF_NAME[set.p.perf], K_GREEN);
        rate_text(t);
        if (set.p.perf != FL_PERF_CHORD)
            x = cv_text(x + 6, 106, &FONT_XS, t, K_GREEN);
        x = cv_text(x + 12, 106, &FONT_XS, "KEY", G_TEXT);
        key_text(t);
        x = cv_text(x + 4, 106, &FONT_XS, t, K_WHITE);
        x = cv_text(x + 12, 106, &FONT_XS, FL_VOICING_NAME[set.p.voicing], K_WHITE);
        octave_text(t);
        x = cv_text(x + 12, 106, &FONT_XS, "OCT", G_TEXT);
        cv_text(x + 4, 106, &FONT_XS, t, K_WHITE);
    }
    /* the steps of an arp or a pattern, and the loop */
    if (set.p.perf >= FL_PERF_UP) {
        uint32_t s = (fl_view.step + 15u) & 15u;   /* (the step just played) */
        for (i = 0; i < 16; i++)
            cv_rect(6 + i * 14, 126, 10, 4, fl_view.nnotes && (uint32_t)i == s ? K_GREEN : G_DIM);
    }
    if (fl_view.loop_state) {
        uint32_t st = fl_view.loop_state;
        cv_rect(6, 138, 228, 2, G_DIM);
        cv_rect(6, 138, st == 2 ? (int32_t)(fl_view.loop_pos * 228u / 1024u) : 228, 2,
                st == 1 ? G_RED : st == 2 ? K_WHITE : G_LINE);
    }
    cv_blit(0, 24);
}

/* ---- ENV: the envelope's shape, each stage in its knob's colour ---- */
static void draw_env(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    int32_t base = 126, top = 22, x0 = 12;
    int32_t xa = x0 + 6 + s->attack * 50 / 127, xd = xa + 6 + s->decay * 50 / 127, xs = xd + 40;
    int32_t xr = xs + 6 + s->release * 50 / 127;
    int32_t ys = base - s->sustain * (base - top) / 127, x;
    cv_begin(240, 144, C_BLACK);
    cv_text(6, 0, &FONT_XS, "ENVELOPE", G_TEXT);
    cv_rect(x0, base + 1, 216, 1, G_LINE);
    for (x = x0; x <= xr; x += 4) {      /* the area under the curve, hatched */
        int32_t y = x < xa ? base - (base - top) * (x - x0) / (xa - x0)
                    : x < xd ? top + (ys - top) * (x - xa) / (xd - xa)
                    : x < xs ? ys : ys + (base - ys) * (x - xs) / (xr - xs);
        cv_rect(x, y, 1, base - y, G_DIM);
    }
    line2(x0, base, xa, top, K_BLUE);
    line2(xa, top, xd, ys, K_GREEN);
    line2(xd, ys, xs, ys, K_WHITE);
    line2(xs, ys, xr, base, K_ORANGE);
    disc(xa, top, 3, K_BLUE);
    disc(xd, ys, 3, K_GREEN);
    disc(xs, ys, 3, K_WHITE);
    disc(xr, base, 3, K_ORANGE);
    cv_blit(0, 24);
}

/* ---- LFO: the waves it makes, moving at its rate ---- */
static void draw_lfo(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    float rate = 0.1f + (float)s->lfo_rate * (8.0f / 127.0f);   /* Hz, as the engine */
    float cycles = 1.0f + (float)s->lfo_rate * (4.0f / 127.0f);
    float ph = (float)(plat_ms() % 100000u) * 0.001f * (rate < 2.0f ? rate : 2.0f);   /* (shown no faster than 2 Hz) */
    float av = 3.0f + (float)s->vib * (44.0f / 127.0f), aw = 3.0f + (float)s->lfo_filter * (44.0f / 127.0f);
    int32_t x, py = 0, cy = 72, lv = s->level * 110 / 127;
    cv_begin(240, 144, C_BLACK);
    cv_text(6, 0, &FONT_XS, "LFO", G_TEXT);
    cv_rect(10, cy, 206, 1, G_LINE);
    for (x = 10; x <= 214; x++) {        /* VIBRATO (blue): a line; WOBBLE (green): dots */
        float t = (float)(x - 10) / 204.0f * cycles - ph;
        int32_t yv = cy - (int32_t)(av * fm_sin_turns(t)), yw = cy - (int32_t)(aw * fm_sin_turns(t + 0.25f));
        if (x > 10)
            line2(x - 1, py, x, yv, K_BLUE);
        py = yv;
        if ((x & 3) == 0)
            cv_rect(x, yw, 2, 2, K_GREEN);
    }
    disc(10 + (int32_t)(204.0f * (1.0f - (ph - fm_floorf(ph)) / cycles)), 128, 3, K_WHITE);   /* RATE: a dot that runs */
    cv_rect(226, 128 - lv, 6, lv, K_ORANGE);   /* LEVEL */
    cv_blit(0, 24);
}

/* ---- EDIT: the filter's response and the oscillator's shape ---- */
static void draw_edit(void)
{
    static const char *const ENG[4] = {"VA", "FM", "REED", "ORGAN"};
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    float c_oct = (float)s->cutoff * (10.0f / 127.0f) + (float)set.p.tone * (2.5f / 64.0f);
    float k = 2.0f - 1.85f * (float)s->reso / 127.0f, q = 1.0f / k;
    int32_t gx0 = 8, gw = 160, top = 22, base = 128, x, py = 0, fx, peak_y = base;
    cv_begin(240, 144, C_BLACK);
    cv_text(6, 0, &FONT_XS, "FILTER", G_TEXT);
    cv_text(60, 0, &FONT_XS, ENG[s->engine & 3u], PAGE_COL[PG_EDIT]);
    cv_rect(gx0, base, gw, 1, G_LINE);
    fx = gx0 + (int32_t)(c_oct / 10.0f * (float)gw);
    for (x = 0; x <= gw; x++) {          /* |H| of a 12 dB low pass, +24 .. -36 dB over the height */
        float r = fm_exp2f(((float)x / (float)gw) * 10.0f - c_oct), r2 = r * r;
        float m2 = 1.0f / ((1.0f - r2) * (1.0f - r2) + r2 / (q * q) + 1e-9f);
        float db = 3.0103f * fm_log2f(m2);
        int32_t y = top + (int32_t)((24.0f - fm_clampf(db, -36.0f, 24.0f)) * (float)(base - top) / 60.0f);
        cv_rect(gx0 + x, y, 1, base - y, G_DIM);
        if (x)
            line2(gx0 + x - 1, py, gx0 + x, y, K_BLUE);
        py = y;
        if (gx0 + x == fx)
            peak_y = y;
    }
    for (x = top; x < base; x += 4)      /* CUTOFF: where it is */
        cv_rect(fx, x, 1, 2, K_BLUE);
    disc(fx, peak_y, 3 + s->reso * 4 / 127, K_GREEN);   /* RESO: the peak */
    {                                    /* ENV AMT: how far the envelope opens it */
        int32_t ex = fx + s->env_amt * 70 / 127;
        line2(fx, top - 4, ex, top - 4, K_WHITE);
        cv_line(ex, top - 4, ex - 4, top - 8, K_WHITE);
        cv_line(ex, top - 4, ex - 4, top, K_WHITE);
    }
    {                                    /* COLOUR: the oscillator, two periods */
        int32_t bx = 178, by = 60, bw = 56, i;
        float det = (float)s->detune / 127.0f;
        cv_rect(bx - 2, 22, bw + 4, 1, G_LINE);
        cv_rect(bx - 2, 98, bw + 4, 1, G_LINE);
        for (i = 0; i < bw; i++) {
            float t = (float)i / (float)bw * 2.0f, y, y2;
            float f = t - fm_floorf(t), f2 = t * (1.0f + 0.15f * det) - fm_floorf(t * (1.0f + 0.15f * det));
            switch (s->engine) {
            case FL_ENG_VA:
                y = s->wave == 1 ? (f < 0.5f ? 1.0f : -1.0f) : 2.0f * f - 1.0f;
                y2 = s->wave == 0 ? 2.0f * f2 - 1.0f : (f2 < 0.5f ? 1.0f : -1.0f);
                break;
            case FL_ENG_FM:
                y = fm_sin_turns(t + det * 0.5f * fm_sin_turns(t * 2.0f));
                y2 = y;
                break;
            case FL_ENG_REED:
                y = fm_tanhf(fm_sin_turns(t) * (1.0f + 4.0f * det));
                y2 = y;
                break;
            default:
                y = 0.5f * fm_sin_turns(t) + 0.3f * fm_sin_turns(2.0f * t) + 0.2f * fm_sin_turns(3.0f * t);
                y2 = y;
                break;
            }
            cv_rect(bx + i, by - (int32_t)(y * 30.0f), 2, 2, K_ORANGE);
            if (y2 != y)
                cv_rect(bx + i, by - (int32_t)(y2 * 30.0f), 1, 1, RGB(150, 70, 24));
        }
    }
    cv_blit(0, 24);
}

/* ---- FX: chorus, delay, reverb, and the bass under them ---- */
static void draw_fx(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    float t = (float)(plat_ms() % 100000u) * 0.001f;
    int32_t i, x;
    cv_begin(240, 144, C_BLACK);
    text_mid(42, 0, &FONT_XS, "CHORUS", K_BLUE);
    text_mid(120, 0, &FONT_XS, "DELAY", K_GREEN);
    text_mid(198, 0, &FONT_XS, "REVERB", K_WHITE);
    {                                    /* chorus: two voices swaying against each other */
        float a = 2.0f + (float)s->chorus * (22.0f / 127.0f);
        int32_t p1 = 0, p2 = 0;
        for (x = 6; x <= 78; x++) {
            float u = (float)(x - 6) / 72.0f;
            int32_t y1 = 62 - (int32_t)(a * fm_sin_turns(u * 1.5f + t * 0.4f));
            int32_t y2 = 62 - (int32_t)(a * fm_sin_turns(u * 1.5f - t * 0.4f + 0.5f));
            if (x > 6)
                line2(x - 1, p1, x, y1, K_BLUE);
            if ((x & 1) == 0)
                cv_rect(x, y2, 2, 2, RGB(40, 80, 150));
            p1 = y1;
            p2 = y2;
        }
        (void)p2;
    }
    {                                    /* delay: the echoes, fading */
        int32_t h = 6 + s->delay * 84 / 127, lit = (int32_t)(plat_ms() / 160u % 7u);
        float g = 1.0f;
        for (i = 0; i < 7; i++) {
            int32_t hh = (int32_t)((float)h * g);
            cv_rect(88 + i * 9, 110 - hh, 6, hh, i == lit ? K_GREEN : RGB(30, 110, 60));
            g *= 0.72f;
        }
    }
    {                                    /* reverb: rings spreading out */
        int32_t n = 1 + s->reverb * 6 / 127, step = 6;
        float grow = t * 6.0f - fm_floorf(t * 6.0f / (float)step) * (float)step;
        for (i = 0; i < n; i++) {
            int32_t r = 4 + i * step + (int32_t)grow;
            ring(198, 64, r, i == n - 1 ? G_LINE : K_WHITE);
        }
    }
    {                                    /* the bass (K4, orange) */
        int32_t w = set.p.bass_level * 140 / 127;
        cv_text(6, 120, &FONT_XS, "BASS", G_TEXT);
        cv_rect(48, 126, 140, 4, G_DIM);
        cv_rect(48, 126, set.p.bass ? w : 0, 4, K_ORANGE);
        cv_text(198, 120, &FONT_XS, set.p.bass == 0 ? "OFF" : set.p.bass == 1 ? "ROOT" : "PLS", G_TEXT);
    }
    cv_blit(0, 24);
}

/* ---- the dials: K1..K4, each in its colour, the value inside ---- */
static void dial(int32_t cx, int32_t cy, float v, uint16_t c, const char *label, const char *val)
{
    const int32_t R = 19;
    const float a0 = 0.75f * PI_F, sweep = 1.5f * PI_F;   /* from bottom left, clockwise, to bottom right */
    int32_t i, n = (int32_t)(fm_clampf(v, 0.0f, 1.0f) * 30.0f + 0.5f);
    for (i = 0; i <= 30; i++) {
        float a = a0 + sweep * (float)i / 30.0f;
        int32_t x = cx + (int32_t)((float)R * fm_cosf(a)), y = cy + (int32_t)((float)R * fm_sinf(a));
        if (i <= n)
            cv_rect(x - 1, y - 1, 3, 3, c);
        else
            cv_rect(x, y, 1, 1, G_LINE);
    }
    {                                    /* the pointer: a tick inside the ring */
        float a = a0 + sweep * fm_clampf(v, 0.0f, 1.0f);
        line2(cx + (int32_t)(12.0f * fm_cosf(a)), cy + (int32_t)(12.0f * fm_sinf(a)),
              cx + (int32_t)(16.0f * fm_cosf(a)), cy + (int32_t)(16.0f * fm_sinf(a)), c);
    }
    text_mid(cx, cy - 7, &FONT_XS, val, K_WHITE);
    text_mid(cx, cy + R + 4, &FONT_XS, label, G_TEXT);
}

static void draw_dials(void)
{
    int k;
    char t[12];
    cv_begin(240, 72, C_BLACK);
    cv_rect(0, 0, 240, 1, G_DIM);
    for (k = 0; k < 4; k++) {
        knob_text(ui.page, k, t);
        dial(30 + k * 60, 28, knob_norm(ui.page, k), KCOL[k], KNOB_NAME[ui.page][k], t);
    }
    cv_blit(0, 168);
}

static void draw_page(void)
{
    switch (ui.page) {
    case PG_FX: draw_fx(); break;
    case PG_ENV: draw_env(); break;
    case PG_LFO: draw_lfo(); break;
    case PG_EDIT: draw_edit(); break;
    default: draw_play(); break;
    }
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw = 1;
}

void app_frame(void)
{
    static uint32_t last_set, last_msg, last_step;
    uint32_t now = plat_ms(), sig;
    input();
    speak();
    {                                    /* what changed: the settings (a cheap sum) */
        const uint8_t *b = (const uint8_t *)&set.p;
        uint32_t i;
        sig = 0;
        for (i = 0; i < sizeof set.p; i++)
            sig = sig * 31u + b[i];
    }
    if (sig != last_set) {
        last_set = sig;
        ui.redraw = 1;
    }
    if (ui.msg_until && now >= ui.msg_until) {
        ui.msg_until = 0;
        ui.redraw = 1;
    }
    if (ui.redraw || ui.msg_until != last_msg) {   /* everything */
        ui.redraw = 0;
        last_msg = ui.msg_until;
        ui.serial = fl_view.serial;
        ui.loop_drawn = now;
        draw_bar();
        draw_page();
        draw_dials();
    } else if (ui.page == PG_MAIN && (fl_view.serial != ui.serial || fl_view.step != last_step)) {
        ui.serial = fl_view.serial;      /* a new chord, an arp's step */
        last_step = fl_view.step;
        ui.loop_drawn = now;
        draw_page();
    } else if (now - ui.loop_drawn >= 50u && (ui.page == PG_FX || ui.page == PG_LFO ||
                                              (ui.page == PG_MAIN && fl_view.loop_state == 2))) {
        ui.loop_drawn = now;             /* the moving pictures, 20 times a second */
        draw_page();
        if (fl_view.loop_state)
            draw_bar();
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
    else if (!strcmp(what, "page"))      /* the page on screen: 0 PLAY, 1 FX, 2 ENV, 3 LFO, 4 EDIT */
        *got = ui.page;
    else if (!strcmp(what, "voices"))
        *got = fl_view.active_voices;
    else
        return 0;
    return 1;
}
#endif
