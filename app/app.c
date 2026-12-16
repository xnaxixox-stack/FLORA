/* SPDX-License-Identifier: MPL-2.0 */
/* FLORA on the FM-1: the panel, the screen, MIDI and the settings around the engine (flora_engine.c).
 *
 *   The keys:     F3 .. C4 (the eight lowest) are the chord buttons: DIM, MIN, MAJ, SUS, 6, m7, M7, 9.
 *                 C#4 .. G5 pick the root. Hold chord buttons, then play roots (or the other way round).
 *   The buttons:  FX, ENV, LFO, EDIT, ARP, SEQ, SEL, GLO, SAVE: one tap enters that page (K1..K4 edit it), another
 *                 tap or HOME goes back to PLAY. SAVE on its page stores. PLAY / REC the chord looper (REC held:
 *                 clear), HOME on PLAY all notes off, OCT- / OCT+.
 *   The encoders: SELECT key (off, C .. B), ALGO voicing, PRESET sound; K1 tempo, K2 rate, K3 tone, K4 space.
 *
 * Part of the unity build (device/unity.c, host/plat_host.c), after the platform: gfx.c and announce.c are in
 * scope. The engine is its own unit (fm1.toml o2). */
#include "flora_engine.h"
#include "fastmath.h"

#define SET_MAGIC 0x464C5232u            /* "FLR2": 0.4, 24 sounds with their effects */
#define SET_MAGIC_1 0x464C5231u          /* "FLR1": 0.1 .. 0.3, 8 sounds */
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
enum { PG_MAIN, PG_FX, PG_ENV, PG_LFO, PG_EDIT, PG_ARP, PG_SEQ, PG_KEY, PG_GLO, PG_SAVE, PG_CHO, PG_DLY, PG_REV,
       PG_BASS, NPG };
static const char *const PAGE_NAME[NPG] = {"PLAY", "FX", "ENV", "LFO", "EDIT", "ARP", "SEQ", "KEY", "GLOBAL", "SAVE",
                                           "CHORUS", "DELAY", "REVERB", "BASS"};
static const char *const KNOB_NAME[NPG][4] = {
    {"TEMPO", "RATE", "TONE", "SPACE"},
    {"CHORUS", "DELAY", "REVERB", "BASS"},
    {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"},
    {"VIBRATO", "WOBBLE", "LFO RATE", "LEVEL"},
    {"CUTOFF", "RESO", "ENV AMT", "COLOUR"},
    {"MODE", "RATE", "GATE", "HOLD"},
    {"TEMPO", "SWING", "LENGTH", "CLICK"},
    {"KEY", "VOICING", "BASS", "BASS LVL"},
    {"MIDI OUT", "MIDI CH", "TONE", "SPACE"},
    {"SOUND", "", "", "RESET"},
    {"TYPE", "MIX", "RATE", "DEPTH"},
    {"TYPE", "MIX", "TIME", "FEEDBACK"},
    {"TYPE", "MIX", "DECAY", "TONE"},
    {"TYPE", "LEVEL", "PLAY", "TONE"},
};
/* the effects' types, short, for a dial */
static const char *const CHO_AB[FL_NCHO] = {"CLAS", "ENS", "FLNG", "ROT"};
static const char *const DLY_AB[FL_NDLY] = {"PING", "TAPE", "LOFI", "HIFI", "REV"};
static const char *const REV_AB[FL_NREV] = {"HALL", "ROOM", "PLAT", "CLD", "SHIM"};
static const char *const BASS_AB[FL_NBASS] = {"RND", "SUB", "SAW", "SQR", "FM", "PLK"};

/* ------------------------------------------------------------------ audio --- */
static void midi_hook(uint8_t st, uint8_t d1, uint8_t d2)   /* the engine's notes, out to USB (the render) */
{
    if (st < 0xF0u)                      /* from GLOBAL's channel: the chords on it, the bass on the next */
        st = (uint8_t)((st & 0xF0u) | (((st & 15u) + fl_params.midi_ch) & 15u));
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

/* the saves of 0.1 .. 0.3: the same first 16 settings, 8 sounds of 20 bytes (17 used), then (0.3) click, channel */
typedef struct {
    uint32_t magic;
    uint8_t head[16];
    uint8_t sound[8][20];
    uint8_t click, midi_ch, rsv[6];
} settings_1_t;
_Static_assert(__builtin_offsetof(fl_params_t, click) == 16, "the first 16 settings as 0.1 .. 0.3 kept them");
#define SET1_SIZE_02 ((int)__builtin_offsetof(settings_1_t, click))   /* 0.1 / 0.2 end there */

static void settings_load(void)
{
    static union {
        settings_t s;
        settings_1_t o;
    } ld;
    int n = plat_store_load(OBJ_SETTINGS, &ld, sizeof ld), i;
    if (n == (int)sizeof(settings_t) && ld.s.magic == SET_MAGIC) {
        set = ld.s;
    } else if ((n == (int)sizeof(settings_1_t) || n == SET1_SIZE_02) && ld.o.magic == SET_MAGIC_1) {
        settings_defaults();             /* an older save: its settings and its 8 sounds; the rest as new */
        memcpy(&set.p, ld.o.head, 16);
        for (i = 0; i < 8; i++)
            memcpy(&set.p.sound[i], ld.o.sound[i], 17);
        if (n == (int)sizeof(settings_1_t)) {
            set.p.click = ld.o.click;
            set.p.midi_ch = ld.o.midi_ch;
        }
    } else {
        n = -1;
    }
    if (n < 0 || !fl_params_valid(&set.p))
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
    int32_t reset;                       /* SAVE's K4: 0..100, a sound back to the factory at 100 */
    uint8_t splash;                      /* the flower on screen, since splash_t0 */
    uint32_t splash_t0;
    uint32_t midi_drawn;                 /* the MIDI chord buttons, as last drawn */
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

static const uint8_t PAGE_BTN[NPG] = {B_HOME, B_FX, B_ENV, B_LFO, B_EDIT, B_ARP, B_SEQ, B_SEL, B_GLO, B_SAVE,
                                      B_FX, B_FX, B_FX, B_FX};

/* FX, again and again: the mix, then each effect, then back to PLAY */
static void fx_button(void)
{
    static const uint8_t NEXT[5] = {PG_CHO, PG_DLY, PG_REV, PG_BASS, PG_MAIN};
    int at = ui.page == PG_FX ? 0 : ui.page >= PG_CHO && ui.page <= PG_BASS ? 1 + ui.page - PG_CHO : -1;
    ui.page = (uint8_t)(at < 0 ? PG_FX : NEXT[at]);
    ui.reset = 0;
    ui.redraw = 1;
    app_say(PAGE_NAME[ui.page], "");
}

static void page_enter(int pg)           /* a page button: its page, or back to PLAY when it is already up */
{
    ui.page = (uint8_t)(ui.page == pg ? PG_MAIN : pg);
    ui.reset = 0;
    ui.redraw = 1;
    app_say(PAGE_NAME[ui.page], "");
}

static void save_all(void)
{
    set.magic = SET_MAGIC;
    if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
        set_dirty = 0;
        app_say("SAVED", "");
    } else {
        app_say("SAVE", "FAILED");
    }
}

static int sound_changed(int i)          /* a sound edited away from the factory's */
{
    const uint8_t *a = (const uint8_t *)&set.p.sound[i], *b = (const uint8_t *)&FL_FACTORY[i];
    uint32_t j;
    for (j = 0; j < sizeof(fl_sound_t); j++)
        if (a[j] != b[j])
            return 1;
    return 0;
}

static uint8_t *knob_ref(int page, int k)   /* the 0..127 byte a knob edits, on the sound's pages */
{
    fl_sound_t *s = &set.p.sound[set.p.preset];
    switch (page) {
    case PG_FX: return k == 0 ? &s->chorus : k == 1 ? &s->delay : k == 2 ? &s->reverb : &set.p.bass_level;
    case PG_ENV: return k == 0 ? &s->attack : k == 1 ? &s->decay : k == 2 ? &s->sustain : &s->release;
    case PG_LFO: return k == 0 ? &s->vib : k == 1 ? &s->lfo_filter : k == 2 ? &s->lfo_rate : &s->level;
    case PG_EDIT: return k == 0 ? &s->cutoff : k == 1 ? &s->reso : k == 2 ? &s->env_amt : &s->detune;
    case PG_ARP: return k == 2 ? &set.p.gate : 0;
    case PG_SEQ: return k == 1 ? &set.p.swing : k == 3 ? &set.p.click : 0;
    case PG_KEY: return k == 3 ? &set.p.bass_level : 0;
    case PG_GLO: return k == 3 ? &set.p.space : 0;
    case PG_CHO: return k == 1 ? &s->chorus : k == 2 ? &s->cho_rate : k == 3 ? &s->cho_depth : 0;
    case PG_DLY: return k == 1 ? &s->delay : k == 3 ? &s->dly_fb : 0;
    case PG_REV: return k == 1 ? &s->reverb : k == 2 ? &s->rev_size : k == 3 ? &s->rev_tone : 0;
    case PG_BASS: return k == 1 ? &set.p.bass_level : k == 3 ? &set.p.bass_tone : 0;
    default: return 0;
    }
}

static const char *const BASS_NAME[3] = {"OFF", "ROOT", "PULSE"};

/* a knob's value as its dial shows it: 0..1 and a text */
static float knob_get(int pg, int k, char *t)
{
    uint8_t *v = knob_ref(pg, k);
    t[0] = 0;
    if (v && !(pg == PG_CHO && k == 2)) {   /* (the chorus's rate: in Hz, below) */
        if (pg == PG_ARP && !*v)
            text_cat(t, "AUTO");
        else if ((pg == PG_SEQ && k == 3) && !*v)
            text_cat(t, "OFF");
        else
            int_text(*v, t);
        return (float)*v / 127.0f;
    }
    switch (pg * 4 + k) {
    case PG_MAIN * 4 + 0:
    case PG_SEQ * 4 + 0:
        int_text(set.p.bpm, t);
        return (float)(set.p.bpm - 40) / 200.0f;
    case PG_MAIN * 4 + 1:
    case PG_ARP * 4 + 1:
        rate_text(t);
        return (float)set.p.rate / 127.0f;
    case PG_MAIN * 4 + 2:
    case PG_GLO * 4 + 2:
        int_text(set.p.tone, t);
        return (float)(set.p.tone + 64) / 127.0f;
    case PG_MAIN * 4 + 3:
        int_text(set.p.space, t);
        return (float)set.p.space / 127.0f;
    case PG_ARP * 4 + 0:
        int_text(set.p.perf + 1, t);
        return (float)set.p.perf / (float)(FL_NPERF - 1);
    case PG_ARP * 4 + 3:
        text_cat(t, set.p.hold ? "ON" : "OFF");
        return set.p.hold ? 1.0f : 0.0f;
    case PG_SEQ * 4 + 2:
        text_cat(t, set.p.loop_len ? FL_LOOP_LEN_NAME[set.p.loop_len] : "FREE");
        if (set.p.loop_len)
            t[1] = 0;                    /* the bars: "1", "2", "4", "8" */
        return (float)set.p.loop_len / 4.0f;
    case PG_KEY * 4 + 0:
        key_text(t);
        return (float)(set.p.key + 1) / 12.0f;
    case PG_KEY * 4 + 1:
        int_text(set.p.voicing + 1, t);
        return (float)set.p.voicing / (float)(FL_NVOICING - 1);
    case PG_KEY * 4 + 2:
        text_cat(t, BASS_NAME[set.p.bass]);
        return (float)set.p.bass / 2.0f;
    case PG_GLO * 4 + 0:
        text_cat(t, set.p.midi_out ? "ON" : "OFF");
        return set.p.midi_out ? 1.0f : 0.0f;
    case PG_GLO * 4 + 1:
        int_text(set.p.midi_ch + 1, t);
        return (float)set.p.midi_ch / 15.0f;
    case PG_SAVE * 4 + 0:
        int_text(set.p.preset + 1, t);
        return (float)set.p.preset / (float)(FL_NPRESETS - 1);
    case PG_SAVE * 4 + 3:
        int_text(ui.reset, t);
        text_cat(t, "%");
        return (float)ui.reset / 100.0f;
    case PG_CHO * 4 + 2: {               /* the rate in Hz */
        int32_t d = (int32_t)(0.5f * fm_exp2f((float)set.p.sound[set.p.preset].cho_rate * (7.0f / 127.0f)) + 0.5f);
        char f[4];
        int_text(d / 10, t);
        text_cat(t, ".");
        int_text(d % 10, f);
        text_cat(t, f);
        return (float)set.p.sound[set.p.preset].cho_rate / 127.0f;
    }
    case PG_CHO * 4 + 0:
        text_cat(t, CHO_AB[set.p.sound[set.p.preset].cho_type]);
        return (float)set.p.sound[set.p.preset].cho_type / (float)(FL_NCHO - 1);
    case PG_DLY * 4 + 0:
        text_cat(t, DLY_AB[set.p.sound[set.p.preset].dly_type]);
        return (float)set.p.sound[set.p.preset].dly_type / (float)(FL_NDLY - 1);
    case PG_DLY * 4 + 2:
        text_cat(t, FL_DLY_TIME_NAME[set.p.sound[set.p.preset].dly_time]);
        return (float)set.p.sound[set.p.preset].dly_time / (float)(FL_NDLY_TIME - 1);
    case PG_REV * 4 + 0:
        text_cat(t, REV_AB[set.p.sound[set.p.preset].rev_type]);
        return (float)set.p.sound[set.p.preset].rev_type / (float)(FL_NREV - 1);
    case PG_BASS * 4 + 0:
        text_cat(t, BASS_AB[set.p.bass_type]);
        return (float)set.p.bass_type / (float)(FL_NBASS - 1);
    case PG_BASS * 4 + 2:
        text_cat(t, set.p.bass == 2 ? "PULS" : BASS_NAME[set.p.bass]);
        return (float)set.p.bass / 2.0f;
    default:
        return -1.0f;                    /* no knob here */
    }
}

static void knob_turn(int page, int k, int32_t d)
{
    char t[16];
    int32_t one = d > 0 ? 1 : -1;        /* a choice moves one at a time, however fast */
    uint8_t *v = knob_ref(page, k);
    if (v) {
        *v = (uint8_t)clamp(*v + d, 0, 127);
        knob_get(page, k, t);
        app_say(KNOB_NAME[page][k], t);
        touch_setting();
        return;
    }
    switch (page * 4 + k) {
    case PG_MAIN * 4 + 0:
    case PG_SEQ * 4 + 0:
        set.p.bpm = (uint8_t)clamp(set.p.bpm + d, 40, 240);
        break;
    case PG_MAIN * 4 + 1:
    case PG_ARP * 4 + 1:
        set.p.rate = (uint8_t)clamp(set.p.rate + d, 0, 127);
        break;
    case PG_MAIN * 4 + 2:
    case PG_GLO * 4 + 2:
        set.p.tone = (int8_t)clamp(set.p.tone + d, -64, 63);
        break;
    case PG_MAIN * 4 + 3:
        set.p.space = (uint8_t)clamp(set.p.space + d, 0, 127);
        break;
    case PG_ARP * 4 + 0:
        set.p.perf = (uint8_t)clamp(set.p.perf + one, 0, FL_NPERF - 1);
        app_say("MODE", FL_PERF_NAME[set.p.perf]);
        touch_setting();
        return;
    case PG_ARP * 4 + 3:
        set.p.hold = d > 0;
        if (!set.p.hold)
            fl_post(FL_EV_HOLD_OFF, 0, 0);
        break;
    case PG_SEQ * 4 + 2:
        set.p.loop_len = (uint8_t)clamp(set.p.loop_len + one, 0, 4);
        app_say("LENGTH", FL_LOOP_LEN_NAME[set.p.loop_len]);
        touch_setting();
        return;
    case PG_KEY * 4 + 0:
        set.p.key = (int8_t)clamp(set.p.key + one, -1, 11);
        break;
    case PG_KEY * 4 + 1:
        set.p.voicing = (uint8_t)clamp(set.p.voicing + one, 0, FL_NVOICING - 1);
        app_say("VOICING", FL_VOICING_NAME[set.p.voicing]);
        touch_setting();
        return;
    case PG_KEY * 4 + 2:
        set.p.bass = (uint8_t)clamp(set.p.bass + one, 0, 2);
        break;
    case PG_GLO * 4 + 0:
        set.p.midi_out = d > 0;
        break;
    case PG_GLO * 4 + 1:
        set.p.midi_ch = (uint8_t)clamp(set.p.midi_ch + one, 0, 15);
        break;
    case PG_SAVE * 4 + 0:
        set.p.preset = (uint8_t)clamp(set.p.preset + one, 0, FL_NPRESETS - 1);
        ui.reset = 0;
        app_say("SOUND", FL_PRESET_NAME[set.p.preset]);
        touch_setting();
        return;
    case PG_CHO * 4 + 0: {
        fl_sound_t *sd = &set.p.sound[set.p.preset];
        sd->cho_type = (uint8_t)clamp(sd->cho_type + one, 0, FL_NCHO - 1);
        app_say("CHORUS", FL_CHO_NAME[sd->cho_type]);
        touch_setting();
        return;
    }
    case PG_DLY * 4 + 0: {
        fl_sound_t *sd = &set.p.sound[set.p.preset];
        sd->dly_type = (uint8_t)clamp(sd->dly_type + one, 0, FL_NDLY - 1);
        app_say("DELAY", FL_DLY_NAME[sd->dly_type]);
        touch_setting();
        return;
    }
    case PG_DLY * 4 + 2: {
        fl_sound_t *sd = &set.p.sound[set.p.preset];
        sd->dly_time = (uint8_t)clamp(sd->dly_time + one, 0, FL_NDLY_TIME - 1);
        break;
    }
    case PG_REV * 4 + 0: {
        fl_sound_t *sd = &set.p.sound[set.p.preset];
        sd->rev_type = (uint8_t)clamp(sd->rev_type + one, 0, FL_NREV - 1);
        app_say("REVERB", FL_REV_NAME[sd->rev_type]);
        touch_setting();
        return;
    }
    case PG_BASS * 4 + 0:
        set.p.bass_type = (uint8_t)clamp(set.p.bass_type + one, 0, FL_NBASS - 1);
        app_say("BASS", FL_BASS_NAME[set.p.bass_type]);
        touch_setting();
        return;
    case PG_BASS * 4 + 2:
        set.p.bass = (uint8_t)clamp(set.p.bass + one, 0, 2);
        break;
    case PG_SAVE * 4 + 3:                /* turned all the way: the sound as it came */
        ui.reset = clamp(ui.reset + d * 4, 0, 100);
        if (ui.reset >= 100) {
            set.p.sound[set.p.preset] = FL_FACTORY[set.p.preset];
            ui.reset = 0;
            touch_setting();
            app_say("RESET", FL_PRESET_NAME[set.p.preset]);
        } else {
            ui.redraw = 1;
        }
        return;
    default:
        return;                          /* no knob here */
    }
    knob_get(page, k, t);
    app_say(KNOB_NAME[page][k], t);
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
        page_enter(PG_ARP);
        break;
    case B_SEQ:
        page_enter(PG_SEQ);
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
        page_enter(PG_KEY);
        break;
    case B_GLO:
        page_enter(PG_GLO);
        break;
    case B_HOME:                         /* back to PLAY; on PLAY, all notes off */
        if (ui.page != PG_MAIN) {
            page_enter(PG_MAIN);
        } else {
            fl_post(FL_EV_PANIC, 0, 0);
            app_say("ALL", "NOTES OFF");
        }
        break;
    case B_FX:
        fx_button();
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
    case B_SAVE:                         /* its page; on it, SAVE again stores (and goes back to PLAY) */
        if (ui.page == PG_SAVE) {
            page_enter(PG_MAIN);
            save_all();
        } else {
            page_enter(PG_SAVE);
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
    if (keys != ui.keys || ui.midi_mods != ui.midi_drawn)
        ui.redraw = 1;
    ui.midi_drawn = ui.midi_mods;
    ui.keys = keys;
    {
        /* lit: the page's button, what is held, the looper; half lit: what is on (an arp, hold, the click, the
         * bass, MIDI out, changes to save) */
        uint32_t lit = (fl_view.loop_state == 1 ? 1u << B_REC : 0u) | (fl_view.loop_state == 2 ? LED_PLAY_GREEN : 0u) |
                       (btn & ~(1u << B_PLAY)) | (ui.page != PG_MAIN ? 1u << PAGE_BTN[ui.page] : 0u);
        uint32_t half = (set_dirty ? 1u << B_SAVE : 0u) | (set.p.click ? 1u << B_SEQ : 0u) |
                        (set.p.perf != FL_PERF_CHORD || set.p.hold ? 1u << B_ARP : 0u) |
                        (set.p.bass ? 1u << B_SEL : 0u) | (set.p.midi_out ? 1u << B_GLO : 0u);
        plat_lights(lit, keys, 0, MOD_MASK, 1);   /* the chord buttons glow: where they are, in the dark */
        plat_lights_mid(half, 0);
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
#define K_PURPLE RGB(190, 120, 255)
#define K_YELLOW RGB(250, 210, 60)
static const uint16_t PAGE_COL[NPG] = {K_WHITE, K_BLUE, K_GREEN, K_ORANGE, K_PURPLE,
                                       K_GREEN, K_BLUE, K_YELLOW, K_WHITE, K_ORANGE,
                                       K_BLUE, K_GREEN, K_WHITE, K_ORANGE};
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
    const char *name = (const char *)fl_view.name;
    char t[64], n[8];
    int i, w;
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
    /* the FM-1's own keys: the eight chord pads (lit while held), then the roots C#4 .. G5 (lit while held), the
     * chord's notes a dot on their keys */
    {
        static const uint16_t PAD_COL[8] = {K_PURPLE, K_BLUE, K_YELLOW, K_GREEN, K_WHITE, RGB(80, 200, 220), K_ORANGE,
                                            RGB(240, 110, 170)};
        static const uint8_t WHITE_ROOT[11] = {62, 64, 65, 67, 69, 71, 72, 74, 76, 77, 79};   /* D4 .. G5 */
        uint32_t held = ui.mods | ui.midi_mods;
        int32_t kx0 = 14, kw = 20, ky = 76, kh = 30;
        for (i = 0; i < 8; i++) {
            int32_t x = 4 + i * 29, on = held >> i & 1u;
            if (on) {
                cv_rect(x, 52, 27, 18, PAD_COL[i]);
            } else {
                cv_rect(x, 52, 27, 18, G_DIM);
                cv_rect(x, 52, 27, 2, PAD_COL[i]);   /* its colour, a strip */
            }
            text_mid(x + 14, 53, &FONT_XS, MOD_NAME[i], on ? C_BLACK : G_TEXT);
        }
        for (w = 0; w < 11; w++) {         /* the white keys */
            int note = WHITE_ROOT[w], x = kx0 + w * kw, on = ui.keys >> (note - KEY_NOTE0) & 1u;
            cv_rect(x, ky, kw - 2, kh, on ? K_WHITE : RGB(84, 84, 94));
            for (i = 0; i < fl_view.nnotes; i++)
                if (fl_view.notes[i] == note)
                    disc(x + kw / 2 - 1, ky + kh - 6, 3, on ? K_BLUE : K_ORANGE);
        }
        for (w = -1; w < 11; w++) {        /* the black keys: C#4 at the left edge, then after D, F, G, A, C */
            int note = w < 0 ? 61 : WHITE_ROOT[w] + 1, pc = note % 12, x, on;
            if (note > 79 || (pc != 1 && pc != 3 && pc != 6 && pc != 8 && pc != 10))
                continue;
            x = kx0 + (w + 1) * kw - 7;
            on = ui.keys >> (note - KEY_NOTE0) & 1u;
            cv_rect(x - 2, ky, 16, 20, C_BLACK);
            cv_rect(x, ky, 12, 18, on ? K_WHITE : RGB(30, 30, 36));
            for (i = 0; i < fl_view.nnotes; i++)
                if (fl_view.notes[i] == note)
                    disc(x + 6, ky + 12, 2, on ? K_BLUE : K_ORANGE);
        }
    }
    /* how it plays: the mode and its rate (K2, green), the key, the voicing, the octave */
    {
        int32_t x = cv_text(6, 110, &FONT_XS, FL_PERF_NAME[set.p.perf], K_GREEN);
        rate_text(t);
        if (set.p.perf != FL_PERF_CHORD)
            x = cv_text(x + 6, 110, &FONT_XS, t, K_GREEN);
        x = cv_text(x + 12, 110, &FONT_XS, "KEY", G_TEXT);
        key_text(t);
        x = cv_text(x + 4, 110, &FONT_XS, t, K_WHITE);
        x = cv_text(x + 12, 110, &FONT_XS, FL_VOICING_NAME[set.p.voicing], K_WHITE);
        octave_text(t);
        x = cv_text(x + 12, 110, &FONT_XS, "OCT", G_TEXT);
        cv_text(x + 4, 110, &FONT_XS, t, K_WHITE);
    }
    /* the steps of an arp or a pattern, and the loop */
    if (set.p.perf >= FL_PERF_UP) {
        uint32_t s = (fl_view.step + 15u) & 15u;   /* (the step just played) */
        for (i = 0; i < 16; i++)
            cv_rect(6 + i * 14, 130, 10, 3, fl_view.nnotes && (uint32_t)i == s ? K_GREEN : G_DIM);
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
static void fx_dots(int at, int32_t y)  /* FX's five pages: the mix, chorus, delay, reverb, bass */
{
    int i;
    for (i = 0; i < 5; i++)
        if (i == at)
            disc(196 + i * 9, y, 3, PAGE_COL[ui.page]);
        else
            disc(196 + i * 9, y, 2, G_LINE);
}

static void draw_fx(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    float t = (float)(plat_ms() % 100000u) * 0.001f;
    int32_t i, x;
    cv_begin(240, 144, C_BLACK);
    text_mid(42, 0, &FONT_XS, "CHORUS", K_BLUE);
    text_mid(120, 0, &FONT_XS, "DELAY", K_GREEN);
    text_mid(198, 0, &FONT_XS, "REVERB", K_WHITE);
    text_mid(42, 16, &FONT_XS, FL_CHO_NAME[s->cho_type], G_TEXT);
    text_mid(120, 16, &FONT_XS, FL_DLY_NAME[s->dly_type], G_TEXT);
    text_mid(198, 16, &FONT_XS, FL_REV_NAME[s->rev_type], G_TEXT);
    fx_dots(0, 137);
    {                                    /* chorus: two voices swaying against each other */
        float a = 2.0f + (float)s->chorus * (20.0f / 127.0f);
        int32_t p1 = 0, p2 = 0;
        for (x = 6; x <= 78; x++) {
            float u = (float)(x - 6) / 72.0f;
            int32_t y1 = 70 - (int32_t)(a * fm_sin_turns(u * 1.5f + t * 0.4f));
            int32_t y2 = 70 - (int32_t)(a * fm_sin_turns(u * 1.5f - t * 0.4f + 0.5f));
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
        int32_t h = 6 + s->delay * 64 / 127, lit = (int32_t)(plat_ms() / 160u % 7u);
        float g = 1.0f;
        for (i = 0; i < 7; i++) {
            int32_t hh = (int32_t)((float)h * g);
            cv_rect(88 + i * 9, 110 - hh, 6, hh, i == lit ? K_GREEN : RGB(30, 110, 60));
            g *= 0.35f + 0.6f * (float)s->dly_fb / 127.0f;
        }
    }
    {                                    /* reverb: rings spreading out */
        int32_t n = 1 + s->reverb * 6 / 127, step = 5;
        float grow = t * 5.0f - fm_floorf(t * 5.0f / (float)step) * (float)step;
        for (i = 0; i < n; i++) {
            int32_t r = 4 + i * step + (int32_t)grow;
            ring(198, 74, r, i == n - 1 ? G_LINE : K_WHITE);
        }
    }
    {                                    /* the bass (K4, orange) */
        int32_t w = set.p.bass_level * 140 / 127;
        cv_text(6, 108, &FONT_XS, BASS_AB[set.p.bass_type], G_TEXT);
        cv_rect(48, 114, 140, 4, G_DIM);
        cv_rect(48, 114, set.p.bass ? w : 0, 4, K_ORANGE);
        cv_text(198, 108, &FONT_XS, set.p.bass == 0 ? "OFF" : set.p.bass == 1 ? "ROOT" : "PLS", G_TEXT);
    }
    cv_text(6, 129, &FONT_XS, "FX AGAIN: EACH EFFECT", G_LINE);
    cv_blit(0, 24);
}

/* ---- the effects one by one (FX again and again): the type big, a picture of what the knobs do ---- */
static void fx_head(const char *type)    /* the type (K1, blue), and the dots: where in FX we are */
{
    cv_text(6, 0, &FONT_L, type, K_BLUE);
    fx_dots(1 + ui.page - PG_CHO, 8);
}

static void mix_bar(int32_t v)           /* K2, green: how much of it */
{
    cv_rect(6, 136, 228, 3, G_DIM);
    cv_rect(6, 136, v * 228 / 127, 3, K_GREEN);
}

static void draw_cho(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    float t = (float)(plat_ms() % 100000u) * 0.001f;
    float hz = 0.05f * fm_exp2f((float)s->cho_rate * (7.0f / 127.0f)), ph = t * (hz < 3.0f ? hz : 3.0f);
    float a = 4.0f + (float)s->cho_depth * (34.0f / 127.0f);
    int32_t x, k, n = s->cho_type == FL_CHO_ENSEMBLE ? 3 : s->cho_type == FL_CHO_CLASSIC ? 2 : 1;
    char tt[16];
    cv_begin(240, 144, C_BLACK);
    fx_head(FL_CHO_NAME[s->cho_type]);
    {                                    /* RATE, in Hz with a decimal */
        int32_t d = (int32_t)(hz * 10.0f + 0.5f);
        char f[4];
        int_text(d / 10, tt);
        text_cat(tt, ".");
        int_text(d % 10, f);
        text_cat(tt, f);
    }
    if (s->cho_type == FL_CHO_ROTARY) {  /* the horn going round */
        float c = fm_sin_turns(ph + 0.25f), sn = fm_sin_turns(ph);
        ring(120, 84, 40, G_LINE);
        ring(120, 84, 41, G_LINE);
        line2(120 - (int32_t)(36.0f * c), 84 - (int32_t)(36.0f * sn * 0.4f), 120 + (int32_t)(36.0f * c),
              84 + (int32_t)(36.0f * sn * 0.4f), K_WHITE);
        disc(120 + (int32_t)(36.0f * c), 84 + (int32_t)(36.0f * sn * 0.4f), 6, K_ORANGE);
    } else {
        for (k = 0; k < n; k++) {        /* the taps, each a wave swaying: depth (orange) how far */
            int32_t py = 0;
            uint16_t col = k == 0 ? K_ORANGE : k == 1 ? K_WHITE : RGB(150, 150, 160);
            for (x = 6; x <= 234; x++) {
                float u = (float)(x - 6) / 228.0f;
                int32_t y = 84 - (int32_t)(a * fm_sin_turns(u * 2.0f + ph + (float)k / (float)n));
                if (x > 6)
                    line2(x - 1, py, x, y, col);
                py = y;
            }
        }
        if (s->cho_type == FL_CHO_FLANGER)   /* the comb's notches sweeping */
            for (k = 0; k < 6; k++) {
                int32_t nx = 20 + k * 38 + (int32_t)(14.0f * fm_sin_turns(ph));
                cv_rect(nx, 46, 1, 76, G_LINE);
            }
    }
    cv_text(234 - text_w(&FONT_XS, tt) - 24, 124, &FONT_XS, tt, K_WHITE);
    cv_text(234 - 18, 124, &FONT_XS, "Hz", G_TEXT);
    mix_bar(s->chorus);
    cv_blit(0, 24);
}

static void draw_dly(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    uint32_t now = plat_ms();
    float beats = FL_DLY_TIME_BEATS[s->dly_time], g = 1.0f, fb = 0.1f + 0.85f * (float)s->dly_fb / 127.0f;
    int32_t gap = (int32_t)(beats * 48.0f), i, x, h0 = 54, dt = s->dly_type;
    int32_t lit = (int32_t)(now / (uint32_t)(60000u / set.p.bpm * (uint32_t)(beats * 100.0f) / 100u + 1u) % 12u);
    cv_begin(240, 144, C_BLACK);
    fx_head(FL_DLY_NAME[dt]);
    cv_text(234 - text_w(&FONT_B, FL_DLY_TIME_NAME[s->dly_time]), 42, &FONT_B, FL_DLY_TIME_NAME[s->dly_time], K_WHITE);
    for (i = 0; i <= 4; i++)             /* the beats */
        cv_rect(10 + i * 48, 128, 1, 6, G_LINE);
    cv_rect(10, 132, 220, 1, G_LINE);
    for (i = 0, x = 10; x < 232 && i < 12; i++, x += gap) {   /* the repeats: one each TIME, smaller by FEEDBACK */
        int32_t h = (int32_t)((float)h0 * g), w = dt == FL_DLY_HIFI ? 2 : 6, y;
        uint16_t c = i == lit ? K_ORANGE : i == 0 ? K_WHITE : RGB(200, 110, 50);
        if (h < 2)
            break;
        if (dt == FL_DLY_LOFI)           /* in steps */
            h = (h + 7) / 8 * 8;
        y = dt == FL_DLY_PINGPONG && (i & 1) ? 128 - h / 2 : 128 - h;
        if (dt == FL_DLY_PINGPONG && (i & 1))
            h /= 2;                      /* (the other side) */
        if (dt == FL_DLY_REVERSE) {      /* each repeat swelling instead of struck */
            int32_t k;
            for (k = 0; k < 10 && x + k < 232; k++)
                cv_rect(x + k - 10 + (i ? 0 : 10), 128 - h * (k + 1) / 10, 1, h * (k + 1) / 10, c);
        } else {
            cv_rect(x, y, w, h, c);
            if (dt == FL_DLY_TAPE)       /* smeared */
                cv_rect(x + w, y + 3, 3, h - 3 > 0 ? h - 3 : 1, RGB(110, 60, 30));
        }
        g *= fb;
        if (gap < 4)
            break;
    }
    mix_bar(s->delay);
    cv_blit(0, 24);
}

static void draw_rev(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    float t = (float)(plat_ms() % 100000u) * 0.001f;
    int32_t i, n = 2 + s->rev_size * 7 / 127, rt = s->rev_type;
    uint16_t hi = s->rev_tone > 84 ? K_WHITE : s->rev_tone > 42 ? RGB(170, 170, 180) : RGB(110, 100, 90);
    float grow = t * 5.0f - fm_floorf(t * 5.0f / 6.0f) * 6.0f;
    uint32_t r = 777u;
    cv_begin(240, 144, C_BLACK);
    fx_head(FL_REV_NAME[rt]);
    for (i = 0; i < n; i++) {            /* DECAY: how many; TONE: how bright */
        int32_t q = 4 + i * 6 + (int32_t)grow;
        uint16_t c = i == n - 1 ? G_LINE : i < 2 ? K_ORANGE : hi;
        switch (rt) {
        case FL_REV_ROOM:                /* walls */
            cv_rect(120 - q, 84 - q * 2 / 3, 2 * q, 1, c);
            cv_rect(120 - q, 84 + q * 2 / 3, 2 * q, 1, c);
            cv_rect(120 - q, 84 - q * 2 / 3, 1, q * 4 / 3, c);
            cv_rect(120 + q, 84 - q * 2 / 3, 1, q * 4 / 3, c);
            break;
        case FL_REV_PLATE:               /* a plate, ringing */
            cv_rect(30, 50 + i * 9, 180, 1, c);
            cv_rect(30 + (int32_t)(8.0f * fm_sin_turns(t * 2.0f + (float)i * 0.3f)) + 80, 48 + i * 9, 20, 4, c);
            break;
        case FL_REV_CLOUD: {             /* drifting */
            int32_t k;
            for (k = 0; k < 8; k++) {
                r = r * 1103515245u + 12345u;
                cv_rect(20 + (int32_t)((r >> 8) % 200u) + (int32_t)(6.0f * fm_sin_turns(t * 0.3f + (float)k)),
                        44 + (int32_t)((r >> 20) % 80u), 3, 3, c);
            }
            break;
        }
        default:                         /* HALL, SHIMMER: rings */
            ring(120, 84, q, c);
            break;
        }
    }
    if (rt == FL_REV_SHIMMER)            /* sparks rising an octave */
        for (i = 0; i < 10; i++) {
            float u = t * 0.6f + (float)i * 0.1f;
            int32_t y = 124 - (int32_t)((u - fm_floorf(u)) * 84.0f);
            cv_rect(40 + i * 17, y, 2, 2, K_WHITE);
        }
    mix_bar(s->reverb);
    cv_blit(0, 24);
}

static void draw_bass(void)
{
    int32_t x, py = 0, on = set.p.bass != 0, ty = set.p.bass_type;
    cv_begin(240, 144, C_BLACK);
    fx_head(FL_BASS_NAME[ty]);
    for (x = 0; x <= 200; x++) {         /* two cycles of its wave */
        float u = (float)x / 100.0f, ph = u - fm_floorf(u), y;
        switch (ty) {
        case FL_BASS_SUB: y = fm_sin_turns(ph); break;
        case FL_BASS_SAW: y = 1.0f - 2.0f * ph; break;
        case FL_BASS_SQUARE: y = ph < 0.5f ? 0.8f : -0.8f; break;
        case FL_BASS_FM: y = fm_sin_turns(ph + 0.4f * fm_sin_turns(ph)); break;
        case FL_BASS_PLUCK: y = (0.7f * fm_sin_turns(ph) + 0.45f * (1.0f - 2.0f * ph)) * (1.0f - u * 0.4f); break;
        default: y = 0.7f * fm_sin_turns(ph) + 0.45f * (1.0f - 2.0f * ph); break;
        }
        {
            int32_t yy = 82 - (int32_t)(y * 28.0f);
            if (x)
                line2(14 + x - 1, py, 14 + x, yy, on ? K_WHITE : G_LINE);
            py = yy;
        }
    }
    {                                    /* TONE (orange): its filter */
        int32_t fx = 30 + set.p.bass_tone * 160 / 127;
        cv_rect(14, 124, fx - 14, 2, K_ORANGE);
        line2(fx, 124, fx + 24, 132, K_ORANGE);
    }
    cv_text(170, 42, &FONT_XS, "PLAY", G_TEXT);
    cv_text(206, 42, &FONT_XS, set.p.bass == 0 ? "OFF" : set.p.bass == 1 ? "ROOT" : "PLS", K_WHITE);
    cv_rect(226, 70, 6, 56, G_DIM);      /* LEVEL (green) */
    cv_rect(226, 126 - set.p.bass_level * 56 / 127, 6, set.p.bass_level * 56 / 127, K_GREEN);
    cv_blit(0, 24);
}


/* ---- ARP: how the chord is played, 16 steps on a piano roll ---- */
static void draw_arp(void)
{
    static const uint8_t DEMO[4] = {60, 64, 67, 71};   /* (with no chord: Cmaj7) */
    uint8_t notes[FL_MAX_CHORD * 2];
    int n = 0, i, rows, perf = set.p.perf;
    const int32_t gx = 8, gy = 24, gw = 224, gh = 96, cw = 14;
    float gate = set.p.gate ? 0.05f + (float)set.p.gate * (0.9f / 127.0f) : perf == FL_PERF_PATTERN ? 0.8f : 0.6f;
    float sw = (float)set.p.swing * (0.4f / 127.0f);
    char t[16];
    uint32_t rnd = 12345u;
    for (i = 0; i < fl_view.nnotes; i++)
        notes[n++] = fl_view.notes[i];
    if (!n)
        for (i = 0; i < 4; i++)
            notes[n++] = DEMO[i];
    rows = n;
    if (perf >= FL_PERF_UP && perf <= FL_PERF_RANDOM) {   /* the arps run over two octaves */
        for (i = 0; i < rows; i++)
            notes[n++] = (uint8_t)(notes[i] + 12);
        rows = n;
    }
    cv_begin(240, 144, C_BLACK);
    i = cv_text(6, 0, &FONT_B, FL_PERF_NAME[perf], K_BLUE);
    rate_text(t);
    if (perf != FL_PERF_CHORD)
        cv_text(i + 10, 0, &FONT_B, t, K_GREEN);
    if (set.p.hold) {
        int32_t w = text_w(&FONT_XS, "HOLD");
        cv_rect(232 - w - 8, 1, w + 8, 16, K_ORANGE);
        cv_text(232 - w - 4, 1, &FONT_XS, "HOLD", C_BLACK);
    }
    for (i = 0; i <= 16; i++)            /* the grid: beats brighter */
        cv_rect(gx + i * cw, gy, 1, gh, (i & 3) ? G_DIM : G_LINE);
    {
        int32_t rh = gh / rows, step, s0 = -1, ai = 0, dir = 1;
        if (rh > 14)
            rh = 14;
        if (perf == FL_PERF_DOWN) {
            ai = rows - 1;
            dir = -1;
        }
        for (step = 0; step < 16; step++) {
            int32_t x = gx + step * cw + 1 + ((step & 1) ? (int32_t)(sw * (float)cw) : 0);
            int32_t w = (int32_t)(gate * (float)cw);
            if (w < 2)
                w = 2;
            switch (perf) {
            case FL_PERF_CHORD:
            case FL_PERF_STRUM:
                if (step == 0)
                    for (i = 0; i < rows; i++) {
                        int32_t off = perf == FL_PERF_STRUM ? i * (2 + set.p.rate / 16) : 0;
                        cv_rect(gx + 1 + off, gy + gh - (i + 1) * rh + 1, gw - 2 - off, rh - 2, K_WHITE);
                    }
                break;
            case FL_PERF_PATTERN:
                if (FL_PATTERNS[set.p.rate * 8 / 128] >> step & 1u)
                    for (i = 0; i < rows; i++)
                        cv_rect(x, gy + gh - (i + 1) * rh + 1, w, rh - 2, K_WHITE);
                break;
            default:
                cv_rect(x, gy + gh - (ai + 1) * rh + 1, w, rh - 2, K_WHITE);
                if (perf == FL_PERF_RANDOM) {
                    rnd = rnd * 1103515245u + 12345u;
                    ai = (int32_t)((rnd >> 16) % (uint32_t)rows);
                } else if (perf == FL_PERF_UPDOWN) {
                    if (rows > 1) {
                        if (ai + dir < 0 || ai + dir >= rows)
                            dir = -dir;
                        ai += dir;
                    }
                } else {
                    ai = (ai + dir + rows) % rows;
                }
                break;
            }
            (void)s0;
        }
    }
    if (perf >= FL_PERF_UP && fl_view.nnotes) {   /* where it is */
        int32_t st = (int32_t)((fl_view.step + 15u) & 15u);
        cv_rect(gx + st * cw, gy + gh + 3, cw, 3, K_GREEN);
    }
    cv_text(6, 128, &FONT_XS, fl_view.nnotes ? (const char *)fl_view.name : "Cmaj7 (play a chord)", G_TEXT);
    cv_blit(0, 24);
}

/* ---- SEQ: the clock and the looper ---- */
static void draw_seq(void)
{
    static const uint8_t BARS[5] = {0, 1, 2, 4, 8};
    char t[16];
    int32_t i, x, beat;
    uint32_t st = fl_view.loop_state;
    float sw = (float)set.p.swing * (0.4f / 127.0f), pos;
    cv_begin(240, 144, C_BLACK);
    int_text(set.p.bpm, t);
    x = cv_text(6, 0, &FONT_L, t, K_BLUE);
    cv_text(x + 6, 10, &FONT_XS, "BPM", G_TEXT);
    /* where the beat is: the loop's when it plays, else the clock's */
    if (st == 2 && fl_view.loop_beats)
        pos = (float)fl_view.loop_pos / 1024.0f * (float)fl_view.loop_beats;
    else
        pos = (float)(plat_ms() % 600000u) * (float)set.p.bpm / 60000.0f;
    beat = (int32_t)pos;
    for (i = 0; i < 4; i++) {            /* the click: four beats, the first higher */
        int on = (beat & 3) == i && pos - (float)beat < 0.3f;
        int32_t cx = 150 + i * 22;
        if (set.p.click)
            disc(cx, 14, i ? 6 : 8, on ? K_ORANGE : RGB(90, 50, 30));
        else
            ring(cx, 14, i ? 6 : 8, G_LINE);
    }
    cv_text(6, 34, &FONT_XS, "SWING", G_TEXT);
    for (i = 0; i < 8; i++) {            /* eighths: the off ones late by the swing */
        int32_t cx = 66 + i * 21 + ((i & 1) ? (int32_t)(sw * 21.0f) : 0);
        cv_rect(66 + i * 21, 48, 1, 4, G_LINE);
        disc(cx, 40, (i & 1) ? 3 : 4, K_GREEN);
    }
    /* the loop: its bars, filled as it plays */
    {
        int32_t bars = set.p.loop_len ? BARS[set.p.loop_len] : (fl_view.loop_beats + 3) / 4;
        int32_t y = 70, w, gap = 4;
        const char *state = st == 1 ? "REC" : st == 2 ? "PLAY" : st == 3 ? "STOP" : "EMPTY";
        x = cv_text(6, 112, &FONT_XS, "LOOP", G_TEXT);
        x = cv_text(x + 6, 112, &FONT_XS, state, st == 1 ? G_RED : st == 2 ? K_GREEN : K_WHITE);
        t[0] = 0;
        if (!set.p.loop_len)
            text_cat(t, "FREE LENGTH");
        else
            text_cat(t, FL_LOOP_LEN_NAME[set.p.loop_len]);
        cv_text(234 - text_w(&FONT_XS, t), 112, &FONT_XS, t, K_WHITE);
        if (bars < 1)
            bars = 1;
        w = (228 - gap * (bars - 1)) / bars;
        for (i = 0; i < bars; i++) {
            int32_t bx = 6 + i * (w + gap);
            int32_t b;
            cv_rect(bx, y, w, 30, G_DIM);
            cv_rect(bx, y, w, 2, set.p.loop_len ? K_WHITE : G_LINE);
            for (b = 1; b < 4; b++)      /* the beats */
                cv_rect(bx + b * w / 4, y + 22, 1, 8, G_LINE);
        }
        if (st == 2) {
            int32_t px = 6 + (int32_t)((float)fl_view.loop_pos / 1024.0f * 228.0f);
            cv_rect(px, y, 2, 30, K_WHITE);
        } else if (st == 1) {
            cv_rect(6, y + 12, 6, 6, G_RED);
        }
        cv_text(6, 128, &FONT_XS, "REC: RECORD   PLAY: PLAY / STOP", G_LINE);
    }
    cv_blit(0, 24);
}

/* ---- KEY (SEL): the key's chords, the voicing, the bass ---- */
static void draw_key(void)
{
    static const char *const DEG[7] = {"I", "ii", "iii", "IV", "V", "vi", "vii"};
    static const uint8_t STEP[7] = {0, 2, 4, 5, 7, 9, 11};
    char t[24];
    int32_t i, x;
    cv_begin(240, 144, C_BLACK);
    if (set.p.key < 0) {
        cv_text(6, 0, &FONT_L, "Key off", K_BLUE);
        cv_text(6, 40, &FONT_XS, "THE CHORD BUTTONS SAY IT ALL", G_TEXT);
    } else {
        t[0] = 0;
        text_cat(t, KEY_NAME[set.p.key]);
        text_cat(t, " major");
        cv_text(6, 0, &FONT_L, t, K_BLUE);
        for (i = 0; i < 7; i++) {        /* each degree's chord, as a root alone plays it */
            char nm[16];
            int32_t cx = 20 + i * 33;
            fl_chord_name(0, (set.p.key + STEP[i]) % 12, set.p.key, nm);
            text_mid(cx, 36, &FONT_XS, DEG[i], G_TEXT);
            text_mid(cx, 52, &FONT_XS, nm, K_WHITE);
        }
    }
    /* the voicing: a C triad, voiced, on a little staff */
    {
        static const int8_t TRIAD[3] = {0, 4, 7};
        uint8_t out[FL_MAX_CHORD];
        int n = fl_voice_chord(TRIAD, 3, 0, 62, set.p.voicing, 0, 0, out);
        for (i = 0; i < 5; i++)
            cv_rect(6, 80 + i * 7, 110, 1, G_LINE);
        for (i = 0; i < n; i++) {
            int32_t y = 112 - (int32_t)(out[i] - 48) * 2;
            disc(30 + i * 22, y, 4, K_GREEN);
        }
        cv_text(6, 124, &FONT_XS, "VOICING", G_TEXT);
        cv_text(66, 124, &FONT_XS, FL_VOICING_NAME[set.p.voicing], K_GREEN);
    }
    /* the bass: its mode, its level */
    {
        x = cv_text(130, 76, &FONT_XS, "BASS", G_TEXT);
        cv_text(x + 6, 76, &FONT_XS, BASS_NAME[set.p.bass], K_WHITE);
        for (i = 0; i < 8; i++) {        /* how it plays: held, or pulsing root / octave */
            int32_t bx = 130 + i * 13, up = set.p.bass == 2 && (i & 1);
            if (set.p.bass == 1)
                cv_rect(130, 104, 100, 4, K_WHITE);
            else if (set.p.bass == 2)
                cv_rect(bx, up ? 96 : 104, 10, 4, K_WHITE);
        }
        if (!set.p.bass)
            cv_rect(130, 104, 100, 1, G_LINE);
        cv_rect(130, 128, 100, 4, G_DIM);
        cv_rect(130, 128, set.p.bass_level * 100 / 127, 4, K_ORANGE);
    }
    cv_blit(0, 24);
}

/* ---- GLOBAL (GLO): MIDI, the overall tone and space, the version ---- */
static void draw_glo(void)
{
    char t[24];
    int32_t i, x;
    cv_begin(240, 144, C_BLACK);
    x = cv_text(6, 0, &FONT_L, "MIDI", G_TEXT);
    cv_text(x + 10, 0, &FONT_L, set.p.midi_out ? "out on" : "out off", set.p.midi_out ? K_BLUE : G_LINE);
    cv_text(6, 34, &FONT_XS, "CHANNEL", G_TEXT);
    for (i = 0; i < 16; i++) {           /* the 16 channels: the one in use */
        int32_t bx = 6 + i * 14;
        int on = i == set.p.midi_ch;
        cv_rect(bx, 52, 12, 16, on ? K_GREEN : G_DIM);
        if (on) {
            int_text(i + 1, t);
            text_mid(bx + 6, 53, &FONT_XS, t, C_BLACK);
        }
    }
    cv_text(6, 72, &FONT_XS, "TONE", G_TEXT);
    cv_rect(60, 79, 170, 2, G_DIM);
    cv_rect(144, 74, 1, 12, G_LINE);
    disc(60 + (set.p.tone + 64) * 170 / 127, 80, 5, K_WHITE);
    cv_text(6, 92, &FONT_XS, "SPACE", G_TEXT);
    cv_rect(60, 98, 170, 4, G_DIM);
    cv_rect(60, 98, set.p.space * 170 / 127, 4, K_ORANGE);
    t[0] = 0;
    text_cat(t, APP_NAME " v" FLORA_VERSION);
    cv_text(6, 124, &FONT_XS, t, K_WHITE);
    int_text((set.p.midi_ch + 1) % 16 + 1, t);   /* the bass's channel */
    {
        char b[24] = "BASS CH ";
        text_cat(b, t);
        text_cat(b, "  IN: ANY");
        cv_text(234 - text_w(&FONT_XS, b), 124, &FONT_XS, b, G_LINE);
    }
    cv_blit(0, 24);
}

/* ---- SAVE: the eight sounds, which are changed, and the way back to the factory ---- */
static void draw_save(void)
{
    int32_t i;
    cv_begin(240, 144, C_BLACK);
    cv_text(6, 0, &FONT_XS, set_dirty ? "CHANGES NOT SAVED" : "ALL SAVED", set_dirty ? K_ORANGE : K_GREEN);
    cv_text(234 - text_w(&FONT_XS, "v" FLORA_VERSION), 0, &FONT_XS, "v" FLORA_VERSION, G_LINE);
    for (i = set.p.preset / 8 * 8; i < set.p.preset / 8 * 8 + 8; i++) {   /* the preset's eight: two columns of four */
        int32_t x = 6 + ((i % 8) / 4) * 116, y = 22 + (i % 4) * 22;
        int cur = i == set.p.preset;
        char nm[4];
        if (i >= FL_NPRESETS)
            break;
        if (cur)
            cv_rect(x - 2, y - 1, 112, 20, K_BLUE);
        int_text(i + 1, nm);
        cv_text(x + 2, y, &FONT_XS, nm, cur ? C_BLACK : G_TEXT);
        cv_text(x + 16, y, &FONT_XS, FL_PRESET_NAME[i], cur ? C_BLACK : K_WHITE);
        if (sound_changed(i))            /* edited: a dot */
            disc(x + 102, y + 9, 3, cur ? C_BLACK : K_ORANGE);
    }
    if (ui.reset) {                      /* K4 on its way to the factory sound */
        cv_rect(6, 114, 228, 4, G_DIM);
        cv_rect(6, 114, ui.reset * 228 / 100, 4, K_ORANGE);
        cv_text(6, 124, &FONT_XS, "KEEP TURNING K4: FACTORY SOUND", K_ORANGE);
    } else {
        cv_text(6, 124, &FONT_XS, "SAVE: STORE   HOME: BACK", G_TEXT);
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
        float v = knob_get(ui.page, k, t);
        if (v < 0.0f) {                  /* no knob here: an empty ring */
            ring(30 + k * 60, 28, 19, G_DIM);
            continue;
        }
        dial(30 + k * 60, 28, v, KCOL[k], KNOB_NAME[ui.page][k], t);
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
    case PG_ARP: draw_arp(); break;
    case PG_SEQ: draw_seq(); break;
    case PG_KEY: draw_key(); break;
    case PG_GLO: draw_glo(); break;
    case PG_SAVE: draw_save(); break;
    case PG_CHO: draw_cho(); break;
    case PG_DLY: draw_dly(); break;
    case PG_REV: draw_rev(); break;
    case PG_BASS: draw_bass(); break;
    default: draw_play(); break;
    }
}

/* ---- the splash: a flower opening, in lines, its petals in the knobs' colours; FLORA and the version under it.
 * About two seconds; any key or button ends it (and plays as usual). Drawn in two strips of 120 rows: oy is the
 * strip's first screen row */
#define SPLASH_MS 2600u
static float smooth01(float x)
{
    x = fm_clampf(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

static void splash_strip(float t, int32_t oy)
{
    static const uint16_t DARK[4] = {RGB(16, 34, 70), RGB(14, 56, 30), RGB(52, 52, 58), RGB(70, 32, 10)};
    const int32_t cx = 120, cy = 92 - oy, n = 8;
    float open = smooth01((t - 0.15f) / 1.3f), breathe = 1.0f + 0.03f * fm_sin_turns(t * 0.5f) * open;
    float len = (16.0f + 58.0f * open) * breathe, wid = 6.0f + 12.0f * open;
    int32_t order, i, k;
    char v[16] = "v" FLORA_VERSION;
    cv_begin(240, 120, C_BLACK);
    {                                    /* the stem and a leaf */
        int32_t top = cy + (int32_t)(6.0f + 4.0f * open), bot = 168 - oy;
        line2(cx, top, cx, bot, RGB(40, 120, 70));
        line2(cx, bot - 26, cx + 22, bot - 40, RGB(40, 120, 70));
        line2(cx + 22, bot - 40, cx + 6, bot - 22, RGB(40, 120, 70));
    }
    for (order = 0; order < n; order++) {   /* the side petals first, the middle ones over them */
        int32_t j = order / 2, idx = (order & 1) ? n / 2 + j : n / 2 - 1 - j;
        float rel = (float)idx - (float)(n - 1) * 0.5f;
        float ang = -0.25f + open * rel * (1.0f / (float)n) + (1.0f - open) * rel * 0.018f;   /* in turns */
        float dx = fm_sin_turns(ang + 0.25f), dy = fm_sin_turns(ang), px = -dy, py = dx;
        uint16_t col = KCOL[idx & 3], dark = DARK[idx & 3];
        int32_t lx = 0, ly = 0, rx = 0, ry = 0;
        for (k = 0; k <= 20; k++) {      /* filled with discs along it, then its outline */
            float u = (float)k / 20.0f, w = wid * fm_sin_turns(u * 0.5f) * (1.0f - 0.25f * u);
            int32_t ax = cx + (int32_t)(dx * u * len), ay = cy + (int32_t)(dy * u * len);
            disc(ax, ay, (int32_t)w, dark);
        }
        for (k = 0; k <= 20; k++) {
            float u = (float)k / 20.0f, w = wid * fm_sin_turns(u * 0.5f) * (1.0f - 0.25f * u);
            float ax = (float)cx + dx * u * len, ay = (float)cy + dy * u * len;
            int32_t nlx = (int32_t)(ax + px * w), nly = (int32_t)(ay + py * w);
            int32_t nrx = (int32_t)(ax - px * w), nry = (int32_t)(ay - py * w);
            if (k) {
                line2(lx, ly, nlx, nly, col);
                line2(rx, ry, nrx, nry, col);
            }
            lx = nlx;
            ly = nly;
            rx = nrx;
            ry = nry;
        }
        cv_line(cx, cy, cx + (int32_t)(dx * len * 0.8f), cy + (int32_t)(dy * len * 0.8f), col);   /* its rib */
    }
    disc(cx, cy, 3 + (int32_t)(7.0f * open), K_YELLOW);   /* the heart, and its stamens as it opens */
    if (open > 0.7f)
        for (i = 0; i < 10; i++) {
            float a = (float)i / 10.0f + t * 0.05f, r = 12.0f + 6.0f * (open - 0.7f) / 0.3f;
            disc(cx + (int32_t)(r * fm_sin_turns(a + 0.25f)), cy + (int32_t)(r * fm_sin_turns(a)), 2, K_YELLOW);
        }
    if (t > 0.9f) {                      /* the name, then the version */
        text_mid(120, 176 - oy, &FONT_L, "FLORA", K_WHITE);
        if (t > 1.2f)
            text_mid(120, 212 - oy, &FONT_XS, v, G_TEXT);
    }
    cv_blit(0, (uint32_t)oy);
}

static void draw_splash(uint32_t ms)
{
    float t = (float)ms * 0.001f;
    splash_strip(t, 0);
    splash_strip(t, 120);
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.splash = 1;
    ui.splash_t0 = plat_ms();
    ui.redraw = 1;
    if (ann_on())
        app_say(APP_NAME, "v" FLORA_VERSION);
}

void app_frame(void)
{
    static uint32_t last_set, last_msg, last_step;
    uint32_t now = plat_ms(), sig;
    input();
    speak();
    if (ui.splash) {                     /* the flower, till it is done or a hand plays */
        static uint32_t drawn;
        if (ui.keys || ui.btn || ui.midi_mods || now - ui.splash_t0 >= SPLASH_MS) {
            ui.splash = 0;
            ui.redraw = 1;
        } else {
            if (now - drawn >= 33u) {
                drawn = now;
                draw_splash(now - ui.splash_t0);
            }
            return;
        }
    }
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
    } else if ((ui.page == PG_MAIN || ui.page == PG_ARP) && (fl_view.serial != ui.serial || fl_view.step != last_step)) {
        ui.serial = fl_view.serial;      /* a new chord, an arp's step */
        last_step = fl_view.step;
        ui.loop_drawn = now;
        draw_page();
    } else if (now - ui.loop_drawn >= 50u && (ui.page == PG_FX || ui.page == PG_LFO || ui.page == PG_SEQ ||
                                              ui.page == PG_CHO || ui.page == PG_DLY || ui.page == PG_REV ||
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
    else if (!strcmp(what, "page"))      /* the page on screen: 0 PLAY, 1 FX, 2 ENV, 3 LFO, 4 EDIT, 5 ARP, 6 SEQ,
                                          * 7 KEY, 8 GLOBAL, 9 SAVE, 10 CHORUS, 11 DELAY, 12 REVERB, 13 BASS */
        *got = ui.page;
    else if (!strcmp(what, "splash"))    /* the flower still on screen */
        *got = ui.splash;
    else if (!strcmp(what, "chotype"))
        *got = set.p.sound[set.p.preset].cho_type;
    else if (!strcmp(what, "dlytype"))
        *got = set.p.sound[set.p.preset].dly_type;
    else if (!strcmp(what, "revtype"))
        *got = set.p.sound[set.p.preset].rev_type;
    else if (!strcmp(what, "basstype"))
        *got = set.p.bass_type;
    else if (!strcmp(what, "looplen"))
        *got = set.p.loop_len;
    else if (!strcmp(what, "click"))
        *got = set.p.click;
    else if (!strcmp(what, "midich"))
        *got = set.p.midi_ch;
    else if (!strcmp(what, "voices"))
        *got = fl_view.active_voices;
    else
        return 0;
    return 1;
}
#endif
