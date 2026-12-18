/* SPDX-License-Identifier: MPL-2.0 */
/* FLORA on the FM-1: the panel, the screen, MIDI and the settings around the engine (flora_engine.c).
 *
 *   The keys:     F3 .. C4 (the eight lowest) are the chord buttons: DIM, MIN, MAJ, SUS, 6, m7, M7, 9.
 *                 C#4 .. G5 pick the root. Hold chord buttons, then play roots (or the other way round).
 *   The buttons:  FX, ENV, LFO, EDIT, ARP, SEQ, SEL, GLO, SAVE: one tap enters that page (K1..K4 edit it), more
 *                 taps step through its other pages (FX: chorus, delay, reverb, bass; ENV: the filter's; LFO: shape,
 *                 mod; EDIT: the oscillator; ARP: more; SEL: the scale), then back to PLAY; HOME goes back to PLAY.
 *                 HOME on PLAY: the FM-1's own settings (MIDI, clock, panel, system), a tap each; HOME held: all
 *                 notes off. SAVE on its page stores. PLAY / REC the chord looper (REC held: clear), OCT- / OCT+.
 *   The encoders: SELECT key (off, C .. B), ALGO voicing, PRESET sound; K1 tempo, K2 rate, K3 tone, K4 space.
 *
 * Part of the unity build (device/unity.c, host/plat_host.c), after the platform: gfx.c and announce.c are in
 * scope. The engine is its own unit (fm1.toml o2). */
#include "flora_engine.h"
#include "fastmath.h"

#define SET_MAGIC 0x464C5233u            /* "FLR3": 0.6, sounds of 48 bytes, the FM-1's own settings */
#define SET_MAGIC_2 0x464C5232u          /* "FLR2": 0.4 .. 0.5, 24 sounds of 32 */
#define SET_MAGIC_1 0x464C5231u          /* "FLR1": 0.1 .. 0.3, 8 sounds */
/* the FM-1's own settings (HOME): MIDI, the clock, the panel */
typedef struct {
    uint8_t in_ch;                       /* MIDI in: 0 any channel, 1..16 that one */
    uint8_t in_port;                     /* 0 any, 1 USB (and Bluetooth), 2 the TRS jack */
    uint8_t thru;                        /* what comes in on the jack (or Bluetooth) goes on out to USB */
    uint8_t clk_src;                     /* the tempo: 0 its own, 1 MIDI clock from USB, 2 from the jack, 3 either */
    uint8_t clk_out;                     /* MIDI clock out to USB (24 a beat) */
    uint8_t transport;                   /* Start / Stop: in (from the clock source) and out (with the clock) */
    uint8_t backlight;                   /* the screen, 8..16 (half .. full) */
    uint8_t chord_led;                   /* the chord keys' light: 0 off, 1 dim, 2 bright */
    uint8_t note_led;                    /* the root keys': 0 off, 1 the C, 2 the key's scale, 3 all */
    uint8_t glow;                        /* the dim lights, 1..8 */
    uint8_t in_keys;                     /* MIDI in notes: 0 SPLIT (F3..C4 the chord buttons, the rest roots), 1 ROOTS
                                          * (every note a root: a keyboard plays FLORA's chords from any key) */
    uint8_t rsv[5];
} fm1_setup_t;
typedef struct {
    uint32_t magic;
    fl_params_t p;
    fm1_setup_t d;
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
       PG_BASS, PG_FENV, PG_LFO2, PG_LFO3, PG_OSC, PG_ARP2, PG_SCALE, PG_MIDI, PG_CLOCK, PG_PANEL, PG_SYS, NPG };
static const char *const PAGE_NAME[NPG] = {"PLAY", "FX", "ENV", "LFO", "EDIT", "ARP", "SEQ", "KEY", "GLOBAL", "SAVE",
                                           "CHORUS", "DELAY", "REVERB", "BASS", "FILTER ENV", "LFO SHAPE",
                                           "LFO MOD", "OSC", "ARP 2", "SCALE", "MIDI", "CLOCK", "PANEL", "SYSTEM"};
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
    {"F.ATTACK", "F.DECAY", "F.SUSTAIN", "F.RELEASE"},
    {"SHAPE", "SYNC", "FADE", "RETRIG"},
    {"TREMOLO", "PAN", "TIMBRE", "DRIFT"},
    {"ENGINE", "WAVE", "SUB", "NOISE"},
    {"RANGE", "ACCENT", "HUMANIZE", "STRUM"},
    {"MODE", "AUTO 7TH", "BASS OCT", "TRANSP"},
    {"IN CH", "IN PORT", "IN KEYS", "OUT CH"},
    {"SOURCE", "CLK OUT", "START", "TEMPO"},
    {"SCREEN", "CHORDS", "NOTES", "GLOW"},
    {"TRANSP", "TUNE", "THRU", "RESET"},
};
/* the settings pages' rows, longer */
static const char *const ROW_NAME[4][4] = {
    {"IN CHANNEL", "IN PORT", "IN KEYS", "OUT CHANNEL"},
    {"TEMPO FROM", "CLOCK OUT  USB", "START / STOP", "TEMPO"},
    {"SCREEN", "CHORD KEYS LIGHT", "NOTE KEYS LIGHT", "DIM LIGHTS"},
    {"TRANSPOSE", "TUNE", "THRU  JACK > USB", "RESET ALL  (TURN)"},
};
static const char *const LFO_AB[FL_NLFO] = {"SINE", "TRI", "SAW+", "SAW-", "SQR", "S&H", "SMTH"};
static const char *const SCALE_AB[FL_NSCALE] = {"MAJ", "DOR", "PHR", "LYD", "MIX", "MIN", "LOC"};
static const char *const ENG_NAME[4] = {"VA", "FM", "REED", "ORGAN"};
static const uint8_t NWAVE[4] = {3, 8, 1, 2};   /* per engine */
static const char *const VA_W[3] = {"SAW", "SQUARE", "SAW+SQR"};
static const char *const FM_W[8] = {"1:1", "1:2", "1:3.5", "1:0.5", "1:7", "1:1.41", "1:3", "1:14"};
static const char *const ORG_W[2] = {"4 BARS", "5 BARS"};
static const char *const OFF_ON[2] = {"OFF", "ON"};
static const char *const IN_KEYS[2] = {"SPLIT", "ROOTS"};
static const char *const PORT_NAME[3] = {"ANY", "USB", "JACK"};
static const char *const SRC_NAME[4] = {"OWN", "USB", "JACK", "ANY"};
static const char *const LED3[3] = {"OFF", "LOW", "HIGH"};
static const char *const NOTE_LED[4] = {"OFF", "C", "SCALE", "ALL"};
static const char *const STRUM_NAME[3] = {"UP", "DOWN", "ALT"};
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

/* ------------------------------------------------------------ MIDI clock --- */
/* out: 24 ticks a beat to USB from the 10 kHz tick, at the own tempo; Start / Stop with the looper's play. In: the
 * clock source's ticks set the engine's tempo (a running average), Start / Continue / Stop drive the looper */
static volatile uint32_t clk_step;       /* 24 x BPM: the ticks' accumulator steps by it, 10,000 times a second */
static volatile uint8_t clk_run;         /* clock out on (and the tempo our own) */
static volatile uint8_t clk_rt;          /* 1: send Start (and the first tick at once), 2: Stop */
static uint32_t clk_acc;
static struct {
    uint32_t last, seen;                 /* the last tick (24 MHz), when (ms) */
    float avg;                           /* the ticks' average spacing, 24 MHz */
    uint8_t have, running;
} clk_in;

#define RT_PKT(st) (0x0Fu | (uint32_t)(st) << 8)   /* a real-time message as a USB-MIDI packet (CIN 0xF) */

void app_tick_fast(void)                 /* 10 kHz: the clock's ticks on time */
{
    uint8_t rt = clk_rt;
    if (rt) {
        clk_rt = 0;
        plat_midi_rt(RT_PKT(rt == 1 ? 0xFAu : 0xFCu));
        if (rt == 1)
            clk_acc = 600000u;           /* the first tick right after Start */
    }
    if (!clk_run)
        return;
    clk_acc += clk_step;
    if (clk_acc >= 600000u) {            /* 60 s x 10,000 / 24 ... in steps of 24 x BPM */
        clk_acc -= 600000u;
        plat_midi_rt(RT_PKT(0xF8u));
    }
}

/* --------------------------------------------------------------- settings --- */
/* the screen no darker than half: below, the backlight is dark for long gaps between its pulses (a quarter: 0.3 ms),
 * near where the FM-1's backlight driver latches (fm1-base plat_fm1.c: 0.5 ms; some units sooner) */
#define BL_MIN 8u

static void dev_defaults(fm1_setup_t *d)
{
    static const fm1_setup_t zero;
    *d = zero;
    d->transport = 1;
    d->backlight = 16;
    d->chord_led = 2;                    /* the chord keys bright, the roots dim: told apart in the dark */
    d->note_led = 3;
    d->glow = 3;
}

static int dev_valid(const fm1_setup_t *d)
{
    return d->in_ch <= 16 && d->in_port <= 2 && d->thru <= 1 && d->clk_src <= 3 && d->clk_out <= 1 &&
           d->transport <= 1 && d->backlight >= 4 && d->backlight <= 16 && d->chord_led <= 2 && d->note_led <= 3 &&
           d->glow >= 1 && d->glow <= 8 && d->in_keys <= 1;
}

static void settings_defaults(void)
{
    set.magic = SET_MAGIC;
    fl_defaults(&set.p);
    dev_defaults(&set.d);
}

/* the saves of 0.4 .. 0.5: 24 settings, 24 sounds of 32 bytes (26 used) */
typedef struct {
    uint32_t magic;
    uint8_t head[24];
    uint8_t sound[FL_NPRESETS][32];
} settings_2_t;

/* the saves of 0.1 .. 0.3: the same first 16 settings, 8 sounds of 20 bytes (17 used), then (0.3) click, channel */
typedef struct {
    uint32_t magic;
    uint8_t head[16];
    uint8_t sound[8][20];
    uint8_t click, midi_ch, rsv[6];
} settings_1_t;
_Static_assert(__builtin_offsetof(fl_params_t, click) == 16, "the first 16 settings as 0.1 .. 0.3 kept them");
_Static_assert(__builtin_offsetof(fl_params_t, scale) == 24, "the first 24 settings as 0.4 .. 0.5 kept them");
_Static_assert(__builtin_offsetof(fl_sound_t, lfo_shape) == 26 && sizeof(fl_sound_t) == 48, "a sound's layout");
_Static_assert(sizeof(settings_t) <= PLAT_STORE_MAX, "the settings fit the store");
#define SET1_SIZE_02 ((int)__builtin_offsetof(settings_1_t, click))   /* 0.1 / 0.2 end there */

static void settings_load(void)
{
    static union {
        settings_t s;
        settings_2_t t;
        settings_1_t o;
    } ld;
    int n = plat_store_load(OBJ_SETTINGS, &ld, sizeof ld), i;
    if (n == (int)sizeof(settings_t) && ld.s.magic == SET_MAGIC) {
        set = ld.s;
    } else if (n == (int)sizeof(settings_2_t) && ld.t.magic == SET_MAGIC_2) {
        settings_defaults();             /* 0.4 / 0.5: its settings and sounds, each sounding as it did */
        memcpy(&set.p, ld.t.head, 24);
        for (i = 0; i < FL_NPRESETS; i++) {
            memcpy(&set.p.sound[i], ld.t.sound[i], 26);
            fl_sound_upgrade(&set.p.sound[i]);
        }
    } else if ((n == (int)sizeof(settings_1_t) || n == SET1_SIZE_02) && ld.o.magic == SET_MAGIC_1) {
        settings_defaults();             /* an older save: its settings and its 8 sounds; the rest as new */
        memcpy(&set.p, ld.o.head, 16);
        for (i = 0; i < 8; i++) {
            memcpy(&set.p.sound[i], ld.o.sound[i], 17);
            fl_sound_upgrade(&set.p.sound[i]);
        }
        if (n == (int)sizeof(settings_1_t)) {
            set.p.click = ld.o.click;
            set.p.midi_ch = ld.o.midi_ch;
        }
    } else {
        n = -1;
    }
    if (n < 0 || !fl_params_valid(&set.p) || !dev_valid(&set.d))
        settings_defaults();
    fl_params = set.p;
}

static void panel_apply(void)            /* the screen's brightness and the dim lights, as set */
{
    if (set.d.backlight < BL_MIN)        /* (0.6.0 went down to a quarter) */
        set.d.backlight = BL_MIN;
    plat_backlight(set.d.backlight);
    plat_dim_ns(500u * set.d.glow);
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
    uint32_t home_t;                     /* when HOME went down */
    uint8_t home_down;                   /* HOME held and not acted on yet */
    uint32_t enc_t[NE];                  /* the last turn: fast turns step further */
    int8_t enc_dir[NE];                  /* its way, +1 / -1 */
    uint8_t page;                        /* the page on screen (PG_*): a page button enters it, again or HOME leaves */
    int32_t reset;                       /* SAVE's K4: 0..100, a sound back to the factory at 100 */
    uint8_t splash;                      /* the flower on screen, since splash_t0 */
    uint32_t splash_t0;
    uint32_t midi_drawn;                 /* the MIDI chord buttons, as last drawn */
    uint32_t mon_t, mon_n, mon_clk;      /* MIDI in: the last message's time and count, the last clock tick's */
    uint32_t mon_notes;                  /* MIDI in: the note-ons come in, any port or channel */
    uint8_t mon_port, mon_st, mon_d1, mon_d2, mon_why;   /* it; why: 0 played, 1 port, 2 channel, 3 not a note, 4 a chord button */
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
    if (set.p.key >= 0 && set.p.scale) {   /* a mode other than major: its name */
        text_cat(t, " ");
        text_cat(t, SCALE_AB[set.p.scale]);
    }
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
                                      B_FX, B_FX, B_FX, B_FX, B_ENV, B_LFO, B_LFO, B_EDIT, B_ARP, B_SEL,
                                      B_HOME, B_HOME, B_HOME, B_HOME};

/* each button's pages, a tap each, then back to PLAY */
static const uint8_t G_FX[] = {PG_FX, PG_CHO, PG_DLY, PG_REV, PG_BASS};
static const uint8_t G_ENV[] = {PG_ENV, PG_FENV};
static const uint8_t G_LFO[] = {PG_LFO, PG_LFO2, PG_LFO3};
static const uint8_t G_EDIT[] = {PG_EDIT, PG_OSC};
static const uint8_t G_ARP[] = {PG_ARP, PG_ARP2};
static const uint8_t G_SEQ[] = {PG_SEQ};
static const uint8_t G_SEL[] = {PG_KEY, PG_SCALE};
static const uint8_t G_GLO[] = {PG_GLO};
static const uint8_t G_HOME[] = {PG_MIDI, PG_CLOCK, PG_PANEL, PG_SYS};

static void page_cycle(const uint8_t *g, int n)
{
    int i;
    for (i = 0; i < n && g[i] != ui.page; i++)
        ;
    ui.page = (uint8_t)(i == n ? g[0] : i + 1 < n ? g[i + 1] : PG_MAIN);
    ui.reset = 0;
    ui.redraw = 1;
    app_say(PAGE_NAME[ui.page], "");
}
#define CYCLE(g) page_cycle(g, (int)sizeof g)

static void page_enter(int pg)           /* a page, or back to PLAY when it is already up */
{
    ui.page = (uint8_t)(ui.page == pg ? PG_MAIN : pg);
    ui.reset = 0;
    ui.redraw = 1;
    app_say(PAGE_NAME[ui.page], "");
}

static void home_tap(void)               /* on PLAY or a settings page: the next settings page; else PLAY */
{
    if (ui.page == PG_MAIN || PAGE_BTN[ui.page] == B_HOME)
        CYCLE(G_HOME);
    else
        page_enter(PG_MAIN);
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
    case PG_FENV: return k == 0 ? &s->f_attack : k == 1 ? &s->f_decay : k == 2 ? &s->f_sustain : &s->f_release;
    case PG_LFO2: return k == 2 ? &s->lfo_fade : 0;
    case PG_LFO3: return k == 0 ? &s->lfo_trem : k == 1 ? &s->lfo_pan : k == 2 ? &s->lfo_timbre : &s->drift;
    case PG_OSC: return k == 2 ? &s->sub : k == 3 ? &s->noise : 0;
    case PG_ARP2: return k == 1 ? &set.p.accent : k == 2 ? &set.p.humanize : 0;
    default: return 0;
    }
}

static const char *const BASS_NAME[3] = {"OFF", "ROOT", "PULSE"};

static void sgn_text(int32_t v, char *t)  /* +2, -1, 0 */
{
    t[0] = 0;
    if (v > 0)
        text_cat(t, "+");
    int_text(v, t + (v > 0));
}

static const char *wave_name(const fl_sound_t *s)
{
    return s->engine == FL_ENG_VA ? VA_W[s->wave % 3u] : s->engine == FL_ENG_FM ? FM_W[s->wave & 7u]
           : s->engine == FL_ENG_ORGAN ? ORG_W[s->wave & 1u] : "REED";
}

static int ext_tempo(void) { return fl_ext_bpm >= 20.0f; }   /* an outside clock sets the tempo now */

/* a knob's value as its dial shows it: 0..1 and a text */
static float knob_get(int pg, int k, char *t)
{
    uint8_t *v = knob_ref(pg, k);
    const fl_sound_t *sd = &set.p.sound[set.p.preset];
    t[0] = 0;
    if (v && !(pg == PG_CHO && k == 2) && !(pg == PG_LFO && k == 2 && sd->lfo_sync)) {   /* (the chorus's rate: in
                                                                                          * Hz; a synced LFO's) */
        if (pg == PG_ARP && !*v)
            text_cat(t, "AUTO");
        else if (((pg == PG_SEQ && k == 3) || pg == PG_LFO2 || pg == PG_LFO3 || pg == PG_OSC ||
                  (pg == PG_ARP2 && k == 2)) && !*v)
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
    case PG_LFO * 4 + 2:                 /* synced: its length */
        text_cat(t, FL_LFO_SYNC_NAME[sd->lfo_sync]);
        return (float)sd->lfo_sync / (float)(FL_NLFO_SYNC - 1);
    case PG_LFO2 * 4 + 0:
        text_cat(t, LFO_AB[sd->lfo_shape]);
        return (float)sd->lfo_shape / (float)(FL_NLFO - 1);
    case PG_LFO2 * 4 + 1:
        text_cat(t, FL_LFO_SYNC_NAME[sd->lfo_sync]);
        return (float)sd->lfo_sync / (float)(FL_NLFO_SYNC - 1);
    case PG_LFO2 * 4 + 3:
        text_cat(t, OFF_ON[sd->lfo_retrig & 1u]);
        return (float)sd->lfo_retrig;
    case PG_OSC * 4 + 0:
        text_cat(t, ENG_NAME[sd->engine & 3u]);
        return (float)sd->engine / 3.0f;
    case PG_OSC * 4 + 1:
        text_cat(t, wave_name(sd));
        return NWAVE[sd->engine & 3u] > 1 ? (float)sd->wave / (float)(NWAVE[sd->engine & 3u] - 1) : 0.0f;
    case PG_ARP2 * 4 + 0:
        int_text(set.p.arp_range, t);
        text_cat(t, " OCT");
        return (float)(set.p.arp_range - 1) / 3.0f;
    case PG_ARP2 * 4 + 3:
        text_cat(t, STRUM_NAME[set.p.strum_dir]);
        return (float)set.p.strum_dir / 2.0f;
    case PG_SCALE * 4 + 0:
        text_cat(t, SCALE_AB[set.p.scale]);
        return (float)set.p.scale / (float)(FL_NSCALE - 1);
    case PG_SCALE * 4 + 1:
        text_cat(t, OFF_ON[set.p.auto7]);
        return (float)set.p.auto7;
    case PG_SCALE * 4 + 2:
        sgn_text(set.p.bass_oct, t);
        return (float)(set.p.bass_oct + 1) / 2.0f;
    case PG_SCALE * 4 + 3:
    case PG_SYS * 4 + 0:
        sgn_text(set.p.transpose, t);
        return (float)(set.p.transpose + 12) / 24.0f;
    case PG_SYS * 4 + 1:
        sgn_text(set.p.tune, t);
        text_cat(t, "c");
        return (float)(set.p.tune + 50) / 100.0f;
    case PG_SYS * 4 + 3:
        int_text(ui.reset, t);
        text_cat(t, "%");
        return (float)ui.reset / 100.0f;
    case PG_MIDI * 4 + 0:
        if (set.d.in_ch)
            int_text(set.d.in_ch, t);
        else
            text_cat(t, "ANY");
        return (float)set.d.in_ch / 16.0f;
    case PG_MIDI * 4 + 1:
        text_cat(t, PORT_NAME[set.d.in_port]);
        return (float)set.d.in_port / 2.0f;
    case PG_MIDI * 4 + 2:
        text_cat(t, IN_KEYS[set.d.in_keys]);
        return (float)set.d.in_keys;
    case PG_MIDI * 4 + 3:
        if (set.p.midi_out)
            int_text(set.p.midi_ch + 1, t);
        else
            text_cat(t, "OFF");
        return set.p.midi_out ? (float)(set.p.midi_ch + 1) / 16.0f : 0.0f;
    case PG_SYS * 4 + 2:
        text_cat(t, OFF_ON[set.d.thru]);
        return (float)set.d.thru;
    case PG_CLOCK * 4 + 0:
        text_cat(t, SRC_NAME[set.d.clk_src]);
        return (float)set.d.clk_src / 3.0f;
    case PG_CLOCK * 4 + 1:
        text_cat(t, OFF_ON[set.d.clk_out]);
        return (float)set.d.clk_out;
    case PG_CLOCK * 4 + 2:
        text_cat(t, OFF_ON[set.d.transport]);
        return (float)set.d.transport;
    case PG_CLOCK * 4 + 3:
        int_text(ext_tempo() ? (int32_t)(fl_ext_bpm + 0.5f) : set.p.bpm, t);
        return ((ext_tempo() ? fl_ext_bpm : (float)set.p.bpm) - 40.0f) / 200.0f;
    case PG_PANEL * 4 + 0:
        int_text(set.d.backlight * 100 / 16, t);
        text_cat(t, "%");
        return (float)(set.d.backlight - BL_MIN) / (float)(16 - BL_MIN);
    case PG_PANEL * 4 + 1:
        text_cat(t, LED3[set.d.chord_led]);
        return (float)set.d.chord_led / 2.0f;
    case PG_PANEL * 4 + 2:
        text_cat(t, NOTE_LED[set.d.note_led]);
        return (float)set.d.note_led / 3.0f;
    case PG_PANEL * 4 + 3:
        int_text(set.d.glow, t);
        return (float)(set.d.glow - 1) / 7.0f;
    default:
        return -1.0f;                    /* no knob here */
    }
}

static void wave_turn(int32_t d);

static void knob_turn(int page, int k, int32_t d, int32_t det)
{
    char t[16];
    int32_t one = det > 0 ? 1 : -1;      /* a choice moves one at a time, however fast */
    uint8_t *v = knob_ref(page, k);
    fl_sound_t *sd = &set.p.sound[set.p.preset];
    if (v && !(page == PG_LFO && k == 2 && sd->lfo_sync)) {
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
    case PG_LFO * 4 + 2:                 /* synced: RATE picks the length */
    case PG_LFO2 * 4 + 1:
        sd->lfo_sync = (uint8_t)clamp(sd->lfo_sync + one, 0, FL_NLFO_SYNC - 1);
        app_say("SYNC", FL_LFO_SYNC_NAME[sd->lfo_sync]);
        touch_setting();
        return;
    case PG_LFO2 * 4 + 0:
        sd->lfo_shape = (uint8_t)clamp(sd->lfo_shape + one, 0, FL_NLFO - 1);
        app_say("SHAPE", FL_LFO_NAME[sd->lfo_shape]);
        touch_setting();
        return;
    case PG_LFO2 * 4 + 3:
        sd->lfo_retrig = d > 0;
        break;
    case PG_OSC * 4 + 0:
        sd->engine = (uint8_t)clamp(sd->engine + one, 0, FL_ENG_ORGAN);
        if (sd->wave >= NWAVE[sd->engine])
            sd->wave = 0;
        app_say("ENGINE", ENG_NAME[sd->engine]);
        touch_setting();
        return;
    case PG_OSC * 4 + 1:
        wave_turn(one);
        return;
    case PG_ARP2 * 4 + 0:
        set.p.arp_range = (uint8_t)clamp(set.p.arp_range + one, 1, 4);
        break;
    case PG_ARP2 * 4 + 3:
        set.p.strum_dir = (uint8_t)clamp(set.p.strum_dir + one, 0, 2);
        break;
    case PG_SCALE * 4 + 0:
        set.p.scale = (uint8_t)clamp(set.p.scale + one, 0, FL_NSCALE - 1);
        app_say("MODE", FL_SCALE_NAME[set.p.scale]);
        touch_setting();
        return;
    case PG_SCALE * 4 + 1:
        set.p.auto7 = d > 0;
        break;
    case PG_SCALE * 4 + 2:
        set.p.bass_oct = (int8_t)clamp(set.p.bass_oct + one, -1, 1);
        break;
    case PG_SCALE * 4 + 3:
    case PG_SYS * 4 + 0:
        set.p.transpose = (int8_t)clamp(set.p.transpose + one, -12, 12);
        break;
    case PG_SYS * 4 + 1:
        set.p.tune = (int8_t)clamp(set.p.tune + d, -50, 50);
        break;
    case PG_SYS * 4 + 3:                 /* turned all the way: everything as it came (SAVE keeps it) */
        ui.reset = clamp(ui.reset + det * 4, 0, 100);   /* 25 detents, however fast: never by accident */
        if (ui.reset >= 100) {
            settings_defaults();
            ui.reset = 0;
            touch_setting();
            panel_apply();
            fl_post(FL_EV_PANIC, 0, 0);
            app_say("RESET ALL", "SAVE TO KEEP");
        } else {
            ui.redraw = 1;
        }
        return;
    case PG_MIDI * 4 + 0:
        set.d.in_ch = (uint8_t)clamp(set.d.in_ch + one, 0, 16);
        break;
    case PG_MIDI * 4 + 1:
        set.d.in_port = (uint8_t)clamp(set.d.in_port + one, 0, 2);
        break;
    case PG_MIDI * 4 + 2:
        set.d.in_keys = d > 0;
        ui.midi_mods = 0;                /* (chord buttons held by MIDI: let go) */
        fl_post(FL_EV_PANIC, 0, 0);
        break;
    case PG_MIDI * 4 + 3: {              /* OFF, then the channels: the notes off on the old one first */
        int32_t c = clamp((set.p.midi_out ? set.p.midi_ch + 1 : 0) + one, 0, 16);
        fl_post(FL_EV_PANIC, 0, 0);
        set.p.midi_out = c > 0;
        if (c)
            set.p.midi_ch = (uint8_t)(c - 1);
        break;
    }
    case PG_SYS * 4 + 2:
        set.d.thru = d > 0;
        break;
    case PG_CLOCK * 4 + 0:
        set.d.clk_src = (uint8_t)clamp(set.d.clk_src + one, 0, 3);
        if (!set.d.clk_src) {            /* our own tempo again */
            fl_ext_bpm = 0.0f;
            clk_in.have = 0;
            clk_in.avg = 0.0f;
        }
        break;
    case PG_CLOCK * 4 + 1:
        set.d.clk_out = d > 0;
        break;
    case PG_CLOCK * 4 + 2:
        set.d.transport = d > 0;
        break;
    case PG_CLOCK * 4 + 3:
        set.p.bpm = (uint8_t)clamp(set.p.bpm + d, 40, 240);
        break;
    case PG_PANEL * 4 + 0:
        set.d.backlight = (uint8_t)clamp(set.d.backlight + one, BL_MIN, 16);
        panel_apply();
        break;
    case PG_PANEL * 4 + 1:
        set.d.chord_led = (uint8_t)clamp(set.d.chord_led + one, 0, 2);
        break;
    case PG_PANEL * 4 + 2:
        set.d.note_led = (uint8_t)clamp(set.d.note_led + one, 0, 3);
        break;
    case PG_PANEL * 4 + 3:
        set.d.glow = (uint8_t)clamp(set.d.glow + one, 1, 8);
        panel_apply();
        break;
    case PG_SAVE * 4 + 3:                /* turned all the way: the sound as it came */
        ui.reset = clamp(ui.reset + det * 4, 0, 100);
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

static void wave_turn(int32_t d)         /* the sound's wave / ratio / drawbars (EDIT + ALGO, OSC's K2) */
{
    fl_sound_t *s = &set.p.sound[set.p.preset];
    int n = NWAVE[s->engine & 3u];
    s->wave = (uint8_t)(((int)s->wave + d % n + n) % n);
    touch_setting();
    app_say("WAVE", wave_name(s));
}

static void clock_in(uint32_t st, int port)   /* a real-time message from the clock source */
{
    uint8_t src = set.d.clk_src;
    if (!src || (src == 1 && port == PORT_TRS) || (src == 2 && port != PORT_TRS))
        return;
    if (st == 0xF8u) {                   /* a tick: the tempo from their spacing (24 a beat) */
        uint32_t t = plat_midi_in_t24();
        if (clk_in.have) {
            float dt = (float)(t - clk_in.last);
            if (dt > 150000.0f && dt < 3000000.0f) {   /* 20 .. 400 BPM */
                clk_in.avg = clk_in.avg > 0.0f ? clk_in.avg + (dt - clk_in.avg) * 0.06f : dt;
                fl_ext_bpm = fm_clampf(60000000.0f / clk_in.avg, 20.0f, 300.0f);
            }
        }
        clk_in.last = t;
        clk_in.have = 1;
        clk_in.seen = plat_ms();
    } else if (set.d.transport && (st == 0xFAu || st == 0xFBu || st == 0xFCu)) {
        fl_post(st == 0xFAu ? FL_EV_SYNC_START : st == 0xFBu ? FL_EV_SYNC_CONT : FL_EV_SYNC_STOP, 0, 0);
        clk_in.running = st != 0xFCu;
    }
}

static void midi_in_poll(void)           /* MIDI in: F3..C4 the chord buttons, the rest roots; the clock */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = pkt >> 24, to;
        int on, off;
        if (st >= 0xF8u) {
            if (st == 0xF8u)
                ui.mon_clk = plat_ms();
            clock_in(st, port);
            continue;
        }
        ui.mon_port = (uint8_t)port;     /* for the MIDI page: what came in last, and what FLORA did with it */
        ui.mon_st = (uint8_t)st;
        ui.mon_d1 = (uint8_t)d1;
        ui.mon_d2 = (uint8_t)d2;
        ui.mon_t = plat_ms();
        ui.mon_n++;
        if ((st & 0xF0u) == 0x90u && d2)
            ui.mon_notes++;
        ui.mon_why = 0;
        if (set.d.in_port && (set.d.in_port == 2) != (port == PORT_TRS)) {
            ui.mon_why = 1;
            continue;                    /* not from the port chosen */
        }
        if (set.d.thru && st < 0xF0u && (to = TO_USB & ~plat_midi_in_from()) != 0)
            plat_midi_send(pkt, to);     /* the jack's (or Bluetooth's) on to the computer */
        if (set.d.in_ch && (st & 15u) != set.d.in_ch - 1u) {
            ui.mon_why = 2;
            continue;
        }
        on = (st & 0xF0u) == 0x90u && d2;
        off = (st & 0xF0u) == 0x80u || ((st & 0xF0u) == 0x90u && !d2);
        if (!on && !off) {
            ui.mon_why = 3;
            continue;
        }
        if (!set.d.in_keys && d1 >= KEY_NOTE0 && d1 < KEY_NOTE0 + MOD_KEYS) {
            uint32_t bit = 1u << (d1 - KEY_NOTE0);
            ui.mon_why = 4;              /* a chord button: alone, it plays nothing */
            ui.midi_mods = on ? ui.midi_mods | bit : ui.midi_mods & ~bit;
            fl_post(FL_EV_MODS, 0, (uint8_t)(ui.mods | ui.midi_mods));
        } else {
            fl_post(on ? FL_EV_ROOT_ON : FL_EV_ROOT_OFF, (uint8_t)d1, (uint8_t)(ui.mods | ui.midi_mods));
        }
    }
}

/* the clock: the tempo out, Start / Stop with the looper; an outside clock that stops: our own tempo again */
static void clock_poll(void)
{
    static uint8_t was_playing;
    uint8_t playing = fl_view.loop_state == 2;
    clk_step = 24u * set.p.bpm;
    clk_run = set.d.clk_out && !ext_tempo();
    if (playing != was_playing && clk_run && set.d.transport)
        clk_rt = playing ? 1u : 2u;
    was_playing = playing;
    if (clk_in.have && plat_ms() - clk_in.seen > 1000u) {
        clk_in.have = 0;
        clk_in.avg = 0.0f;
        fl_ext_bpm = 0.0f;
        ui.redraw = 1;
    }
}

/* the keys' lights: the chord keys and the roots each at their own level */
static uint32_t note_keys(void)
{
    static const uint16_t MAJOR = 0xAB5u;   /* 0 2 4 5 7 9 11 */
    uint32_t m = 0, k;
    int km = fl_key_major(set.p.key, set.p.scale);
    if (set.d.note_led == 3)
        return ((1u << NKEYS) - 1u) & ~MOD_MASK;
    for (k = MOD_KEYS; k < NKEYS; k++) {
        int pc = (KEY_NOTE0 + (int)k) % 12;
        if (set.d.note_led == 1 || km < 0 ? pc == 0 : (MAJOR >> ((pc - km + 12) % 12) & 1u))
            m |= 1u << k;
    }
    return set.d.note_led ? m : 0u;
}

static void button_press(uint32_t k)
{
    char t[8];
    switch (k) {
    case B_ARP:
        CYCLE(G_ARP);
        break;
    case B_SEQ:
        CYCLE(G_SEQ);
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
        CYCLE(G_SEL);
        break;
    case B_GLO:
        CYCLE(G_GLO);
        break;
    case B_HOME:                         /* acts on release; held a second, all notes off */
        ui.home_t = plat_ms();
        ui.home_down = 1;
        break;
    case B_FX:
        CYCLE(G_FX);
        break;
    case B_ENV:
        CYCLE(G_ENV);
        break;
    case B_LFO:
        CYCLE(G_LFO);
        break;
    case B_EDIT:
        CYCLE(G_EDIT);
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
    if (k == B_HOME && ui.home_down) {
        ui.home_down = 0;
        home_tap();
    }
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
    clock_poll();
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if ((btn & bit) && !(ui.btn & bit))
            button_press(k);
        else if (!(btn & bit) && (ui.btn & bit))
            button_release(k);
    }
    ui.btn = btn;
    if (ui.home_down && (btn >> B_HOME & 1u) && (int32_t)(now - ui.home_t) >= 1000) {   /* HOME held: all off */
        ui.home_down = 0;
        fl_post(FL_EV_PANIC, 0, 0);
        app_say("ALL", "NOTES OFF");
    }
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
        /* fast turns go further, only while they keep their way: a turn back is never multiplied */
        step = now - ui.enc_t[k] < 40u && (e > 0) == (ui.enc_dir[k] > 0) ? 4 : 1;
        ui.enc_t[k] = now;
        ui.enc_dir[k] = (int8_t)(e > 0 ? 1 : -1);
        switch (k) {
        case EN_SELECT:
            set.p.key = (int8_t)clamp(set.p.key + e, -1, 11);
            touch_setting();
            app_say("KEY", set.p.key < 0 ? "OFF" : KEY_NAME[set.p.key]);
            break;
        case EN_ALGO:
            if (pg == PG_EDIT || pg == PG_OSC) {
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
            knob_turn(pg, (int)(k - EN_K1), e * step, e);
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
        /* the chord keys and the roots told apart by their light (one colour: by how bright): by default the chord
         * keys at the half level, the roots dim; a key held, lit */
        uint32_t held = keys | ui.midi_mods;
        if (plat_backlight_level() != set.d.backlight)   /* the screen as set, always (a lost write, a start) */
            panel_apply();
        uint32_t dimk = note_keys() | (set.d.chord_led == 1 ? MOD_MASK : 0u);
        plat_lights(lit, held, 0, dimk & ~held, 1);
        plat_lights_mid(half, set.d.chord_led == 2 ? MOD_MASK & ~held : 0u);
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
                                       K_BLUE, K_GREEN, K_WHITE, K_ORANGE, K_GREEN, K_ORANGE, K_ORANGE,
                                       K_PURPLE, K_GREEN, K_YELLOW, K_WHITE, K_WHITE, K_WHITE, K_WHITE};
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
        int_text(ext_tempo() ? (int32_t)(fl_ext_bpm + 0.5f) : set.p.bpm, t);
        x = cv_text(x, 4, &FONT_XS, t, K_BLUE);
        x = cv_text(x + 3, 4, &FONT_XS, ext_tempo() ? "EXT" : "BPM", ext_tempo() ? K_YELLOW : G_TEXT);
        if (set.p.hold)
            x = cv_text(x + 8, 4, &FONT_XS, "HOLD", K_WHITE);
        if (ui.mon_n && now - ui.mon_t < 250u)   /* MIDI in: a green dot as it comes */
            x = cv_text(x + 8, 4, &FONT_XS, "MIDI", K_GREEN);
        if (fl_view.loop_state)          /* the loop: red while it records, green while it plays */
            disc(x + 12, 12, 4, fl_view.loop_state == 1 ? G_RED : fl_view.loop_state == 2 ? K_GREEN : G_LINE);
        if (x + 8 <= 236 - text_w(&FONT_XS, p))   /* the sound's name, where there is room */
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

/* ---- ENV: the envelope's shape, each stage in its knob's colour (FILTER ENV: the filter's) ---- */
static void draw_adsr(int a, int d, int su, int r, const char *title)
{
    int32_t base = 126, top = 22, x0 = 12;
    int32_t xa = x0 + 6 + a * 50 / 127, xd = xa + 6 + d * 50 / 127, xs = xd + 40;
    int32_t xr = xs + 6 + r * 50 / 127;
    int32_t ys = base - su * (base - top) / 127, x;
    cv_begin(240, 144, C_BLACK);
    cv_text(6, 0, &FONT_XS, title, G_TEXT);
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
}

static void draw_env(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    draw_adsr(s->attack, s->decay, s->sustain, s->release, "ENVELOPE");
    cv_blit(0, 24);
}

static void draw_fenv(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    draw_adsr(s->f_attack, s->f_decay, s->f_sustain, s->f_release, "FILTER ENVELOPE");
    if (s->engine != FL_ENG_VA)          /* only the VA engine has the filter */
        cv_text(234 - text_w(&FONT_XS, "VA ENGINE ONLY"), 0, &FONT_XS, "VA ENGINE ONLY", K_ORANGE);
    else {
        char t[16] = "ENV AMT ";
        int_text(s->env_amt, t + 8);
        cv_text(234 - text_w(&FONT_XS, t), 0, &FONT_XS, t, G_LINE);
    }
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

/* ---- LFO SHAPE: two cycles of its shape, fading in, synced or free; the LFO now at the right ---- */
static float ui_rand(int n)              /* a fixed random value per cycle, for S&H and SMOOTH's picture */
{
    uint32_t h = (uint32_t)n * 2654435761u;
    h ^= h >> 13;
    h *= 0x5BD1E995u;
    h ^= h >> 15;
    return (float)(h & 0xFFFFu) / 32768.0f - 1.0f;
}

static float shape_at(int sh, float t)   /* the shape at t cycles, -1..1 */
{
    int c = (int)fm_floorf(t);
    float ph = t - (float)c;
    switch (sh) {
    case FL_LFO_TRI: return ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph;
    case FL_LFO_SAW_UP: return 2.0f * ph - 1.0f;
    case FL_LFO_SAW_DOWN: return 1.0f - 2.0f * ph;
    case FL_LFO_SQUARE: return ph < 0.5f ? 1.0f : -1.0f;
    case FL_LFO_SH: return ui_rand(c);
    case FL_LFO_SMOOTH: {
        float a = ui_rand(c - 1), b = ui_rand(c);
        return a + (b - a) * ph * ph * (3.0f - 2.0f * ph);
    }
    default: return fm_sin_turns(ph);
    }
}

static void draw_lfo2(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    int32_t x, py = 0, cy = 74, amp = 40, fpx = s->lfo_fade ? 12 + s->lfo_fade * 150 / 127 : 0;
    int32_t lv = fl_view.lfo * amp / 127;
    char t[24];
    cv_begin(240, 144, C_BLACK);
    cv_text(6, 0, &FONT_L, FL_LFO_NAME[s->lfo_shape], K_BLUE);
    t[0] = 0;
    if (s->lfo_sync) {
        text_cat(t, "SYNC ");
        text_cat(t, FL_LFO_SYNC_NAME[s->lfo_sync]);
    } else {
        int32_t d = (int32_t)((0.1f + (float)s->lfo_rate * (8.0f / 127.0f)) * 10.0f + 0.5f);
        char f[8];
        int_text(d / 10, t);
        text_cat(t, ".");
        int_text(d % 10, f);
        text_cat(t, f);
        text_cat(t, " Hz FREE");
    }
    cv_text(234 - text_w(&FONT_XS, t), 12, &FONT_XS, t, K_GREEN);
    cv_rect(10, cy, 204, 1, G_LINE);
    for (x = 10; x <= 214; x++) {
        float fa = fpx && x - 10 < fpx ? (float)(x - 10) / (float)fpx : 1.0f;
        int32_t y = cy - (int32_t)((float)amp * fa * shape_at(s->lfo_shape, (float)(x - 10) / 102.0f));
        if (x > 10)
            line2(x - 1, py, x, y, K_BLUE);
        py = y;
        if (fpx && x - 10 <= fpx && (x & 3) == 0)   /* FADE: the ramp it grows along */
            cv_rect(x, cy - (int32_t)((float)amp * fa) - 2, 2, 2, K_WHITE);
    }
    if (s->lfo_retrig) {                 /* RETRIG: from the top at each chord */
        cv_rect(10, cy - amp - 6, 2, 2 * amp + 12, K_ORANGE);
        cv_text(16, cy + amp + 8, &FONT_XS, "RETRIG AT EACH CHORD", K_ORANGE);
    } else {
        cv_text(16, cy + amp + 8, &FONT_XS, "FREE RUNNING", G_LINE);
    }
    cv_rect(226, cy - amp, 6, 2 * amp, G_DIM);   /* the LFO now */
    if (lv >= 0)
        cv_rect(226, cy - lv, 6, lv + 1, G_TEXT);
    else
        cv_rect(226, cy, 6, -lv, G_TEXT);
    cv_blit(0, 24);
}

/* ---- LFO MOD: where else the LFO goes, each depth a track and the LFO moving on it ---- */
static void draw_lfo3(void)
{
    static const char *const TB[4] = {"DETUNE / WIDTH", "FM INDEX", "BARK", "DRAWBARS"};
    static const char *const WHAT[4] = {"LEVEL", "LEFT / RIGHT", "", "PITCH, EACH VOICE"};
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    const uint8_t dep[4] = {s->lfo_trem, s->lfo_pan, s->lfo_timbre, s->drift};
    float l = (float)fl_view.lfo / 127.0f;
    int k;
    cv_begin(240, 144, C_BLACK);
    for (k = 0; k < 4; k++) {
        int32_t y = 4 + k * 35, w = dep[k] * 136 / 127, x0 = 94;
        float m = k == 3 ? fm_sin_turns((float)(plat_ms() % 6000u) / 6000.0f) : l;   /* (drift: its own slow wave) */
        cv_text(6, y, &FONT_XS, KNOB_NAME[PG_LFO3][k], KCOL[k]);
        cv_text(6, y + 14, &FONT_XS, k == 2 ? TB[s->engine & 3u] : WHAT[k], G_LINE);
        cv_rect(x0, y + 12, 136, 2, G_DIM);
        if (k == 1)                      /* PAN: from the middle, both ways */
            x0 += (136 - w) / 2;
        cv_rect(x0, y + 11, w, 4, w ? G_LINE : G_DIM);
        if (w)
            disc(x0 + (int32_t)((float)w * (0.5f + 0.5f * m)), y + 13, 5, KCOL[k]);
    }
    cv_blit(0, 24);
}

/* ---- OSC: the engine and its wave, the sub under it, the noise over it ---- */
static void draw_osc(void)
{
    const fl_sound_t *s = &set.p.sound[set.p.preset];
    int32_t x, py = 0, cy = 70, amp = 30;
    cv_begin(240, 144, C_BLACK);
    cv_text(6, 0, &FONT_L, ENG_NAME[s->engine & 3u], K_BLUE);
    cv_text(234 - text_w(&FONT_L, wave_name(s)), 0, &FONT_L, wave_name(s), K_GREEN);
    cv_rect(10, cy, 204, 1, G_DIM);
    for (x = 10; x <= 214; x++) {        /* two cycles of the oscillator */
        float ph = (float)(x - 10) / 102.0f, f = ph - fm_floorf(ph), y;
        switch (s->engine & 3u) {
        case FL_ENG_VA:
            y = s->wave == 1 ? (f < 0.5f ? 0.8f : -0.8f)
                : s->wave == 2 ? 0.5f * (2.0f * f - 1.0f) + 0.4f * (f < 0.5f ? 1.0f : -1.0f) : 2.0f * f - 1.0f;
            break;
        case FL_ENG_FM: {
            static const float R[8] = {1.0f, 2.0f, 3.5f, 0.5f, 7.0f, 1.4142f, 3.0f, 14.0f};
            y = fm_sin_turns(f + (float)s->detune * (0.25f / 127.0f) * fm_sin_turns(R[s->wave & 7u] * ph));
            break;
        }
        case FL_ENG_REED: {
            float d = 1.0f + (float)s->detune * (4.0f / 127.0f), v = fm_sin_turns(f) * d;
            y = v / (1.0f + (v < 0.0f ? -v : v)) * 1.2f;
            break;
        }
        default:
            y = 0.45f * fm_sin_turns(f) + 0.3f * fm_sin_turns(2.0f * f) + 0.2f * fm_sin_turns(3.0f * f) +
                0.15f * fm_sin_turns(4.0f * f) + (s->wave & 1u ? 0.12f * fm_sin_turns(8.0f * f) : 0.0f);
            break;
        }
        y = (float)cy - (float)amp * y;
        if (x > 10)
            line2(x - 1, py, x, (int32_t)y, K_GREEN);
        py = (int32_t)y;
        if (s->noise && (x & 1) == 0)    /* NOISE: dust around it */
            cv_pset(x, (int32_t)y + (int32_t)(ui_rand(x * 7 + (int)(plat_ms() / 50u)) * (float)s->noise * 0.25f),
                    K_ORANGE);
    }
    if (s->sub) {                        /* SUB: a square an octave down, as tall as it is loud */
        int32_t h = 2 + s->sub * 12 / 127, yb = 124;
        for (x = 10; x < 214; x += 102) {
            cv_rect(x, yb - h, 51, 2, K_WHITE);
            cv_rect(x + 51, yb + h, 51, 2, K_WHITE);
            cv_rect(x + 50, yb - h, 2, 2 * h + 2, K_WHITE);
            if (x + 102 < 214)
                cv_rect(x + 101, yb - h, 2, 2 * h + 2, K_WHITE);
        }
    } else {
        cv_text(10, 116, &FONT_XS, "SUB OFF", G_LINE);
    }
    cv_blit(0, 24);
}

/* ---- ARP 2: the notes the arp runs over (RANGE), the accents, the humanizing, the strum's way ---- */
static void draw_arp2(void)
{
    static const char *const SD[3] = {"STRUM: LOW TO HIGH", "STRUM: HIGH TO LOW", "STRUM: UP, THEN DOWN"};
    int32_t n = 3 * set.p.arp_range, i, w = 204 / n, o;
    char t[16];
    cv_begin(240, 144, C_BLACK);
    int_text(set.p.arp_range, t);
    text_cat(t, set.p.arp_range > 1 ? " OCTAVES" : " OCTAVE");
    cv_text(6, 0, &FONT_XS, t, K_BLUE);
    for (o = 1; o < set.p.arp_range; o++)   /* the octaves */
        cv_rect(10 + o * 3 * w - 1, 22, 1, 92, K_BLUE);
    for (i = 0; i < n; i++) {
        float acc = (float)set.p.accent * (0.2f / 127.0f), vel = 0.78f + ((i & 3) ? -acc : acc);
        int32_t y = 104 - i * 80 / n, h;
        vel += ui_rand(i + 17) * (float)set.p.humanize * (0.25f / 127.0f);
        h = 3 + (int32_t)(fm_clampf(vel, 0.05f, 1.0f) * 14.0f);
        cv_rect(10 + i * w + 1, y - h / 2, w - 3, h, (i & 3) ? G_TEXT : K_GREEN);
        if (set.p.humanize)
            cv_rect(10 + i * w + 1, y + h / 2 + 2, w - 3, 1, K_WHITE);
    }
    cv_text(6, 124, &FONT_XS, SD[set.p.strum_dir], K_ORANGE);
    cv_blit(0, 24);
}

/* ---- SCALE: the key's mode on an octave of keys; AUTO 7TH, the bass's octave, TRANSPOSE ---- */
static void draw_scale(void)
{
    static const uint8_t WPC[7] = {0, 2, 4, 5, 7, 9, 11}, BPC[5] = {1, 3, 6, 8, 10}, BX[5] = {0, 1, 3, 4, 5};
    static const uint16_t MAJOR = 0xAB5u;
    int km = fl_key_major(set.p.key, set.p.scale), i;
    char t[32];
    cv_begin(240, 144, C_BLACK);
    t[0] = 0;
    if (set.p.key < 0) {
        cv_text(6, 0, &FONT_L, "KEY OFF", G_TEXT);
        cv_text(6, 34, &FONT_XS, "SELECT SETS THE KEY; MODE ITS SCALE", G_LINE);
    } else {
        text_cat(t, KEY_NAME[set.p.key]);
        text_cat(t, " ");
        text_cat(t, FL_SCALE_NAME[set.p.scale]);
        cv_text(6, 0, &FONT_L, t, K_BLUE);
    }
    for (i = 0; i < 7; i++) {            /* an octave: the scale's notes lit, its tonic yellow */
        int pc = WPC[i], in = km >= 0 && (MAJOR >> ((pc - km + 12) % 12) & 1u);
        cv_rect(30 + i * 26, 50, 24, 56, set.p.key == pc ? K_YELLOW : in ? K_BLUE : G_LINE);
    }
    for (i = 0; i < 5; i++) {
        int pc = BPC[i], in = km >= 0 && (MAJOR >> ((pc - km + 12) % 12) & 1u);
        cv_rect(30 + BX[i] * 26 + 16, 48, 18, 34, C_BLACK);
        cv_rect(30 + BX[i] * 26 + 18, 50, 14, 30, set.p.key == pc ? K_YELLOW : in ? RGB(40, 90, 190) : G_DIM);
    }
    cv_text(6, 116, &FONT_XS, set.p.auto7 ? "7THS" : "TRIADS", set.p.auto7 ? K_GREEN : G_LINE);
    t[0] = 0;
    text_cat(t, "BASS ");
    sgn_text(set.p.bass_oct, t + 5);
    cv_text(84, 116, &FONT_XS, t, K_WHITE);
    t[0] = 0;
    text_cat(t, "TRANSP ");
    sgn_text(set.p.transpose, t + 7);
    cv_text(234 - text_w(&FONT_XS, t), 116, &FONT_XS, t, set.p.transpose ? K_ORANGE : G_LINE);
    cv_blit(0, 24);
}

/* ---- MIDI in, as it comes: where from, what, and what FLORA did with it (a cable, a channel, a port) ---- */
static void draw_midi_monitor(int32_t y)
{
    static const char *const WHY[5] = {"PLAYED", "OTHER PORT: SEE IN PORT", "OTHER CHANNEL: SEE IN CH",
                                       "NOT A NOTE", "CHORD BUTTON (F3-C4): SEE IN KEYS"};
    static const char *const PN[3] = {"USB", "BLUETOOTH", "JACK"};
    uint32_t now = plat_ms();
    char t[40], n[8];
    cv_text(8, y, &FONT_XS, "MIDI IN", G_TEXT);
    if (ui.mon_clk && now - ui.mon_clk < 1000u)
        cv_text(232 - text_w(&FONT_XS, "CLOCK"), y, &FONT_XS, "CLOCK", K_YELLOW);
    if (!ui.mon_n) {
        cv_text(70, y, &FONT_XS, "NOTHING YET", G_LINE);
        cv_text(8, y + 18, &FONT_XS, "JACK: TRY A TYPE A OR TYPE B CABLE", G_LINE);
        return;
    }
    disc(62, y + 8, 4, now - ui.mon_t < 250u ? K_GREEN : G_LINE);   /* lit as it comes */
    t[0] = 0;
    text_cat(t, PN[ui.mon_port < 3 ? ui.mon_port : 0]);
    text_cat(t, "  CH ");
    int_text((ui.mon_st & 15u) + 1, n);
    text_cat(t, n);
    text_cat(t, "  ");
    if ((ui.mon_st & 0xF0u) == 0x90u || (ui.mon_st & 0xF0u) == 0x80u) {
        note_text(ui.mon_d1, n);
        text_cat(t, n);
        text_cat(t, (ui.mon_st & 0xF0u) == 0x90u && ui.mon_d2 ? " ON " : " OFF ");
        int_text(ui.mon_d1, n);          /* the number too: DAWs name 60 C3 or C4 */
        text_cat(t, n);
    } else {
        text_cat(t, (ui.mon_st & 0xF0u) == 0xB0u ? "CC " : (ui.mon_st & 0xF0u) == 0xE0u ? "BEND" : "MSG ");
        if ((ui.mon_st & 0xF0u) == 0xB0u) {
            int_text(ui.mon_d1, n);
            text_cat(t, n);
        }
    }
    cv_text(72, y, &FONT_XS, t, K_WHITE);
    if (ui.mon_why == 3) {               /* a bend, a CC: and the notes, did any come? */
        t[0] = 0;
        text_cat(t, "NOT A NOTE.  NOTES SO FAR: ");
        int_text((int)(ui.mon_notes > 9999u ? 9999u : ui.mon_notes), n);
        text_cat(t, n);
        cv_text(8, y + 18, &FONT_XS, t, K_ORANGE);
    } else
        cv_text(8, y + 18, &FONT_XS, WHY[ui.mon_why < 5u ? ui.mon_why : 0u], ui.mon_why ? K_ORANGE : K_GREEN);
}

/* ---- the FM-1's settings (HOME): four rows, a name and its value, in the knobs' colours ---- */
static void draw_setup(void)
{
    int k, pi = ui.page - PG_MIDI;
    char t[16];
    cv_begin(240, 144, C_BLACK);
    for (k = 0; k < 4; k++) {
        int32_t y = k * 36;
        float v = knob_get(ui.page, k, t);
        const char *name = ROW_NAME[pi][k];
        if (ui.page == PG_CLOCK && k == 3 && ext_tempo())
            name = "TEMPO  FROM CLOCK IN";
        if (ui.page == PG_MIDI) {        /* MIDI: smaller rows, the monitor under them */
            y = k * 26;
            cv_text(8, y + 4, &FONT_XS, name, KCOL[k]);
            cv_text(232 - text_w(&FONT_B, t), y + 4, &FONT_B, t, K_WHITE);
            cv_rect(0, y + 25, 240, 1, G_DIM);
            continue;
        }
        cv_text(8, y + 10, &FONT_XS, name, KCOL[k]);
        cv_text(232 - text_w(&FONT_L, t), y + 1, &FONT_L, t, v < 0.0f ? G_TEXT : K_WHITE);
        if (v >= 0.0f) {
            cv_rect(8, y + 28, 60, 2, G_DIM);
            cv_rect(8, y + 28, (int32_t)(fm_clampf(v, 0.0f, 1.0f) * 60.0f), 2, KCOL[k]);
        }
        if (k < 3)
            cv_rect(0, y + 35, 240, 1, G_DIM);
    }
    if (ui.page == PG_MIDI)
        draw_midi_monitor(106);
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
    case PG_FENV: draw_fenv(); break;
    case PG_LFO2: draw_lfo2(); break;
    case PG_LFO3: draw_lfo3(); break;
    case PG_OSC: draw_osc(); break;
    case PG_ARP2: draw_arp2(); break;
    case PG_SCALE: draw_scale(); break;
    case PG_MIDI:
    case PG_CLOCK:
    case PG_PANEL:
    case PG_SYS: draw_setup(); break;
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
    panel_apply();                       /* the screen's brightness as saved (the platform keeps none) */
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
        const uint8_t *b = (const uint8_t *)&set;
        uint32_t i;
        sig = 0;
        for (i = 0; i < sizeof set; i++)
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
    {                                    /* MIDI in: the bar's dot, the MIDI page's monitor */
        static uint32_t mon_seen, clk_lit;
        uint8_t dot = ui.mon_n && now - ui.mon_t < 250u;
        uint8_t clk = ui.mon_clk && now - ui.mon_clk < 1000u;
        static uint8_t dot_was;
        if (ui.mon_n != mon_seen || dot != dot_was || clk != clk_lit) {
            mon_seen = ui.mon_n;
            dot_was = dot;
            clk_lit = clk;
            if (ui.page == PG_MIDI)
                ui.redraw = 1;
            else if (!ui.redraw && !ui.msg_until)
                draw_bar();
        }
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
                                              ui.page == PG_LFO2 || ui.page == PG_LFO3 || ui.page == PG_OSC ||
                                              (ui.page == PG_CLOCK && ext_tempo()) ||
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
                                          * 7 KEY, 8 GLOBAL, 9 SAVE, 10 CHORUS, 11 DELAY, 12 REVERB, 13 BASS,
                                          * 14 FILTER ENV, 15 LFO SHAPE, 16 LFO MOD, 17 OSC, 18 ARP 2, 19 SCALE,
                                          * 20 MIDI, 21 CLOCK, 22 PANEL, 23 SYSTEM */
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
    else if (!strcmp(what, "lfoshape"))
        *got = set.p.sound[set.p.preset].lfo_shape;
    else if (!strcmp(what, "lfosync"))
        *got = set.p.sound[set.p.preset].lfo_sync;
    else if (!strcmp(what, "engine"))
        *got = set.p.sound[set.p.preset].engine;
    else if (!strcmp(what, "scale"))
        *got = set.p.scale;
    else if (!strcmp(what, "transpose"))
        *got = set.p.transpose;
    else if (!strcmp(what, "inch"))
        *got = set.d.in_ch;
    else if (!strcmp(what, "clksrc"))
        *got = set.d.clk_src;
    else if (!strcmp(what, "chordled"))
        *got = set.d.chord_led;
    else if (!strcmp(what, "screen"))   /* the screen's brightness as set, 4..16 */
        *got = set.d.backlight;
    else if (!strcmp(what, "extbpm"))
        *got = (int)(fl_ext_bpm + 0.5f);
    else
        return 0;
    return 1;
}
#endif
