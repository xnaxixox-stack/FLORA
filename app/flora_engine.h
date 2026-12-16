/* SPDX-License-Identifier: MPL-2.0 */
/* FLORA: a chord machine for the M-VAVE FM-1 (fm1-base firmware).
 * The engine: chord theory, voice leading, perform modes (strum, arps, patterns), a chord looper, a polyphonic
 * synth with a separate bass voice, and chorus / delay / reverb. Plain C99 with floats only (no double), no
 * platform calls: the app (app.c) feeds it events from the main loop and calls fl_render from the audio interrupt.
 *
 * Threads: fl_post() is called by ONE producer (the main loop); everything else that changes engine state runs in
 * fl_render (the audio interrupt). The parameter block (fl_params) is plain data the UI writes and the render reads
 * once a sub-block: a torn read of a byte is harmless. */
#ifndef FLORA_ENGINE_H
#define FLORA_ENGINE_H
#include <stdint.h>

#define FL_SR 44100
#define FL_MAX_VOICES 10
#define FL_MAX_CHORD 7

/* the chord buttons (the eight lowest keys of the FM-1) as bits of a modifier mask */
enum {
    FL_M_DIM = 1u << 0,
    FL_M_MIN = 1u << 1,
    FL_M_MAJ = 1u << 2,
    FL_M_SUS = 1u << 3,
    FL_M_6 = 1u << 4,
    FL_M_m7 = 1u << 5,
    FL_M_M7 = 1u << 6,
    FL_M_9 = 1u << 7,
};

enum { FL_PERF_CHORD, FL_PERF_STRUM, FL_PERF_UP, FL_PERF_DOWN, FL_PERF_UPDOWN, FL_PERF_RANDOM, FL_PERF_PATTERN,
       FL_NPERF };
enum { FL_VOICING_CLOSE, FL_VOICING_OPEN, FL_VOICING_DROP2, FL_VOICING_SPREAD, FL_NVOICING };
enum { FL_ENG_VA, FL_ENG_FM, FL_ENG_REED, FL_ENG_ORGAN };
enum { FL_NPRESETS = 8 };

/* one sound: every value 0..127 unless said otherwise, so the UI edits them all the same way */
typedef struct {
    uint8_t engine;       /* FL_ENG_* */
    uint8_t wave;         /* VA: 0 saw, 1 square, 2 saw+square; FM: ratio index; ORGAN: drawbar set */
    uint8_t detune;       /* VA: second oscillator's detune; FM: mod index; REED: bark */
    uint8_t cutoff;
    uint8_t reso;
    uint8_t env_amt;      /* filter envelope (VA), index decay (FM) */
    uint8_t attack, decay, sustain, release;
    uint8_t vib;          /* vibrato depth */
    uint8_t lfo_filter;   /* LFO to the cutoff (VA), tremolo (REED, ORGAN) */
    uint8_t lfo_rate;
    uint8_t chorus, delay, reverb;
    uint8_t level;
    uint8_t rsv[3];
} fl_sound_t;

typedef struct {
    uint8_t preset;       /* 0 .. FL_NPRESETS-1 */
    uint8_t perf;         /* FL_PERF_* */
    uint8_t rate;         /* strum time / arp division / pattern number, 0..127 */
    uint8_t voicing;      /* FL_VOICING_* */
    int8_t octave;        /* -2 .. +2 */
    int8_t key;           /* -1 off, 0..11 = C..B major: the quality follows the key's chords when none is held */
    uint8_t bpm;          /* 40 .. 240 */
    uint8_t hold;         /* latch: a chord sounds until the next one */
    uint8_t bass;         /* 0 off, 1 root, 2 root + octave pulse */
    uint8_t bass_level;
    int8_t tone;          /* -64 .. +63: added to the cutoff */
    uint8_t space;        /* scales the sound's chorus / delay / reverb sends, 64 = as the sound says */
    uint8_t midi_out;     /* the notes played also go out over MIDI */
    uint8_t gate;         /* arp / pattern note length: 0 auto, 1..127 short .. long */
    uint8_t swing;        /* 0..127: the off steps of an arp / pattern later */
    uint8_t loop_len;     /* the looper's length: 0 free (rounded to beats), 1..4 = 1, 2, 4, 8 bars */
    fl_sound_t sound[FL_NPRESETS];
    /* added in 0.3 (older saves end before here: zeros) */
    uint8_t click;        /* metronome level, 0 off */
    uint8_t midi_ch;      /* MIDI out channel, 0..15 */
    uint8_t rsv2[6];
} fl_params_t;

extern fl_params_t fl_params;
extern const fl_sound_t FL_FACTORY[FL_NPRESETS];
extern const char *const FL_PRESET_NAME[FL_NPRESETS];
extern const char *const FL_PERF_NAME[FL_NPERF];
extern const char *const FL_VOICING_NAME[FL_NVOICING];
extern const char *const FL_LOOP_LEN_NAME[5];
extern const uint16_t FL_PATTERNS[8];      /* the rhythm patterns: 16 steps, bit 0 first */

void fl_defaults(fl_params_t *p);        /* the factory settings */
int fl_params_valid(const fl_params_t *p);

/* events from the main loop (one producer) */
enum { FL_EV_ROOT_ON, FL_EV_ROOT_OFF, FL_EV_MODS, FL_EV_PANIC, FL_EV_LOOP_REC, FL_EV_LOOP_PLAY, FL_EV_LOOP_CLEAR,
       FL_EV_HOLD_OFF };
void fl_post(uint8_t type, uint8_t a, uint8_t b);

/* the audio: n stereo frames into out (interleaved floats, about -1..1) */
void fl_init(void);
void fl_render(float *out, uint32_t n);
void fl_panic_now(void);                 /* silence at once (before a flash write) */

/* MIDI out hook: the app's sender (status, data1, data2); 0 = none */
extern void (*fl_midi_hook)(uint8_t st, uint8_t d1, uint8_t d2);

/* what the screen shows (written by the render, read by the UI) */
typedef struct {
    char name[16];                       /* the chord's name, "" when none sounds */
    uint8_t notes[FL_MAX_CHORD];         /* its voicing, MIDI notes */
    uint8_t nnotes;
    uint8_t bass_note;                   /* 0 none */
    uint8_t loop_state;                  /* 0 empty, 1 recording, 2 playing, 3 stopped */
    uint8_t loop_beats;                  /* the loop's length in beats (0 while it records) */
    uint16_t loop_pos;                   /* where it is: 0..1023 of the loop */
    uint8_t step;                        /* the arp / pattern step, for a light */
    uint8_t active_voices;
    uint32_t serial;                     /* +1 at each change of the chord */
} fl_view_t;
extern volatile fl_view_t fl_view;

/* chord theory, pure (also for tests): the intervals of a chord over its root, sorted, from a modifier mask and,
 * with key >= 0 and no quality held, the key's own chord on that root. Returns the count. */
int fl_chord_intervals(uint32_t mods, int root_pc, int key, int8_t *iv);
void fl_chord_name(uint32_t mods, int root_pc, int key, char *out);   /* out: 16 bytes */
/* a voicing of root_pc's chord near center, led from the previous chord (prev, nprev; nprev 0: none) */
int fl_voice_chord(const int8_t *iv, int n, int root_pc, int center, int voicing, const uint8_t *prev, int nprev,
                   uint8_t *out);

#endif
