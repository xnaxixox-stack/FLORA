/* SPDX-License-Identifier: MPL-2.0 */
/* FLORA's engine: see flora_engine.h. Built as its own unit at -O2 (fm1.toml o2). */
#include "flora_engine.h"
/* no C library headers on the FM-1 for a unit apart: the two the platform links, declared here */
void *memset(void *d, int c, __SIZE_TYPE__ n);
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n);

#ifndef FL_POOL                            /* big buffers: the FM-1's RAM pool (fm1-base: section .pool) */
#if defined(FLORA_TEST)
#define FL_POOL
#else
#define FL_POOL __attribute__((section(".pool")))
#endif
#endif

#define SRF 44100.0f
#define SUB 32u                            /* frames between control updates (0.7 ms) */

/* ------------------------------------------------------------------ math --- */
typedef union { float f; uint32_t u; int32_t i; } fbits_t;

static inline float fl_floorf(float x)
{
    int32_t i = (int32_t)x;
    return (float)(x < (float)i ? i - 1 : i);
}
static inline float fl_absf(float x) { return x < 0.0f ? -x : x; }
static inline float fl_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static float fl_exp2(float x)               /* 2^x, about 1e-5 relative */
{
    fbits_t b;
    float fi, f;
    if (x < -126.0f)
        return 0.0f;
    if (x > 126.0f)
        x = 126.0f;
    fi = fl_floorf(x);
    f = x - fi;
    b.f = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    b.i += (int32_t)fi << 23;
    return b.f;
}

static inline float fl_sin2pi(float ph)    /* sin(2 pi ph), any ph; about 0.1 % */
{
    float t = ph - fl_floorf(ph);          /* 0..1 */
    float y;
    t = 2.0f * t - 1.0f;                   /* -1..1: sin(2 pi ph) = -sin(pi t) */
    y = 4.0f * t * (1.0f - fl_absf(t));
    y = 0.225f * (y * fl_absf(y) - y) + y;
    return -y;
}

static float fl_tan(float x)               /* Pade, 0 .. ~1.5 */
{
    float x2 = x * x;
    return x * (135135.0f - 17325.0f * x2 + 378.0f * x2 * x2) /
           (135135.0f - 62370.0f * x2 + 3150.0f * x2 * x2 - 28.0f * x2 * x2 * x2);
}

static inline float fl_sat(float x)        /* soft clip, ~tanh */
{
    if (x > 3.0f)
        return 1.0f;
    if (x < -3.0f)
        return -1.0f;
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

static inline float polyblep(float t, float dt)
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

static uint32_t rng = 0x1234567u;
static inline uint32_t fl_rand(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

static float note_hz(float note) { return 440.0f * fl_exp2((note - 69.0f) * (1.0f / 12.0f)); }
static float time_of(uint8_t p, float lo, float octaves)   /* 0..127 to seconds, lo * 2^(p/127 * octaves) */
{
    return lo * fl_exp2((float)p * (1.0f / 127.0f) * octaves);
}
static float coef_of(float seconds)        /* one-pole coefficient reaching ~1/e^... in `seconds` (to -60 dB / 7) */
{
    float n = seconds * SRF;
    if (n < 1.0f)
        n = 1.0f;
    return fl_exp2(-6.9f / n);             /* -60 dB over `seconds` */
}

/* --------------------------------------------------------------- presets --- */
const char *const FL_PRESET_NAME[FL_NPRESETS] = {
    "DREAM PAD", "E.PIANO", "REED KEYS", "POLY SYNTH", "GLASS", "ORGAN", "STRINGS", "PLUCK",
    "SUNSET PAD", "TAPE KEYS", "LOFI PIANO", "WURLY", "STRING MACH", "BRASS", "CHOIR", "BELLS",
    "MARIMBA", "GOSPEL", "CHURCH", "DUB STAB", "REVERSO", "SHIMMER", "JET PAD", "CHIPTUNE"};
const char *const FL_PERF_NAME[FL_NPERF] = {"CHORD", "STRUM", "ARP UP", "ARP DOWN", "ARP U/D", "ARP RND",
                                            "PATTERN"};
const char *const FL_VOICING_NAME[FL_NVOICING] = {"CLOSE", "OPEN", "DROP 2", "SPREAD"};
const char *const FL_LOOP_LEN_NAME[5] = {"FREE", "1 BAR", "2 BARS", "4 BARS", "8 BARS"};
const char *const FL_CHO_NAME[FL_NCHO] = {"CLASSIC", "ENSEMBLE", "FLANGER", "ROTARY"};
const char *const FL_DLY_NAME[FL_NDLY] = {"PING-PONG", "TAPE", "LOFI", "HIFI", "REVERSE"};
const char *const FL_DLY_TIME_NAME[FL_NDLY_TIME] = {"1/16", "1/8T", "1/8", "1/8.", "1/4T", "1/4", "1/4.", "1/2"};
const float FL_DLY_TIME_BEATS[FL_NDLY_TIME] = {0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 2.0f / 3.0f, 1.0f, 1.5f, 2.0f};
const char *const FL_REV_NAME[FL_NREV] = {"HALL", "ROOM", "PLATE", "CLOUD", "SHIMMER"};
const char *const FL_BASS_NAME[FL_NBASS] = {"ROUND", "SUB", "SAW", "SQUARE", "FM", "PLUCK"};
const char *const FL_LFO_NAME[FL_NLFO] = {"SINE", "TRIANGLE", "SAW UP", "SAW DOWN", "SQUARE", "S&H", "SMOOTH"};
const char *const FL_LFO_SYNC_NAME[FL_NLFO_SYNC] = {"FREE", "4 BARS", "2 BARS", "1 BAR", "1/2", "1/4", "1/4T", "1/8",
                                                    "1/8T", "1/16"};
static const float LFO_SYNC_BEATS[FL_NLFO_SYNC] = {0.0f, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 2.0f / 3.0f, 0.5f,
                                                   1.0f / 3.0f, 0.25f};
const char *const FL_SCALE_NAME[FL_NSCALE] = {"MAJOR", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYDIAN", "MINOR",
                                              "LOCRIAN"};
const uint8_t FL_SCALE_ROOT[FL_NSCALE] = {0, 2, 4, 5, 7, 9, 11};

int fl_key_major(int key, int scale)
{
    if (key < 0)
        return -1;
    return (key - FL_SCALE_ROOT[scale < FL_NSCALE ? scale : 0] + 12) % 12;
}

/* a sound: the voice (engine .. level), then the chorus, the delay and the reverb (type and two settings each) */
#define SND(...) SND_(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, __VA_ARGS__)   /* (FX_0 spread into its nine first) */
/* with 0.6's more first: the LFO's shape, sync, fade, retrigger, tremolo, pan, timbre, drift; the filter envelope's
 * attack and sustain (its decay and release are the sound's); sub, noise */
#define SNDX(...) SND_(__VA_ARGS__)
#define SND_(sh, sy, fa, tg, tr, pn, tb, dr, fA, fS, sb, no, en, wa, de, cu, re, ea, A, D, S, R, vi, lf, ra, ch, dl, \
             rv, lv, ct, cr, cd, dt, dm, df, rt, rz, rn) \
    {en, wa, de, cu, re, ea, A, D, S, R, vi, lf, ra, ch, dl, rv, lv, ct, cr, cd, dt, dm, df, rt, rz, rn, \
     sh, sy, fa, tg, tr, pn, tb, dr, fA, D, fS, R, sb, no, {0}}
#define FX_0 FL_CHO_CLASSIC, 63, 64, FL_DLY_PINGPONG, 3, 56, FL_REV_HALL, 64, 64   /* as 0.3 */
const fl_sound_t FL_FACTORY[FL_NPRESETS] = {
    /*  engine        wave det cut res env  A    D    S    R   vib lfo rate cho dly rev lvl  effects */
    SNDX(FL_LFO_SINE, 0, 50, 0, 0, 20, 0, 18, 0, 0, 0, 0, FL_ENG_VA,    0,  40, 62, 20, 30, 70,  90, 110, 88, 10, 18, 30, 90, 30, 90, 92, FX_0),      /* DREAM PAD */
    SND(FL_ENG_FM,    0,  70,  0,  0, 60,  0,  96,  40, 60,  0, 30, 50, 50, 10, 45, 100, FX_0),     /* E.PIANO */
    SND(FL_ENG_REED,  0,  70,  0,  0,  0,  0,  92,  60, 50,  0, 40, 64, 40,  0, 40, 100, FX_0),     /* REED KEYS */
    SNDX(FL_LFO_SINE, 0, 0, 0, 0, 0, 0, 10, 0, 0, 20, 0, FL_ENG_VA,    2,  22, 52, 40, 70,  4,  70,  70, 50,  8,  0, 40, 40, 30, 40, 88, FX_0),      /* POLY SYNTH */
    SND(FL_ENG_FM,    2,  50,  0,  0, 50,  0, 100,  20, 80,  0,  0, 40, 60, 40, 80, 84,
        FL_CHO_CLASSIC, 63, 64, FL_DLY_PINGPONG, 3, 56, FL_REV_SHIMMER, 70, 80),                      /* GLASS */
    SND(FL_ENG_ORGAN, 0,   0,  0,  0,  0,  2,  40, 127, 20,  6, 30, 70, 70,  0, 40, 80,
        FL_CHO_ROTARY, 105, 64, FL_DLY_PINGPONG, 3, 56, FL_REV_HALL, 64, 64),                       /* ORGAN */
    SNDX(FL_LFO_SINE, 0, 40, 0, 0, 0, 0, 14, 0, 0, 0, 0, FL_ENG_VA,    0,  55, 70, 10, 10, 84,  80, 120, 90, 12,  8, 36, 100, 0, 80, 84,
        FL_CHO_ENSEMBLE, 50, 70, FL_DLY_PINGPONG, 3, 56, FL_REV_HALL, 64, 64),                      /* STRINGS */
    SND(FL_ENG_VA,    1,  18, 36, 64, 96,  0,  50,   0, 50,  0,  0, 40, 30, 60, 50, 96, FX_0),      /* PLUCK */
    SNDX(FL_LFO_SMOOTH, 0, 30, 0, 0, 30, 0, 20, 0, 0, 0, 0, FL_ENG_VA,    0,  60, 55, 15, 20, 90,  90, 115, 100, 8, 30, 20, 80, 40, 100, 86,
        FL_CHO_ENSEMBLE, 40, 70, FL_DLY_TAPE, 5, 64, FL_REV_CLOUD, 80, 50),                         /* SUNSET PAD */
    SND(FL_ENG_FM,    0,  55,  0,  0, 50,  0,  90,  30, 55, 14,  0, 24, 40, 35, 40, 100,
        FL_CHO_CLASSIC, 50, 60, FL_DLY_TAPE, 3, 50, FL_REV_ROOM, 60, 50),                           /* TAPE KEYS */
    SND(FL_ENG_FM,    3,  45,  0,  0, 40,  0,  85,  20, 50, 10,  0, 16, 20, 45, 35, 100,
        FL_CHO_CLASSIC, 63, 64, FL_DLY_LOFI, 4, 50, FL_REV_ROOM, 50, 30),                           /* LOFI PIANO */
    SNDX(FL_LFO_SINE, 0, 0, 0, 0, 40, 0, 0, 0, 0, 0, 0, FL_ENG_REED,  0,  95,  0,  0, 10,  0,  85,  70, 45,  0, 55, 72,  0, 20, 30, 100,
        FL_CHO_CLASSIC, 63, 64, FL_DLY_HIFI, 3, 40, FL_REV_ROOM, 50, 64),                           /* WURLY */
    SNDX(FL_LFO_SINE, 0, 0, 0, 0, 25, 0, 10, 0, 0, 0, 0, FL_ENG_VA,    0,  72, 78,  5,  5, 70,  80, 120, 85,  6,  0, 36, 110, 0, 60, 84,
        FL_CHO_ENSEMBLE, 50, 80, FL_DLY_PINGPONG, 3, 56, FL_REV_HALL, 70, 60),                      /* STRING MACH */
    SNDX(FL_LFO_SINE, 0, 40, 0, 0, 0, 0, 8, 30, 40, 0, 0, FL_ENG_VA,    0,  30, 48, 20, 80, 20,  70,  90, 40,  6,  0, 40, 30, 10, 40, 88, FX_0),      /* BRASS */
    SNDX(FL_LFO_SINE, 0, 40, 0, 0, 0, 0, 12, 0, 0, 0, 6, FL_ENG_VA,    1,  40, 60, 10, 10, 60,  80, 110, 90, 18, 10, 40, 60, 20, 80, 86,
        FL_CHO_ENSEMBLE, 40, 70, FL_DLY_HIFI, 5, 40, FL_REV_PLATE, 80, 70),                         /* CHOIR */
    SND(FL_ENG_FM,    2,  60,  0,  0, 70,  0, 105,   0, 100, 0,  0, 40, 30, 50, 80, 84,
        FL_CHO_CLASSIC, 63, 64, FL_DLY_HIFI, 6, 60, FL_REV_SHIMMER, 80, 80),                        /* BELLS */
    SND(FL_ENG_FM,    6,  40,  0,  0, 20,  0,  60,   0, 40,  0,  0, 40,  0, 10, 30, 100,
        FL_CHO_CLASSIC, 63, 64, FL_DLY_PINGPONG, 3, 40, FL_REV_ROOM, 40, 64),                       /* MARIMBA */
    SND(FL_ENG_ORGAN, 1,   0,  0,  0,  0,  2,  40, 127, 25,  4, 25, 70, 90,  0, 50, 80,
        FL_CHO_ROTARY, 110, 70, FL_DLY_PINGPONG, 3, 56, FL_REV_HALL, 50, 60),                       /* GOSPEL */
    SND(FL_ENG_ORGAN, 0,   0,  0,  0,  0, 30,  40, 127, 70,  0,  0, 40,  0,  0, 110, 78,
        FL_CHO_CLASSIC, 63, 64, FL_DLY_PINGPONG, 3, 56, FL_REV_CLOUD, 90, 40),                      /* CHURCH */
    SNDX(FL_LFO_SINE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 50, 0, FL_ENG_VA,    0,  25, 40, 90, 100, 0,  40,  20, 30,  0,  0, 40,  0, 70, 30, 92,
        FL_CHO_CLASSIC, 63, 64, FL_DLY_TAPE, 5, 95, FL_REV_ROOM, 50, 50),                           /* DUB STAB */
    SND(FL_ENG_VA,    2,  45, 66, 10, 20, 80,  80, 110, 80,  6, 10, 30, 30, 90, 70, 86,
        FL_CHO_CLASSIC, 63, 64, FL_DLY_REVERSE, 7, 50, FL_REV_HALL, 70, 64),                        /* REVERSO */
    SND(FL_ENG_VA,    0,  50, 70, 10, 10, 100, 90, 120, 110, 6, 20, 20, 50, 30, 120, 84,
        FL_CHO_ENSEMBLE, 40, 60, FL_DLY_PINGPONG, 5, 50, FL_REV_SHIMMER, 90, 80),                   /* SHIMMER */
    SNDX(FL_LFO_TRI, 3, 0, 1, 0, 0, 40, 6, 0, 0, 0, 0, FL_ENG_VA,    2,  30, 72, 30, 20, 70,  90, 110, 90,  4,  0, 30, 100, 20, 60, 86,
        FL_CHO_FLANGER, 30, 90, FL_DLY_PINGPONG, 3, 56, FL_REV_HALL, 64, 64),                       /* JET PAD */
    SNDX(FL_LFO_TRI, 4, 0, 1, 0, 0, 50, 0, 0, 0, 0, 0, FL_ENG_VA,    1,   0, 127, 0,  0,  0,  60,  60, 20,  0,  0, 40,  0, 50, 20, 90,
        FL_CHO_CLASSIC, 63, 64, FL_DLY_LOFI, 2, 50, FL_REV_ROOM, 30, 64),                           /* CHIPTUNE */
};

fl_params_t fl_params;

void fl_defaults(fl_params_t *p)
{
    memset(p, 0, sizeof *p);
    p->preset = 0;
    p->perf = FL_PERF_CHORD;
    p->rate = 40;
    p->voicing = FL_VOICING_CLOSE;
    p->octave = 0;
    p->key = -1;
    p->bpm = 96;
    p->hold = 0;
    p->bass = 1;
    p->bass_level = 90;
    p->tone = 0;
    p->space = 64;
    p->midi_out = 1;
    p->bass_type = FL_BASS_ROUND;
    p->bass_tone = 64;
    p->arp_range = 2;
    p->accent = 64;
    memcpy(p->sound, FL_FACTORY, sizeof FL_FACTORY);
}

void fl_sound_upgrade(fl_sound_t *s)
{
    uint8_t *b = (uint8_t *)s;
    __SIZE_TYPE__ i;
    for (i = __builtin_offsetof(fl_sound_t, lfo_shape); i < sizeof *s; i++)
        b[i] = 0;
    s->f_decay = s->decay;                 /* the filter's sweep as before: the amplitude's decay, to nothing */
    s->f_release = s->release;
}

int fl_params_valid(const fl_params_t *p)
{
    int i;
    if (p->preset >= FL_NPRESETS || p->perf >= FL_NPERF || p->voicing >= FL_NVOICING || p->octave < -2 ||
        p->octave > 2 || p->key < -1 || p->key > 11 || p->bpm < 40 || p->bpm > 240 || p->bass > 2 || p->hold > 1 ||
        p->rate > 127 || p->space > 127 || p->bass_level > 127 || p->midi_out > 1 || p->gate > 127 ||
        p->swing > 127 || p->loop_len > 4 || p->click > 127 || p->midi_ch > 15 || p->bass_type >= FL_NBASS ||
        p->bass_tone > 127 || p->scale >= FL_NSCALE || p->auto7 > 1 || p->bass_oct < -1 || p->bass_oct > 1 ||
        p->arp_range < 1 || p->arp_range > 4 || p->accent > 127 || p->humanize > 127 || p->strum_dir > 2 ||
        p->transpose < -12 || p->transpose > 12 || p->tune < -50 || p->tune > 50)
        return 0;
    for (i = 0; i < FL_NPRESETS; i++) {
        const fl_sound_t *s = &p->sound[i];
        if (s->engine > FL_ENG_ORGAN || s->wave > 7 || s->cho_type >= FL_NCHO || s->dly_type >= FL_NDLY ||
            s->dly_time >= FL_NDLY_TIME || s->rev_type >= FL_NREV || s->cho_rate > 127 || s->cho_depth > 127 ||
            s->dly_fb > 127 || s->rev_size > 127 || s->rev_tone > 127 || s->lfo_shape >= FL_NLFO ||
            s->lfo_sync >= FL_NLFO_SYNC || s->lfo_retrig > 1 || s->lfo_fade > 127 || s->lfo_trem > 127 ||
            s->lfo_pan > 127 || s->lfo_timbre > 127 || s->drift > 127 || s->f_attack > 127 || s->f_decay > 127 ||
            s->f_sustain > 127 || s->f_release > 127 || s->sub > 127 || s->noise > 127)
            return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- chords --- */
enum { Q_MAJ, Q_MIN, Q_DIM, Q_SUS, Q_AUG };
typedef struct {
    int q;
    int six, seventh, ninth;               /* 0 or the interval: 9; 10 / 11; 13 / 14 */
} spec_t;

static const int8_t DIATONIC_Q[12] = {Q_MAJ, -1, Q_MIN, -1, Q_MIN, Q_MAJ, -1, Q_MAJ, -1, Q_MIN, -1, Q_DIM};
static const int8_t DIATONIC_7[12] = {11, 0, 10, 0, 10, 11, 0, 10, 0, 10, 0, 10};
static const int8_t DIATONIC_9[12] = {14, 0, 14, 0, 13, 14, 0, 14, 0, 14, 0, 13};

static spec_t chord_spec(uint32_t mods, int root_pc, int key)
{
    spec_t s;
    int deg = key >= 0 ? (root_pc - key + 24) % 12 : -1;
    int diatonic = 0;
    memset(&s, 0, sizeof s);
    if ((mods & FL_M_MAJ) && (mods & FL_M_MIN))
        s.q = Q_AUG;
    else if (mods & FL_M_DIM)
        s.q = Q_DIM;
    else if (mods & FL_M_SUS)
        s.q = Q_SUS;
    else if (mods & FL_M_MIN)
        s.q = Q_MIN;
    else if (mods & FL_M_MAJ)
        s.q = Q_MAJ;
    else if (deg >= 0 && DIATONIC_Q[deg] >= 0) {   /* KEY: the key's own chord on this root */
        s.q = DIATONIC_Q[deg];
        diatonic = 1;
    } else
        s.q = Q_MAJ;
    if (mods & FL_M_6)
        s.six = 9;
    if (diatonic && (mods & (FL_M_m7 | FL_M_M7)))
        s.seventh = DIATONIC_7[deg];
    else if (mods & FL_M_M7)
        s.seventh = 11;
    else if (mods & FL_M_m7)
        s.seventh = 10;
    if (mods & FL_M_9)
        s.ninth = diatonic ? DIATONIC_9[deg] : 14;
    return s;
}

int fl_chord_intervals(uint32_t mods, int root_pc, int key, int8_t *iv)
{
    static const int8_t TRIAD[5][3] = {{0, 4, 7}, {0, 3, 7}, {0, 3, 6}, {0, 5, 7}, {0, 4, 8}};
    spec_t s = chord_spec(mods, root_pc, key);
    int n = 0, i, j;
    for (i = 0; i < 3; i++)
        iv[n++] = TRIAD[s.q][i];
    if (s.six)
        iv[n++] = (int8_t)s.six;
    if (s.seventh)
        iv[n++] = (int8_t)s.seventh;
    if (s.ninth)
        iv[n++] = (int8_t)s.ninth;
    for (i = 1; i < n; i++)                /* sort (tiny) */
        for (j = i; j > 0 && iv[j - 1] > iv[j]; j--) {
            int8_t t = iv[j];
            iv[j] = iv[j - 1];
            iv[j - 1] = t;
        }
    return n;
}

static void cat(char *d, const char *s, int max)
{
    int n = 0;
    while (d[n])
        n++;
    while (*s && n < max - 1)
        d[n++] = *s++;
    d[n] = 0;
}

static const char *const PC_NAME[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};

void fl_chord_name(uint32_t mods, int root_pc, int key, char *out)
{
    spec_t s = chord_spec(mods, root_pc, key);
    char ext[12] = "";
    out[0] = 0;
    cat(out, PC_NAME[((root_pc % 12) + 12) % 12], 16);
    if (s.q == Q_DIM && !s.seventh) {
        cat(out, s.six ? "dim7" : "dim", 16);
        if (s.ninth)
            cat(out, "(9)", 16);
        return;
    }
    if (s.q == Q_DIM && s.seventh == 10) {
        cat(out, "m7b5", 16);
        return;
    }
    if (s.seventh) {
        if (s.ninth == 14)
            cat(ext, s.seventh == 11 ? "maj9" : "9", 12);
        else
            cat(ext, s.seventh == 11 ? "maj7" : "7", 12);
        if (s.ninth == 13)
            cat(ext, "b9", 12);
    } else if (s.six) {
        cat(ext, s.ninth ? "6/9" : "6", 12);
    } else if (s.ninth) {
        cat(ext, s.ninth == 13 ? "addb9" : "add9", 12);
    }
    switch (s.q) {
    case Q_MIN: cat(out, "m", 16); cat(out, ext, 16); break;
    case Q_DIM: cat(out, "dim", 16); cat(out, ext, 16); break;
    case Q_SUS: cat(out, ext, 16); cat(out, "sus4", 16); break;
    case Q_AUG: cat(out, "aug", 16); cat(out, ext, 16); break;
    default: cat(out, ext, 16); break;
    }
}

static void sort_u8(uint8_t *a, int n)
{
    int i, j;
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && a[j - 1] > a[j]; j--) {
            uint8_t t = a[j];
            a[j] = a[j - 1];
            a[j - 1] = t;
        }
}

int fl_voice_chord(const int8_t *iv, int n, int root_pc, int center, int voicing, const uint8_t *prev, int nprev,
                   uint8_t *out)
{
    int pcs[FL_MAX_CHORD], np = 0, i, j, r, best_score = 1 << 30, nbest = 0;
    uint8_t best[FL_MAX_CHORD];
    int prev_mean = 0;
    /* the close chord's intervals inside an octave, without repeats */
    for (i = 0; i < n; i++) {
        int pc = iv[i] % 12, dup = 0;
        for (j = 0; j < np; j++)
            dup |= pcs[j] == pc;
        if (!dup)
            pcs[np++] = pc;
    }
    for (i = 1; i < np; i++)
        for (j = i; j > 0 && pcs[j - 1] > pcs[j]; j--) {
            int t = pcs[j];
            pcs[j] = pcs[j - 1];
            pcs[j - 1] = t;
        }
    for (i = 0; i < nprev; i++)
        prev_mean += prev[i];
    if (nprev)
        prev_mean /= nprev;
    /* every inversion at every octave near the centre: the one nearest the last chord (or the centre) */
    for (r = 0; r < (voicing == FL_VOICING_SPREAD ? 1 : np); r++) {
        int rel[FL_MAX_CHORD], base;
        for (i = 0; i < np; i++)
            rel[i] = pcs[(i + r) % np] + (i + r >= np ? 12 : 0) - pcs[r];
        /* the lowest note's pitch: root_pc + pcs[r] + 12k, within [center - 14, center + 5] */
        for (base = center - 14; base <= center + 5; base++) {
            int score = 0, mean = 0;
            uint8_t cand[FL_MAX_CHORD];
            if (((base - root_pc - pcs[r]) % 12 + 12) % 12)
                continue;
            for (i = 0; i < np; i++) {
                cand[i] = (uint8_t)clampi(base + rel[i], 24, 108);
                mean += cand[i];
            }
            mean /= np;
            if (nprev) {
                for (i = 0; i < np; i++) {
                    int d = 99;
                    for (j = 0; j < nprev; j++) {
                        int e = cand[i] - prev[j];
                        e = e < 0 ? -e : e;
                        if (e < d)
                            d = e;
                    }
                    score += d * 4;
                }
                score += 2 * (mean > prev_mean ? mean - prev_mean : prev_mean - mean);
                score += mean > center ? mean - center : center - mean;   /* a gentle pull home: no slow drift */
            } else {
                score = 4 * (mean > center ? mean - center : center - mean);
            }
            if (score < best_score) {
                best_score = score;
                memcpy(best, cand, (__SIZE_TYPE__)np);
                nbest = np;
            }
        }
    }
    if (!nbest)
        return 0;
    /* the voicing's shape */
    switch (voicing) {
    case FL_VOICING_OPEN:                  /* every second note up an octave */
        for (i = 1; i < nbest; i += 2)
            best[i] = (uint8_t)clampi(best[i] + 12, 24, 108);
        break;
    case FL_VOICING_DROP2:
        if (nbest >= 3)
            best[nbest - 2] = (uint8_t)clampi(best[nbest - 2] - 12, 24, 108);
        break;
    case FL_VOICING_SPREAD:                /* root an octave down, the third up an octave */
        best[0] = (uint8_t)clampi(best[0] - 12, 24, 108);
        if (nbest >= 3)
            best[1] = (uint8_t)clampi(best[1] + 12, 24, 108);
        break;
    default:
        break;
    }
    sort_u8(best, nbest);
    memcpy(out, best, (__SIZE_TYPE__)nbest);
    return nbest;
}

/* ---------------------------------------------------------------- voices --- */
typedef struct {
    uint8_t active, gate, note, bass, stage, eng, wave;
    float vel, hz;
    uint8_t fstage;                        /* the filter envelope: 0 attack, 1 decay / sustain, 3 release */
    float ph1, ph2, ph3, ph4;              /* (ph4: the sub) */
    float env, fenv, menv;
    float ic1, ic2;                        /* the filter's state */
    float a_rate, d_coef, r_coef, sus, f_coef, m_coef;
    float fa_rate, fsus, fr_coef;          /* the filter envelope (f_coef its decay) */
    float lamt, lfade;                     /* the LFO's share, fading in by lfade a sub-block */
    float dr_ph, dr_inc, dr_off;           /* the drift: its own slow wave and a fixed offset, -1..1 */
    int32_t gate_left;                     /* samples until the gate closes; < 0: until released */
    uint32_t age;
} voice_t;

static voice_t vc[FL_MAX_VOICES + 1];      /* the last one is the bass */
#define BASSV (&vc[FL_MAX_VOICES])
static uint32_t age_now;
void (*fl_midi_hook)(uint8_t st, uint8_t d1, uint8_t d2);
volatile fl_view_t fl_view;

static void midi_send(uint8_t st, uint8_t d1, uint8_t d2)
{
    if (fl_midi_hook && fl_params.midi_out)
        fl_midi_hook(st, d1, d2);
}

static void voice_release(voice_t *v)
{
    if (!v->active)
        return;
    if (v->gate) {
        v->gate = 0;
        midi_send(v->bass ? 0x81u : 0x80u, v->note, 0);
    }
    v->stage = 3;
    v->fstage = 3;
}

static void voice_kill_all(void)
{
    int i;
    for (i = 0; i <= FL_MAX_VOICES; i++) {
        if (vc[i].gate)
            midi_send(vc[i].bass ? 0x81u : 0x80u, vc[i].note, 0);
        vc[i].active = vc[i].gate = 0;
        vc[i].env = 0.0f;
    }
}

static const float FM_RATIO[8] = {1.0f, 2.0f, 3.5f, 0.5f, 7.0f, 1.4142f, 3.0f, 14.0f};

static void voice_env_setup(voice_t *v, const fl_sound_t *s)
{
    v->a_rate = 1.0f / (time_of(s->attack, 0.001f, 12.0f) * SRF);   /* 1 ms .. 4 s */
    v->d_coef = coef_of(time_of(s->decay, 0.02f, 8.0f));           /* 20 ms .. 5 s */
    v->r_coef = coef_of(time_of(s->release, 0.01f, 9.0f));         /* 10 ms .. 5 s */
    v->sus = (float)s->sustain * (1.0f / 127.0f);
    v->f_coef = coef_of(time_of(s->f_decay, 0.03f, 7.0f));
    v->m_coef = coef_of(time_of(s->env_amt, 0.08f, 6.0f));         /* FM index / reed bark: 80 ms .. 5 s */
    v->fa_rate = s->f_attack ? 1.0f / (time_of(s->f_attack, 0.001f, 12.0f) * SRF) : 1.0f;
    v->fsus = (float)s->f_sustain * (1.0f / 127.0f);
    v->fr_coef = coef_of(time_of(s->f_release, 0.01f, 9.0f));
}

static void voice_start(int note, float vel, int32_t gate_len)
{
    const fl_sound_t *s = &fl_params.sound[fl_params.preset];
    voice_t *v = 0;
    int i;
    uint32_t oldest = 0xFFFFFFFFu;
    for (i = 0; i < FL_MAX_VOICES && !v; i++)
        if (!vc[i].active)
            v = &vc[i];
    for (i = 0; i < FL_MAX_VOICES && !v; i++)          /* else the oldest released */
        if (vc[i].stage == 3 && vc[i].age < oldest) {
            oldest = vc[i].age;
            v = &vc[i];
        }
    if (!v) {                                          /* else the oldest */
        int pick = 0;
        for (i = 0; i < FL_MAX_VOICES; i++)
            if (vc[i].age < oldest) {
                oldest = vc[i].age;
                pick = i;
            }
        v = &vc[pick];
    }
    if (v->gate)
        midi_send(0x80u, v->note, 0);
    if (!v->active) {
        v->env = 0.0f;
        v->ic1 = v->ic2 = 0.0f;
    }
    v->active = 1;
    v->gate = 1;
    v->bass = 0;
    v->note = (uint8_t)note;
    v->stage = 0;
    v->eng = s->engine;
    v->wave = s->wave;
    if (fl_params.humanize)
        vel += ((float)(fl_rand() & 0xFFFFu) * (1.0f / 65536.0f) - 0.5f) * (float)fl_params.humanize * (0.5f / 127.0f);
    vel = fl_clampf(vel, 0.05f, 1.0f);
    v->vel = vel;
    v->hz = note_hz((float)note + (float)fl_params.tune * 0.01f);
    v->ph1 = 0.0f;
    v->ph4 = 0.0f;
    v->ph2 = (float)(fl_rand() & 0xFFFFu) * (1.0f / 65536.0f);
    v->ph3 = 0.0f;
    if (v->eng == FL_ENG_FM)
        v->ph2 = 0.0f;
    v->fenv = s->f_attack ? 0.0f : 1.0f;
    v->fstage = s->f_attack ? 0u : 1u;
    v->menv = 1.0f;
    v->lamt = s->lfo_fade ? 0.0f : 1.0f;
    v->lfade = s->lfo_fade ? (float)SUB / (time_of(s->lfo_fade, 0.05f, 6.0f) * SRF) : 1.0f;   /* 50 ms .. 3 s */
    v->dr_ph = (float)(fl_rand() & 0xFFFFu) * (1.0f / 65536.0f);
    v->dr_inc = (0.08f + (float)(fl_rand() & 0xFFu) * (0.25f / 255.0f)) * (float)SUB / SRF;   /* 0.08 .. 0.33 Hz */
    v->dr_off = (float)(fl_rand() & 0xFFFFu) * (2.0f / 65536.0f) - 1.0f;
    v->gate_left = gate_len;
    v->age = ++age_now;
    voice_env_setup(v, s);
    midi_send(0x90u, (uint8_t)note, (uint8_t)clampi((int)(vel * 127.0f), 1, 127));
}

static void bass_start(int note)
{
    voice_t *v = BASSV;
    if (v->gate)
        midi_send(0x81u, v->note, 0);
    if (!v->active) {
        v->env = 0.0f;
        v->ic1 = v->ic2 = 0.0f;
        v->ph1 = v->ph2 = 0.0f;
    }
    v->active = v->gate = v->bass = 1;
    v->note = (uint8_t)note;
    v->stage = 0;
    v->hz = note_hz((float)note + (float)fl_params.tune * 0.01f);
    v->vel = 1.0f;
    v->fenv = 1.0f;
    v->gate_left = -1;
    v->wave = fl_params.bass_type;
    v->menv = 1.0f;
    v->a_rate = 1.0f / (0.004f * SRF);
    v->d_coef = coef_of(0.6f);
    v->r_coef = coef_of(0.18f);
    v->sus = 0.75f;
    v->f_coef = coef_of(0.35f);
    v->m_coef = coef_of(0.4f);
    switch (v->wave) {                     /* each type's envelope */
    case FL_BASS_SUB:
        v->sus = 0.9f;
        v->r_coef = coef_of(0.25f);
        break;
    case FL_BASS_SAW:
        v->f_coef = coef_of(0.22f);
        v->sus = 0.7f;
        break;
    case FL_BASS_FM:
        v->m_coef = coef_of(0.25f);
        break;
    case FL_BASS_PLUCK:
        v->d_coef = coef_of(0.35f);
        v->sus = 0.08f;
        v->f_coef = coef_of(0.12f);
        break;
    default:
        break;
    }
    midi_send(0x91u, (uint8_t)note, 100);
}

/* the sub (a square an octave down) and the noise, one sample */
static inline float sub_noise(voice_t *v, float inc, float subg, float noiseg)
{
    float h, x;
    v->ph4 += inc * 0.5f;
    if (v->ph4 >= 1.0f)
        v->ph4 -= 1.0f;
    h = v->ph4 + 0.5f;
    if (h >= 1.0f)
        h -= 1.0f;
    x = subg * ((v->ph4 < 0.5f ? 1.0f : -1.0f) + polyblep(v->ph4, inc * 0.5f) - polyblep(h, inc * 0.5f));
    if (noiseg > 0.0f)
        x += noiseg * ((float)fl_rand() * (2.0f / 16777216.0f) - 1.0f);   /* (fl_rand: 24 bits) */
    return x;
}

/* one voice into L / R, m frames; lfo: the LFO now, -1..1 */
static void voice_render(voice_t *v, int idx, float *L, float *R, uint32_t m, float lfo)
{
    const fl_sound_t *s = &fl_params.sound[fl_params.preset];
    float la = 0.0f, pitch = 0.0f, tb = 0.0f, inc;
    float gain, pan, g = 0.0f, k = 2.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, det = 1.0f, trem = 1.0f, idx_amt = 0.0f;
    float drive = 1.0f, pw = 0.5f, up = 1.0f, subg = 0.0f, noiseg = 0.0f, dc = 0.0f;
    uint32_t i;
    if (!v->bass) {
        float bl = (float)m * (1.0f / (float)SUB);   /* (this many sub-blocks) */
        la = lfo * v->lamt;                /* the LFO, faded in from the note's start */
        if (v->lamt < 1.0f) {
            v->lamt += v->lfade * bl;
            if (v->lamt > 1.0f)
                v->lamt = 1.0f;
        }
        pitch = la * (float)s->vib * (1.0f / 127.0f) * (0.4f / 12.0f);
        if (s->drift) {                    /* up to ~18 cents, each voice its own way */
            v->dr_ph += v->dr_inc * bl;
            if (v->dr_ph >= 1.0f)
                v->dr_ph -= 1.0f;
            pitch += (float)s->drift * (1.0f / 127.0f) * (12.0f * fl_sin2pi(v->dr_ph) + 6.0f * v->dr_off) *
                     (1.0f / 1200.0f);
        }
        tb = la * (float)s->lfo_timbre * (1.0f / 127.0f);
        subg = (float)s->sub * (0.5f / 127.0f);
        noiseg = (float)s->noise * (0.35f / 127.0f);
    }
    inc = v->hz * fl_exp2(pitch) * (1.0f / SRF);
    if (inc > 0.45f)
        inc = 0.45f;
    if (v->bass) {
        static const float FC0[FL_NBASS] = {90.0f, 400.0f, 70.0f, 160.0f, 300.0f, 120.0f};
        static const float FCE[FL_NBASS] = {900.0f, 0.0f, 2600.0f, 1400.0f, 0.0f, 2200.0f};
        static const float KQ[FL_NBASS] = {1.4f, 1.4f, 0.55f, 1.2f, 1.4f, 1.0f};
        uint32_t t = v->wave < FL_NBASS ? v->wave : 0u;
        float fc = (FC0[t] + FCE[t] * v->fenv) * fl_exp2(((float)fl_params.bass_tone - 64.0f) * (1.0f / 32.0f));
        g = fl_tan(3.14159265f * fl_clampf(fc, 30.0f, 12000.0f) * (1.0f / SRF));
        k = KQ[t];
        gain = (float)fl_params.bass_level * (1.0f / 127.0f) * 0.45f;
        pan = 0.0f;
    } else {
        float lu = (0.5f + 0.5f * lfo) * v->lamt;   /* the LFO as 0..1, for the level */
        gain = (float)s->level * (1.0f / 127.0f) * 0.16f * (0.35f + 0.65f * v->vel);
        pan = ((float)(idx % 5) - 2.0f) * 0.09f;
        if (s->lfo_pan)                    /* the voices swing, every second one the other way */
            pan = fl_clampf(pan + ((idx & 1) ? -la : la) * (float)s->lfo_pan * (0.4f / 127.0f), -0.5f, 0.5f);
        if (v->eng == FL_ENG_VA) {
            float oct = (float)s->cutoff * (10.0f / 127.0f) + v->fenv * (float)s->env_amt * (6.0f / 127.0f) +
                        (float)fl_params.tone * (2.5f / 64.0f) + la * (float)s->lfo_filter * (1.5f / 127.0f) +
                        ((float)v->note - 60.0f) * (0.5f / 12.0f);
            float fc = 20.0f * fl_exp2(oct);
            fc = fl_clampf(fc, 20.0f, 17000.0f);
            g = fl_tan(3.14159265f * fc * (1.0f / SRF));
            k = 2.0f - 1.85f * (float)s->reso * (1.0f / 127.0f);
            if (v->wave == 0)              /* saws: TIMBRE widens the detune; squares: their width */
                det = fl_exp2(((float)s->detune * (1.0f / 127.0f) * 0.35f + tb * 0.3f) * (1.0f / 12.0f));
            else {
                det = fl_exp2((float)s->detune * (1.0f / 127.0f) * (0.35f / 12.0f));
                pw = 0.5f + 0.42f * tb;
                dc = 2.0f * pw - 1.0f;
            }
        } else if (v->eng == FL_ENG_FM) {
            idx_amt = (float)s->detune * (1.0f / 127.0f) * 1.6f * (0.4f + 0.6f * v->vel) *
                      fl_exp2((float)fl_params.tone * (1.0f / 64.0f)) * (1.0f + tb);
        } else if (v->eng == FL_ENG_REED) {
            drive = 1.0f + (float)s->detune * (1.0f / 127.0f) * 5.0f * v->vel *
                               fl_exp2((float)fl_params.tone * (1.0f / 64.0f)) * (1.0f + 0.8f * tb);
        } else {
            up = 1.0f + tb;                /* the upper drawbars, in and out */
        }
        if (v->eng == FL_ENG_REED || v->eng == FL_ENG_ORGAN)
            trem = 1.0f - (float)s->lfo_filter * (1.0f / 127.0f) * 0.45f * lu;
        trem *= 1.0f - (float)s->lfo_trem * (1.0f / 127.0f) * 0.9f * lu;
        gain *= trem;
    }
    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
    for (i = 0; i < m; i++) {
        float x, y;
        /* the amplitude envelope */
        switch (v->stage) {
        case 0:
            v->env += v->a_rate;
            if (v->env >= 1.0f) {
                v->env = 1.0f;
                v->stage = 1;
            }
            break;
        case 1:
            v->env = v->sus + (v->env - v->sus) * v->d_coef;
            if (v->env - v->sus < 0.0005f)
                v->stage = 2;
            break;
        case 2:
            v->env = v->sus;
            break;
        default:
            v->env *= v->r_coef;
            break;
        }
        if (v->bass || v->fstage == 1) {   /* the filter envelope */
            if (v->bass)
                v->fenv *= v->f_coef;
            else
                v->fenv = v->fsus + (v->fenv - v->fsus) * v->f_coef;
        } else if (v->fstage == 0) {
            v->fenv += v->fa_rate;
            if (v->fenv >= 1.0f) {
                v->fenv = 1.0f;
                v->fstage = 1;
            }
        } else {
            v->fenv *= v->fr_coef;
        }
        v->menv *= v->m_coef;
        if (v->bass) {
            float saw;
            v->ph1 += inc;
            if (v->ph1 >= 1.0f)
                v->ph1 -= 1.0f;
            saw = 2.0f * v->ph1 - 1.0f - polyblep(v->ph1, inc);
            switch (v->wave) {
            case FL_BASS_SUB:              /* a sine, an octave's weight under it */
                x = 1.1f * fl_sin2pi(v->ph1);
                break;
            case FL_BASS_SAW:
                x = 0.9f * saw;
                break;
            case FL_BASS_SQUARE: {
                float h = v->ph1 + 0.5f;
                if (h >= 1.0f)
                    h -= 1.0f;
                x = 0.75f * ((v->ph1 < 0.5f ? 1.0f : -1.0f) + polyblep(v->ph1, inc) - polyblep(h, inc));
                break;
            }
            case FL_BASS_FM:               /* 1:1, the index falling: a growl, then round */
                x = fl_sin2pi(v->ph1 + (0.3f + 2.2f * v->menv) * 0.25f * fl_sin2pi(v->ph1));
                break;
            default:                       /* ROUND, PLUCK: sine and saw */
                x = 0.7f * fl_sin2pi(v->ph1) + 0.45f * saw;
                break;
            }
            {
                float v3 = x - v->ic2, v1 = a1 * v->ic1 + a2 * v3, v2 = v->ic2 + a2 * v->ic1 + a3 * v3;
                v->ic1 = 2.0f * v1 - v->ic1;
                v->ic2 = 2.0f * v2 - v->ic2;
                y = v2;
            }
        } else if (v->eng == FL_ENG_VA) {
            float inc2 = inc * det, o1, o2;
            v->ph1 += inc;
            if (v->ph1 >= 1.0f)
                v->ph1 -= 1.0f;
            v->ph2 += inc2;
            if (v->ph2 >= 1.0f)
                v->ph2 -= 1.0f;
            if (v->wave == 1) {            /* two pulses (squares at width 0.5) */
                float h1 = v->ph1 + 1.0f - pw, h2 = v->ph2 + 1.0f - pw;
                if (h1 >= 1.0f)
                    h1 -= 1.0f;
                if (h2 >= 1.0f)
                    h2 -= 1.0f;
                o1 = (v->ph1 < pw ? 1.0f : -1.0f) + polyblep(v->ph1, inc) - polyblep(h1, inc) - dc;
                o2 = (v->ph2 < pw ? 1.0f : -1.0f) + polyblep(v->ph2, inc2) - polyblep(h2, inc2) - dc;
            } else {
                o1 = 2.0f * v->ph1 - 1.0f - polyblep(v->ph1, inc);
                o2 = 2.0f * v->ph2 - 1.0f - polyblep(v->ph2, inc2);
                if (v->wave == 2) {        /* saw + pulse */
                    float h2 = v->ph2 + 1.0f - pw;
                    if (h2 >= 1.0f)
                        h2 -= 1.0f;
                    o2 = (v->ph2 < pw ? 1.0f : -1.0f) + polyblep(v->ph2, inc2) - polyblep(h2, inc2) - dc;
                }
            }
            x = 0.5f * (o1 + o2);
            if (subg > 0.0f || noiseg > 0.0f)
                x += sub_noise(v, inc, subg, noiseg);
            {
                float v3 = x - v->ic2, v1 = a1 * v->ic1 + a2 * v3, v2 = v->ic2 + a2 * v->ic1 + a3 * v3;
                v->ic1 = 2.0f * v1 - v->ic1;
                v->ic2 = 2.0f * v2 - v->ic2;
                y = v2;
            }
        } else if (v->eng == FL_ENG_FM) {
            float im = idx_amt * (0.25f + 0.75f * v->menv);
            v->ph1 += inc;
            if (v->ph1 >= 1.0f)
                v->ph1 -= 1.0f;
            v->ph2 += inc * FM_RATIO[v->wave & 7u];
            if (v->ph2 >= 1.0f)
                v->ph2 -= fl_floorf(v->ph2);
            y = fl_sin2pi(v->ph1 + im * fl_sin2pi(v->ph2));
            if (v->wave == 0) {            /* the tine's knock: a high partial that dies fast */
                v->ph3 += inc * 14.0f;
                if (v->ph3 >= 1.0f)
                    v->ph3 -= fl_floorf(v->ph3);
                y += 0.12f * v->vel * v->menv * v->menv * fl_sin2pi(v->ph3);
            }
            if (subg > 0.0f || noiseg > 0.0f)
                y += sub_noise(v, inc, subg, noiseg);
        } else if (v->eng == FL_ENG_REED) {
            v->ph1 += inc;
            if (v->ph1 >= 1.0f)
                v->ph1 -= 1.0f;
            x = fl_sin2pi(v->ph1);
            y = fl_sat(x * drive * (0.6f + 0.4f * v->menv)) * 0.8f + 0.12f * v->menv * fl_sin2pi(2.0f * v->ph1);
            if (subg > 0.0f || noiseg > 0.0f)
                y += sub_noise(v, inc, subg, noiseg);
        } else {                           /* ORGAN: drawbars 8', 4', 2 2/3', 2' (+ 1' on set 1) */
            v->ph1 += inc;
            if (v->ph1 >= 1.0f)
                v->ph1 -= 1.0f;
            y = 0.55f * fl_sin2pi(v->ph1) + up * (0.35f * fl_sin2pi(2.0f * v->ph1) +
                0.25f * fl_sin2pi(3.0f * v->ph1) + 0.2f * fl_sin2pi(4.0f * v->ph1));
            if (v->wave & 1u)
                y += 0.15f * up * fl_sin2pi(8.0f * v->ph1);
            if (subg > 0.0f || noiseg > 0.0f)
                y += sub_noise(v, inc, subg, noiseg);
        }
        y *= v->env * gain;
        L[i] += y * (0.5f - pan) * 2.0f * 0.7071f;
        R[i] += y * (0.5f + pan) * 2.0f * 0.7071f;
    }
    if (v->stage == 3 && v->env < 0.0003f)
        v->active = 0;
    if (v->stage == 2 && v->sus < 0.001f)
        v->active = v->gate ? (v->env > 0.0003f) : 0;
    if (!v->active && v->gate) {           /* a sound that died by itself (sustain 0) still owes its note off */
        v->gate = 0;
        midi_send(v->bass ? 0x81u : 0x80u, v->note, 0);
    }
    if (v->gate_left > 0) {
        v->gate_left -= (int32_t)m;
        if (v->gate_left <= 0)
            voice_release(v);
    }
}

/* ------------------------------------------------------------ the player --- */
typedef struct {
    int root;                              /* MIDI note, -1 none */
    uint32_t mods;
} src_t;

static src_t live = {-1, 0}, latched = {-1, 0}, loopsrc = {-1, 0};
static int live_roots[8], nlive;
static uint32_t pend_mods;                 /* chord buttons let go: applied a moment later (or never, if the root goes first) */
static int32_t pend_left;

static int cur_root = -1;
static uint32_t cur_mods;
static uint8_t chord[FL_MAX_CHORD], last_voiced[FL_MAX_CHORD];
static int nchord, nlast;

static int strum_i, strum_down;
static uint8_t lfo_restart;
static int32_t strum_wait;
static float step_left, bass_left;
static int step_n, arp_i, arp_dir, bass_flip;
static uint8_t arp_seq[FL_MAX_CHORD * 4];
static int narp;
static uint32_t chord_serial;

const uint16_t FL_PATTERNS[8] = {
    0x1111, /* x...x...x...x... quarters */
    0x5555, /* x.x.x.x.x.x.x.x. eighths */
    0x4925, /* x..x..x.x..x..x. (3+3+2) */
    0xB5AD, /* x.xx.x.xx.xx.x.x (pattern bits: LSB first) */
    0x5451, /* x...x.x...x.x.x. */
    0xADAB, /* xx.x.xx.x.xx.x.x */
    0x2449, /* x..x..x...x..x.. */
    0xFFFF, /* sixteenths */
};

volatile float fl_ext_bpm;

static float beat_samples(void)
{
    float b = fl_ext_bpm;                  /* an outside clock's tempo, when one runs */
    return SRF * 60.0f / (b >= 20.0f ? b : (float)fl_params.bpm);
}

static int key_now(void) { return fl_key_major(fl_params.key, fl_params.scale); }   /* the key as a major one */

static uint32_t eff_mods(uint32_t mods)    /* AUTO 7TH: the key's chords as sevenths when only a root is held */
{
    if (fl_params.auto7 && fl_params.key >= 0 &&
        !(mods & (FL_M_DIM | FL_M_MIN | FL_M_MAJ | FL_M_SUS | FL_M_6 | FL_M_m7 | FL_M_M7)))
        mods |= FL_M_m7;
    return mods;
}

static int root_now(int root) { return clampi(root + fl_params.transpose, 0, 127); }

static float arp_step_samples(void)
{
    static const float DIV[6] = {1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f, 0.125f};   /* of a beat */
    int d = fl_params.rate * 6 / 128;
    return beat_samples() * DIV[d];
}

static void release_chord_voices(void)
{
    int i;
    for (i = 0; i < FL_MAX_VOICES; i++)
        if (vc[i].active && vc[i].stage != 3)
            voice_release(&vc[i]);
}

static void view_chord(void)
{
    int i;
    char name[16];
    if (cur_root < 0)
        name[0] = 0;
    else
        fl_chord_name(eff_mods(cur_mods), root_now(cur_root) % 12, key_now(), name);
    for (i = 0; i < 16; i++)
        fl_view.name[i] = name[i];
    for (i = 0; i < nchord && i < FL_MAX_CHORD; i++)
        fl_view.notes[i] = chord[i];
    fl_view.nnotes = (uint8_t)(cur_root < 0 ? 0 : nchord);
    fl_view.bass_note = BASSV->gate ? BASSV->note : 0;
    fl_view.serial = ++chord_serial;
}

static int bass_note_of(int root)          /* E1 .. D#2, an octave up or down by BASS OCT */
{
    return 28 + (root_now(root) % 12 - 4 + 12) % 12 + 12 * fl_params.bass_oct;
}

static void chord_change(int root, uint32_t mods)
{
    int8_t iv[FL_MAX_CHORD];
    int n, i, perf = fl_params.perf;
    cur_root = root;
    cur_mods = mods;
    release_chord_voices();
    if (root < 0) {
        voice_release(BASSV);
        nchord = 0;
        view_chord();
        return;
    }
    n = fl_chord_intervals(eff_mods(mods), root_now(root) % 12, key_now(), iv);
    nchord = fl_voice_chord(iv, n, root_now(root) % 12, 62 + 12 * fl_params.octave, fl_params.voicing, last_voiced,
                            nlast, chord);
    if (fl_params.sound[fl_params.preset].lfo_retrig)
        lfo_restart = 1;
    memcpy(last_voiced, chord, (__SIZE_TYPE__)nchord);
    nlast = nchord;
    if (fl_params.bass) {
        bass_start(bass_note_of(root));
        bass_left = beat_samples() * 0.5f;
        bass_flip = 0;
    } else {
        voice_release(BASSV);
    }
    switch (perf) {
    case FL_PERF_CHORD:
        for (i = 0; i < nchord; i++)
            voice_start(chord[i], 0.8f, -1);
        break;
    case FL_PERF_STRUM:
        strum_i = 0;
        strum_wait = 0;
        strum_down = fl_params.strum_dir == 2 ? !strum_down : fl_params.strum_dir == 1;
        break;
    case FL_PERF_PATTERN:
        step_n = 0;
        step_left = 0.0f;
        break;
    default: {                             /* the arps: the chord over RANGE octaves */
        int o, range = clampi(fl_params.arp_range, 1, 4);
        narp = 0;
        for (o = 0; o < range; o++)
            for (i = 0; i < nchord; i++)
                arp_seq[narp++] = (uint8_t)clampi(chord[i] + 12 * o, 0, 120);
        arp_i = perf == FL_PERF_DOWN ? narp - 1 : 0;
        arp_dir = perf == FL_PERF_DOWN ? -1 : 1;
        step_left = 0.0f;
        step_n = 0;
        break;
    }
    }
    view_chord();
}

static float gate_of(float auto_gate)    /* the arp / pattern's note length, of a step */
{
    return fl_params.gate ? 0.05f + (float)fl_params.gate * (0.9f / 127.0f) : auto_gate;
}

static float step_len(void)                /* the wait after a step: swing holds the on steps, delays the off */
{
    float st = fl_params.perf == FL_PERF_PATTERN ? beat_samples() * 0.25f : arp_step_samples();
    float sw = (float)fl_params.swing * (0.4f / 127.0f);
    return st * ((step_n & 1) ? 1.0f + sw : 1.0f - sw);   /* (step_n: the step to come) */
}

/* the metronome: a short blip on each beat, higher on the bar's first; in step with the loop */
static float click_left, click_env, click_ph, click_inc;
static int click_n;

static void click_sync(void)
{
    click_left = 0.0f;
    click_n = 0;
}

static void click_render(float *L, float *R, uint32_t m)
{
    uint32_t i;
    if (!fl_params.click) {
        click_left = 0.0f;
        click_n = 0;
    } else {
        click_left -= (float)m;
        if (click_left <= 0.0f) {
            click_env = 1.0f;
            click_ph = 0.0f;
            click_inc = (click_n % 4 == 0 ? 2000.0f : 1300.0f) / SRF;
            click_n++;
            click_left += beat_samples();
        }
    }
    if (click_env < 0.001f)
        return;
    {
        float g = (float)fl_params.click * (0.35f / 127.0f);
        for (i = 0; i < m; i++) {
            float v = fl_sin2pi(click_ph) * click_env * g;
            L[i] += v;
            R[i] += v;
            click_ph += click_inc;
            if (click_ph >= 1.0f)
                click_ph -= 1.0f;
            click_env *= 0.9981f;          /* about 12 ms */
        }
    }
}

static void fire_step(void)
{
    int perf = fl_params.perf, i;
    float st = perf == FL_PERF_PATTERN ? beat_samples() * 0.25f : arp_step_samples();
    float acc = (float)fl_params.accent * (0.2f / 127.0f), on = (step_n & 3) ? -acc : acc;   /* ACCENT: 64 as 0.5 */
    if (perf == FL_PERF_PATTERN) {
        uint16_t pat = FL_PATTERNS[fl_params.rate * 8 / 128];
        if (pat >> step_n & 1u) {
            release_chord_voices();
            for (i = 0; i < nchord; i++)
                voice_start(chord[i], 0.735f + on, (int32_t)(st * gate_of(0.8f)));
        }
        step_n = (step_n + 1) & 15;
    } else if (narp) {
        voice_start(arp_seq[arp_i], 0.78f + on, (int32_t)(st * gate_of(0.6f)));
        step_n = (step_n + 1) & 15;
        if (perf == FL_PERF_RANDOM) {
            arp_i = (int)(fl_rand() % (uint32_t)narp);
        } else if (perf == FL_PERF_UPDOWN) {
            if (narp > 1) {
                if (arp_i + arp_dir < 0 || arp_i + arp_dir >= narp)
                    arp_dir = -arp_dir;
                arp_i += arp_dir;
            }
        } else {
            arp_i = (arp_i + arp_dir + narp) % narp;
        }
    }
    fl_view.step = (uint8_t)step_n;
}

/* --------------------------------------------------------------- looper --- */
#define LOOP_MAX 256
typedef struct {
    uint32_t t;
    uint8_t root;                          /* 0xFF: none */
    uint8_t mods;
} lev_t;
static lev_t loop_ev[LOOP_MAX];
static int loop_n, loop_next, loop_started;
static uint8_t loop_state;                 /* 0 empty, 1 recording, 2 playing, 3 stopped */
static uint32_t loop_t, loop_len;
static src_t loop_last = {-2, 0};

static void loop_record_state(void)        /* while recording: the live chord's changes */
{
    if (loop_state != 1)
        return;
    if (live.root == loop_last.root && (live.root < 0 || live.mods == loop_last.mods))
        return;
    if (!loop_started) {
        if (live.root < 0)
            return;
        loop_started = 1;
        loop_t = 0;
        click_sync();
    }
    if (loop_n < LOOP_MAX) {
        loop_ev[loop_n].t = loop_t;
        loop_ev[loop_n].root = (uint8_t)(live.root < 0 ? 0xFF : live.root);
        loop_ev[loop_n].mods = (uint8_t)live.mods;
        loop_n++;
    }
    loop_last = live;
}

static void loop_finish(void)
{
    float beat = beat_samples();
    int beats, i;
    if (!loop_started) {
        loop_state = 0;
        loop_n = 0;
        return;
    }
    beats = (int)((float)loop_t / beat + 0.5f);
    beats = clampi(beats, 1, 64);
    loop_len = (uint32_t)((float)beats * beat);
    for (i = 0; i < loop_n && loop_ev[i].t < loop_len; i++)
        ;
    loop_n = i;
    fl_view.loop_beats = (uint8_t)beats;
    loop_state = 2;
    loop_t = 0;
    loop_next = 0;
    loopsrc.root = -1;
    click_sync();
}

static void loop_advance(uint32_t m)
{
    if (loop_state == 1 && loop_started) {
        static const uint8_t BARS[5] = {0, 1, 2, 4, 8};
        loop_t += m;
        if (fl_params.loop_len && (float)loop_t >= (float)(BARS[fl_params.loop_len] * 4u) * beat_samples())
            loop_finish();                 /* a set length: it closes itself and plays */
    }
    if (loop_state != 2)
        return;
    while (loop_next < loop_n && loop_ev[loop_next].t <= loop_t) {
        loopsrc.root = loop_ev[loop_next].root == 0xFF ? -1 : loop_ev[loop_next].root;
        loopsrc.mods = loop_ev[loop_next].mods;
        loop_next++;
    }
    loop_t += m;
    if (loop_t >= loop_len) {
        loop_t -= loop_len;
        loop_next = 0;
        click_sync();
        if (loop_n && loop_ev[0].t > 0)    /* a loop that starts in silence: silence */
            loopsrc.root = -1;
    }
    fl_view.loop_pos = (uint16_t)((float)loop_t * 1024.0f / (float)(loop_len ? loop_len : 1u));   /* (no 64-bit divide on the FM-1) */
}

/* ---------------------------------------------------------------- events --- */
#define EVQ 64u
static volatile uint8_t evq[EVQ][3];
static volatile uint32_t evq_w, evq_r;

void fl_post(uint8_t type, uint8_t a, uint8_t b)
{
    uint32_t w = evq_w;
    if (w - evq_r >= EVQ)
        return;                            /* full: dropped (64 events in 6 ms: not a hand) */
    evq[w % EVQ][0] = type;
    evq[w % EVQ][1] = a;
    evq[w % EVQ][2] = b;
    __asm__ volatile("" ::: "memory");   /* the event before the index: the render runs on this core (an interrupt) */
    evq_w = w + 1u;
}

static void live_push(int note)
{
    int i, j = 0;
    for (i = 0; i < nlive; i++)            /* (again: to the top) */
        if (live_roots[i] != note)
            live_roots[j++] = live_roots[i];
    nlive = j;
    if (nlive == 8) {
        for (i = 1; i < 8; i++)
            live_roots[i - 1] = live_roots[i];
        nlive = 7;
    }
    live_roots[nlive++] = note;
}

static void live_pop(int note)
{
    int i, j = 0;
    for (i = 0; i < nlive; i++)
        if (live_roots[i] != note)
            live_roots[j++] = live_roots[i];
    nlive = j;
}

static void handle(uint8_t type, uint8_t a, uint8_t b)
{
    switch (type) {
    case FL_EV_ROOT_ON:
        live_push(a);
        live.root = a;
        live.mods = b;
        pend_left = 0;
        break;
    case FL_EV_ROOT_OFF:
        live_pop(a);
        live.root = nlive ? live_roots[nlive - 1] : -1;
        if (live.root < 0)
            pend_left = 0;                 /* the root went first: the chord keeps its buttons (and hold, too) */
        break;
    case FL_EV_MODS:
        if ((live.mods & ~(uint32_t)b) == 0u) {   /* only pressed: at once */
            live.mods = b;
            pend_left = 0;
        } else {                           /* one let go: in 60 ms, unless the root goes first */
            pend_mods = b;
            pend_left = (int32_t)(0.06f * SRF);
            if (live.root < 0) {
                live.mods = b;
                pend_left = 0;
            }
        }
        break;
    case FL_EV_PANIC:
        voice_kill_all();
        live.root = latched.root = loopsrc.root = -1;
        nlive = 0;
        if (loop_state == 2)
            loop_state = 3;
        cur_root = -1;
        nchord = 0;
        view_chord();
        break;
    case FL_EV_LOOP_REC:
        if (loop_state == 1)
            loop_finish();
        else {
            loop_state = 1;
            loop_n = 0;
            loop_started = 0;
            loop_t = 0;
            loop_last.root = -2;
            loopsrc.root = -1;
            fl_view.loop_beats = 0;
        }
        break;
    case FL_EV_LOOP_PLAY:
        if (loop_state == 1)
            loop_finish();
        else if (loop_state == 2) {
            loop_state = 3;
            loopsrc.root = -1;
        } else if (loop_state == 3) {
            loop_state = 2;
            loop_t = 0;
            loop_next = 0;
        }
        break;
    case FL_EV_LOOP_CLEAR:
        loop_state = 0;
        loop_n = 0;
        loopsrc.root = -1;
        fl_view.loop_beats = 0;
        break;
    case FL_EV_HOLD_OFF:
        latched.root = -1;
        break;
    case FL_EV_SYNC_START:                 /* an outside Start: the loop from its top, the arp from its first step */
        if (loop_state == 2 || loop_state == 3) {
            loop_state = 2;
            loop_t = 0;
            loop_next = 0;
            loopsrc.root = -1;
        }
        click_sync();
        step_left = 0.0f;
        step_n = 0;
        lfo_restart = 1;
        break;
    case FL_EV_SYNC_STOP:
        if (loop_state == 2) {
            loop_state = 3;
            loopsrc.root = -1;
        }
        break;
    case FL_EV_SYNC_CONT:
        if (loop_state == 3)
            loop_state = 2;
        break;
    default:
        break;
    }
}

static void resolve(void)
{
    src_t want = {-1, 0};
    if (live.root >= 0)
        latched = live;
    if (live.root >= 0)
        want = live;
    else if (loop_state == 2 && loopsrc.root >= 0)
        want = loopsrc;
    else if (fl_params.hold && latched.root >= 0)
        want = latched;
    if (want.root != cur_root || (want.root >= 0 && want.mods != cur_mods))
        chord_change(want.root, want.mods);
}

/* ------------------------------------------------------------------- FX --- */
#define CH_N 2048u
#define DL_N 32768u
#define RV_CN 1400u
#define RV_AN 600u
#define SH_N 2048u                         /* the shimmer's octave-up window */
static float ch_buf[CH_N] FL_POOL;
static int16_t dl_buf[2][DL_N] FL_POOL;
static float rv_c[8][RV_CN] FL_POOL;
static float rv_a[4][RV_AN] FL_POOL;
static float sh_buf[SH_N] FL_POOL;
static const uint16_t RV_CLEN[4] = {1116, 1188, 1277, 1356};
static const uint16_t RV_ALEN[2] = {556, 441};
static uint32_t ch_w, dl_w, sh_w, rev_p, rev_t0[2], lofi_n;
static uint16_t rv_ci[8], rv_ai[4];
static float rv_f[8], ch_ph, ch_fbs, dl_lp[2], lfo_ph, wow_ph, flut_ph, sh_d, sh_out, lofi_hold[2];

static float ch_read(float d)              /* d samples back, fractional */
{
    float pos = (float)ch_w - d;
    float fi = fl_floorf(pos), fr = pos - fi;
    uint32_t i0 = (uint32_t)(int32_t)fi & (CH_N - 1u), i1 = (i0 + 1u) & (CH_N - 1u);
    return ch_buf[i0] + (ch_buf[i1] - ch_buf[i0]) * fr;
}

static inline float dl_at(uint32_t c, uint32_t i) { return (float)dl_buf[c][i & (DL_N - 1u)] * (1.0f / 32767.0f); }

static float dl_read(uint32_t c, float d)  /* d samples back, fractional (the tape's moving head) */
{
    float pos = (float)dl_w - d;
    float fi = fl_floorf(pos), fr = pos - fi;
    uint32_t i0 = (uint32_t)(int32_t)fi;
    float a = dl_at(c, i0);
    return a + (dl_at(c, i0 + 1u) - a) * fr;
}

static inline int16_t to16(float x) { return (int16_t)clampi((int)(x * 32767.0f), -32767, 32767); }

static void fx(float *L, float *R, uint32_t m)
{
    const fl_sound_t *s = &fl_params.sound[fl_params.preset];
    float space = (float)fl_params.space * (1.0f / 64.0f);
    float cs = (float)s->chorus * (1.0f / 127.0f) * space;
    float ds = (float)s->delay * (1.0f / 127.0f) * space;
    float rs = (float)s->reverb * (1.0f / 127.0f) * space;
    uint32_t ct = s->cho_type, dt = s->dly_type, rt = s->rev_type, i, c, dlen, lim;
    /* the chorus: its rate, how far its taps swing, where they sit */
    float crate = 0.05f * fl_exp2((float)s->cho_rate * (7.0f / 127.0f)) * (1.0f / SRF);
    float cdep = (float)s->cho_depth * (0.007f / 127.0f) * SRF, cbase = 0.009f * SRF;   /* 64: 3.5 ms */
    /* the delay: its time in beats (halved till it fits), feedback, the tone of its repeats */
    float dlf = beat_samples() * FL_DLY_TIME_BEATS[s->dly_time % FL_NDLY_TIME];
    float fb = (float)s->dly_fb * (0.95f / 127.0f), lpk;
    /* the reverb: its rooms' size, feedback and damping */
    static const float RSCALE[FL_NREV] = {1.0f, 0.55f, 0.75f, 1.0f, 1.0f};
    float size = (float)s->rev_size * (1.0f / 127.0f), tone = (float)s->rev_tone * (1.0f / 127.0f);
    float rfb, damp = 0.6f - 0.6f * tone, rgain = 0.03f, apg = 0.5f;
    uint32_t clen[4], k;
    if (cs > 1.0f)
        cs = 1.0f;
    switch (ct) {
    case FL_CHO_ENSEMBLE: cbase = 0.012f * SRF; break;
    case FL_CHO_FLANGER: cbase = 0.0008f * SRF; cdep *= 0.35f; break;
    case FL_CHO_ROTARY: cbase = 0.002f * SRF; cdep *= 0.25f; break;
    default: break;
    }
    lim = dt == FL_DLY_REVERSE ? DL_N / 2u - 2u : DL_N - 300u;   /* (the tape's wow reads further back) */
    while (dlf >= (float)lim)
        dlf *= 0.5f;
    dlen = (uint32_t)dlf;
    if (dlen < 64u)
        dlen = 64u;
    lpk = dt == FL_DLY_TAPE ? 0.22f : dt == FL_DLY_LOFI ? 0.18f : dt == FL_DLY_HIFI ? 0.9f
          : dt == FL_DLY_REVERSE ? 0.6f : 0.45f;
    switch (rt) {
    case FL_REV_ROOM: rfb = 0.6f + 0.3f * size; break;
    case FL_REV_PLATE: rfb = 0.72f + 0.26f * size; damp *= 0.45f; apg = 0.65f; break;
    case FL_REV_CLOUD: rfb = 0.86f + 0.125f * size; damp = 0.2f + damp * 0.7f; rgain = 0.02f; break;
    default: rfb = 0.7f + 0.28f * size; break;      /* HALL, SHIMMER */
    }
    for (k = 0; k < 4u; k++)
        clen[k] = (uint32_t)((float)RV_CLEN[k] * RSCALE[rt % FL_NREV]);
    if (rev_p >= dlen)
        rev_p = 0;
    for (i = 0; i < m; i++) {
        float mono = 0.5f * (L[i] + R[i]), cl, cr, xin[2], dlo[2], rin, ro[2];
        /* ---- chorus ---- */
        ch_buf[ch_w & (CH_N - 1u)] = mono + (ct == FL_CHO_FLANGER ? ch_fbs * 0.6f : 0.0f);
        ch_ph += crate;
        if (ch_ph >= 1.0f)
            ch_ph -= 1.0f;
        {
            float sw = fl_sin2pi(ch_ph);
            switch (ct) {
            case FL_CHO_ENSEMBLE: {        /* three taps a third apart, and a quick shimmer on them */
                float q = 0.12f * fl_sin2pi(ch_ph * 7.0f);
                float t0 = ch_read(cbase + cdep * (sw + q)), t1 = ch_read(cbase + cdep * (fl_sin2pi(ch_ph + 0.3333f) + q));
                float t2 = ch_read(cbase + cdep * (fl_sin2pi(ch_ph + 0.6667f) - q));
                cl = 0.62f * (t0 + 0.6f * t1);
                cr = 0.62f * (t2 + 0.6f * t1);
                break;
            }
            case FL_CHO_FLANGER:           /* very short, fed back: the comb sweeps */
                cl = ch_read(cbase + cdep * (1.0f + sw));
                cr = ch_read(cbase + cdep * (1.0f - sw));
                ch_fbs = cl;
                break;
            case FL_CHO_ROTARY: {          /* a horn going round: pitch and loudness, the sides opposite */
                float cw = fl_sin2pi(ch_ph + 0.25f);
                cl = ch_read(cbase + cdep * (1.0f + sw)) * (1.0f + 0.6f * cw);
                cr = ch_read(cbase + cdep * (1.0f - sw)) * (1.0f - 0.6f * cw);
                break;
            }
            default:                       /* CLASSIC: two taps swinging against each other */
                cl = ch_read(cbase + cdep * sw);
                cr = ch_read(cbase - cdep * sw);
                break;
            }
        }
        ch_w++;
        L[i] += cl * cs;
        R[i] += cr * cs;
        /* ---- delay ---- */
        if (dt == FL_DLY_PINGPONG) {
            xin[0] = 0.5f * (L[i] + R[i]) * ds;
            xin[1] = 0.0f;
        } else {
            xin[0] = L[i] * ds;
            xin[1] = R[i] * ds;
        }
        if (dt == FL_DLY_TAPE) {           /* the head wanders: slow wow, quick flutter */
            float d;
            wow_ph += 0.5f / SRF;
            flut_ph += 6.3f / SRF;
            if (wow_ph >= 1.0f)
                wow_ph -= 1.0f;
            if (flut_ph >= 1.0f)
                flut_ph -= 1.0f;
            d = (float)dlen + 0.002f * SRF * (1.0f + fl_sin2pi(wow_ph)) + 0.00015f * SRF * fl_sin2pi(flut_ph);
            dlo[0] = dl_read(0, d);
            dlo[1] = dl_read(1, d + 37.0f);
        } else if (dt == FL_DLY_REVERSE) { /* two grains, half a grain apart, each reading the last one backwards */
            uint32_t g;
            dlo[0] = dlo[1] = 0.0f;
            for (g = 0; g < 2u; g++) {
                uint32_t pg = (rev_p + g * (dlen / 2u)) % dlen;
                float w = fl_sin2pi(0.5f * (float)pg / (float)dlen);
                if (!pg)
                    rev_t0[g] = dl_w;
                w *= w;
                dlo[0] += dl_at(0, rev_t0[g] - 1u - pg) * w;
                dlo[1] += dl_at(1, rev_t0[g] - 1u - pg) * w;
            }
            if (++rev_p >= dlen)
                rev_p = 0;
        } else {
            dlo[0] = dl_at(0, dl_w - dlen);
            dlo[1] = dl_at(1, dl_w - dlen);
        }
        for (c = 0; c < 2u; c++)
            dl_lp[c] += (dlo[c] - dl_lp[c]) * lpk;
        {
            float w0, w1;
            if (dt == FL_DLY_PINGPONG) {   /* L feeds R feeds L */
                w0 = xin[0] + dl_lp[1] * fb;
                w1 = dl_lp[0] * fb;
            } else {
                w0 = xin[0] + dl_lp[0] * fb;
                w1 = xin[1] + dl_lp[1] * fb;
            }
            if (dt == FL_DLY_TAPE) {       /* the tape saturates */
                w0 = fl_sat(w0 * 1.4f) * 0.69f;   /* (under 1 small: the repeats still die) */
                w1 = fl_sat(w1 * 1.4f) * 0.69f;
            } else if (dt == FL_DLY_LOFI) {   /* 11 kHz, 7 bits, cut toward 0 (a quiet repeat ends, not hums) */
                if ((lofi_n++ & 3u) == 0u) {
                    lofi_hold[0] = (float)(int)(w0 * 64.0f) * (1.0f / 64.0f);
                    lofi_hold[1] = (float)(int)(w1 * 64.0f) * (1.0f / 64.0f);
                }
                w0 = lofi_hold[0];
                w1 = lofi_hold[1];
            }
            dl_buf[0][dl_w & (DL_N - 1u)] = to16(w0);
            dl_buf[1][dl_w & (DL_N - 1u)] = to16(w1);
        }
        dl_w++;
        L[i] += dlo[0];
        R[i] += dlo[1];
        /* ---- reverb: four combs and two allpasses a side (Schroeder / Moorer, as Freeverb) ---- */
        rin = 0.5f * (L[i] + R[i]) * rs * rgain;
        if (rt == FL_REV_SHIMMER)          /* its own tail an octave up, back in: the loop's gain ~0.45 at most */
            rin += sh_out * 0.11f * (1.0f - rfb);
        for (c = 0; c < 2u; c++) {
            float acc = 0.0f, a;
            for (k = 0; k < 4u; k++) {
                uint32_t ci = c * 4u + k, len = clen[k] + c * 23u;
                float y = rv_c[ci][rv_ci[ci]];
                rv_f[ci] = y * (1.0f - damp) + rv_f[ci] * damp;
                rv_c[ci][rv_ci[ci]] = rin + rv_f[ci] * rfb;
                if (++rv_ci[ci] >= len)
                    rv_ci[ci] = 0;
                acc += y;
            }
            a = acc;
            for (k = 0; k < 2u; k++) {
                uint32_t ai = c * 2u + k, len = RV_ALEN[k] + c * 23u;
                float b = rv_a[ai][rv_ai[ai]], y = b - a;
                rv_a[ai][rv_ai[ai]] = a + b * apg;
                if (++rv_ai[ai] >= len)
                    rv_ai[ai] = 0;
                a = y;
            }
            ro[c] = a;
        }
        if (rt == FL_REV_SHIMMER) {        /* octave up: two heads running at twice the speed, crossfaded */
            float da = sh_d, db = sh_d + (float)(SH_N / 2u), wa;
            sh_buf[sh_w & (SH_N - 1u)] = fl_sat(0.5f * (ro[0] + ro[1]));
            if (db >= (float)SH_N)
                db -= (float)SH_N;
            wa = 1.0f - fl_absf(2.0f * da / (float)SH_N - 1.0f);
            sh_out = sh_buf[(sh_w - (uint32_t)da) & (SH_N - 1u)] * wa +
                     sh_buf[(sh_w - (uint32_t)db) & (SH_N - 1u)] * (1.0f - wa);
            sh_w++;
            sh_d -= 1.0f;
            if (sh_d < 0.0f)
                sh_d += (float)SH_N;
            ro[0] += sh_out * 0.5f;
            ro[1] += sh_out * 0.5f;
        }
        L[i] += ro[0] * 3.0f;
        R[i] += ro[1] * 3.0f;
    }
}

/* --------------------------------------------------------------- render --- */
void fl_init(void)
{
    memset(vc, 0, sizeof vc);
    memset(ch_buf, 0, sizeof ch_buf);
    memset(dl_buf, 0, sizeof dl_buf);
    memset(rv_c, 0, sizeof rv_c);
    memset(rv_a, 0, sizeof rv_a);
    memset(rv_ci, 0, sizeof rv_ci);
    memset(rv_ai, 0, sizeof rv_ai);
    memset(rv_f, 0, sizeof rv_f);
    memset(sh_buf, 0, sizeof sh_buf);
    live.root = latched.root = loopsrc.root = cur_root = -1;
    nlive = nchord = nlast = 0;
    loop_state = 0;
    loop_n = 0;
    evq_r = evq_w = 0;
}

void fl_panic_now(void)
{
    int i;
    for (i = 0; i <= FL_MAX_VOICES; i++)
        vc[i].active = vc[i].gate = 0;
}

/* the LFO: its shape at its rate (free, or a length in beats), smoothed a little (no clicks off its steps) */
static float lfo_sh0, lfo_sh1, lfo_out;

static float lfo_next(const fl_sound_t *s, uint32_t m)
{
    float hz, x, ph;
    if (lfo_restart) {
        lfo_restart = 0;
        lfo_ph = 0.0f;
        lfo_sh0 = lfo_sh1;
        lfo_sh1 = (float)fl_rand() * (2.0f / 16777216.0f) - 1.0f;
    }
    hz = s->lfo_sync && s->lfo_sync < FL_NLFO_SYNC ? SRF / (beat_samples() * LFO_SYNC_BEATS[s->lfo_sync])
                                                   : 0.1f + (float)s->lfo_rate * (8.0f / 127.0f);
    lfo_ph += hz * (float)m / SRF;
    if (lfo_ph >= 1.0f) {                  /* a new cycle: a new random value */
        lfo_ph -= fl_floorf(lfo_ph);
        lfo_sh0 = lfo_sh1;
        lfo_sh1 = (float)fl_rand() * (2.0f / 16777216.0f) - 1.0f;
    }
    ph = lfo_ph;
    switch (s->lfo_shape) {
    case FL_LFO_TRI: x = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph; break;
    case FL_LFO_SAW_UP: x = 2.0f * ph - 1.0f; break;
    case FL_LFO_SAW_DOWN: x = 1.0f - 2.0f * ph; break;
    case FL_LFO_SQUARE: x = ph < 0.5f ? 1.0f : -1.0f; break;
    case FL_LFO_SH: x = lfo_sh1; break;
    case FL_LFO_SMOOTH: x = lfo_sh0 + (lfo_sh1 - lfo_sh0) * ph * ph * (3.0f - 2.0f * ph); break;
    default: x = fl_sin2pi(ph); break;
    }
    lfo_out += (x - lfo_out) * 0.3f;       /* ~2 ms */
    return lfo_out;
}

void fl_render(float *out, uint32_t n)
{
    static float L[SUB], R[SUB];
    uint32_t done = 0;
    while (evq_r != evq_w) {
        uint32_t r = evq_r % EVQ;
        handle(evq[r][0], evq[r][1], evq[r][2]);
        evq_r++;
        resolve();                         /* each event in turn: a quick root + chord button both count */
        loop_record_state();
    }
    if (!fl_params.hold && latched.root >= 0 && live.root < 0)
        latched.root = -1;
    while (done < n) {
        uint32_t m = n - done < SUB ? n - done : SUB, i;
        const fl_sound_t *s = &fl_params.sound[fl_params.preset];
        float lfo;
        int nact = 0;
        if (pend_left > 0) {
            pend_left -= (int32_t)m;
            if (pend_left <= 0) {
                live.mods = pend_mods;
                pend_left = 0;
            }
        }
        loop_advance(m);
        resolve();
        loop_record_state();
        /* the perform modes' clocks */
        if (cur_root >= 0) {
            int perf = fl_params.perf;
            if (perf == FL_PERF_STRUM) {
                strum_wait -= (int32_t)m;
                while (strum_i < nchord && strum_wait <= 0) {
                    voice_start(chord[strum_down ? nchord - 1 - strum_i : strum_i], 0.8f - 0.05f * (float)strum_i, -1);
                    strum_i++;
                    strum_wait += (int32_t)((0.005f + (float)fl_params.rate * (0.15f / 127.0f)) * SRF);
                }
            } else if (perf != FL_PERF_CHORD) {
                step_left -= (float)m;
                while (step_left <= 0.0f) {
                    fire_step();
                    step_left += step_len();
                }
            }
            if (fl_params.bass == 2) {     /* the bass pulses root / octave on the eighths */
                bass_left -= (float)m;
                if (bass_left <= 0.0f) {
                    bass_flip ^= 1;
                    bass_start(bass_note_of(cur_root) + (bass_flip ? 12 : 0));
                    bass_left += beat_samples() * 0.5f;
                }
            }
        }
        lfo = lfo_next(s, m);
        fl_view.lfo = (int8_t)(lfo * 127.0f);
        for (i = 0; i < m; i++)
            L[i] = R[i] = 0.0f;
        for (i = 0; i < FL_MAX_VOICES; i++)
            if (vc[i].active) {
                voice_render(&vc[i], (int)i, L, R, m, lfo);
                nact++;
            }
        fx(L, R, m);
        if (BASSV->active)                 /* the bass: dry, after the effects, centred */
            voice_render(BASSV, 0, L, R, m, 0.0f);
        click_render(L, R, m);
        for (i = 0; i < m; i++) {
            out[2u * (done + i)] = fl_sat(L[i] * 2.0f);   /* +6 dB, then the soft clip */
            out[2u * (done + i) + 1u] = fl_sat(R[i] * 2.0f);
        }
        fl_view.active_voices = (uint8_t)nact;
        done += m;
    }
    fl_view.loop_state = loop_state;
}
