/* FLORA engine checks on a computer: chord theory, voice leading, the player and a demo WAV.
 *   cc -std=c99 -O2 -DFLORA_TEST -I. host_test/test_engine.c flora_engine.c -o test_engine && ./test_engine out_dir */
#include "flora_engine.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void name_is(uint32_t mods, int root, int key, const char *want)
{
    char got[16];
    fl_chord_name(mods, root, key, got);
    CHECK(!strcmp(got, want), "name mods=%02x root=%d key=%d: got '%s' want '%s'", mods, root, key, got, want);
}

static void iv_is(uint32_t mods, int root, int key, const char *want)
{
    int8_t iv[8];
    char got[64] = "";
    int n = fl_chord_intervals(mods, root, key, iv), i;
    for (i = 0; i < n; i++)
        sprintf(got + strlen(got), "%s%d", i ? " " : "", iv[i]);
    CHECK(!strcmp(got, want), "iv mods=%02x root=%d: got '%s' want '%s'", mods, root, got, want);
}

/* ---- WAV ---- */
static FILE *wav;
static uint32_t wav_frames;
static void wav_open(const char *path)
{
    static const uint8_t hdr[44] = {0};
    wav = fopen(path, "wb");
    fwrite(hdr, 1, 44, wav);
    wav_frames = 0;
}
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static void wav_close(void)
{
    uint8_t h[44];
    uint32_t bytes = wav_frames * 4u;
    memcpy(h, "RIFF", 4); put32(h + 4, 36 + bytes); memcpy(h + 8, "WAVEfmt ", 8); put32(h + 16, 16);
    h[20] = 1; h[21] = 0; h[22] = 2; h[23] = 0; put32(h + 24, 44100); put32(h + 28, 44100 * 4); h[32] = 4; h[33] = 0;
    h[34] = 16; h[35] = 0; memcpy(h + 36, "data", 4); put32(h + 40, bytes);
    fseek(wav, 0, SEEK_SET);
    fwrite(h, 1, 44, wav);
    fclose(wav);
}

static float peak;
static int bad;
static double render_s;
static uint64_t rendered;
static void run(float seconds)             /* render in 256-frame blocks, as the FM-1 does */
{
    static float buf[512];
    int16_t pcm[512];
    uint32_t blocks = (uint32_t)(seconds * 44100.0f / 256.0f), b, i;
    for (b = 0; b < blocks; b++) {
        clock_t t0 = clock();
        fl_render(buf, 256);
        render_s += (double)(clock() - t0) / CLOCKS_PER_SEC;
        rendered += 256;
        for (i = 0; i < 512; i++) {
            float x = buf[i];
            if (x != x || x > 1.0001f || x < -1.0001f)
                bad++;
            if (fabsf(x) > peak)
                peak = fabsf(x);
            pcm[i] = (int16_t)(x * 32000.0f);
        }
        if (wav)
            fwrite(pcm, 2, 512, wav);
        wav_frames += 256;
    }
}

#define KEY_C4 60
static char played[16];                   /* the chord's name while it sounded */
static void play(int root, uint32_t mods, float len)
{
    int i;
    fl_post(FL_EV_MODS, 0, (uint8_t)mods);
    fl_post(FL_EV_ROOT_ON, (uint8_t)root, (uint8_t)mods);
    run(len * 0.9f);
    for (i = 0; i < 16; i++)
        played[i] = fl_view.name[i];
    fl_post(FL_EV_ROOT_OFF, (uint8_t)root, 0);
    fl_post(FL_EV_MODS, 0, 0);
    run(len * 0.1f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char path[512];

    /* ---- chord theory ---- */
    iv_is(0, 0, -1, "0 4 7");
    iv_is(FL_M_MIN, 9, -1, "0 3 7");
    iv_is(FL_M_MAJ | FL_M_M7, 0, -1, "0 4 7 11");
    iv_is(FL_M_MIN | FL_M_m7 | FL_M_9, 9, -1, "0 3 7 10 14");
    iv_is(FL_M_DIM | FL_M_6, 11, -1, "0 3 6 9");
    iv_is(FL_M_SUS | FL_M_m7, 7, -1, "0 5 7 10");
    iv_is(FL_M_MAJ | FL_M_MIN, 0, -1, "0 4 8");
    iv_is(0, 2, 0, "0 3 7");                       /* KEY C: D is minor */
    iv_is(0, 11, 0, "0 3 6");                      /* B diminished */
    iv_is(FL_M_m7, 0, 0, "0 4 7 11");              /* KEY C, a seventh on C: maj7 */
    iv_is(FL_M_M7, 7, 0, "0 4 7 10");              /* on G: dominant */
    iv_is(FL_M_MAJ, 2, 0, "0 4 7");                /* a button held wins over the key */
    name_is(0, 0, -1, "C");
    name_is(FL_M_MIN, 9, -1, "Am");
    name_is(FL_M_MAJ | FL_M_M7, 5, -1, "Fmaj7");
    name_is(FL_M_m7, 7, -1, "G7");
    name_is(FL_M_MIN | FL_M_m7 | FL_M_9, 2, -1, "Dm9");
    name_is(FL_M_DIM | FL_M_m7, 11, -1, "Bm7b5");
    name_is(FL_M_DIM | FL_M_6, 11, -1, "Bdim7");
    name_is(FL_M_SUS | FL_M_m7, 7, -1, "G7sus4");
    name_is(FL_M_6 | FL_M_9, 0, -1, "C6/9");
    name_is(FL_M_9, 0, -1, "Cadd9");
    name_is(FL_M_MAJ | FL_M_MIN, 8, -1, "Abaug");
    name_is(0, 4, 0, "Em");
    name_is(FL_M_m7, 11, 0, "Bm7b5");
    name_is(FL_M_m7 | FL_M_9, 4, 0, "Em7b9");

    /* ---- voice leading: C -> F -> G -> C stays near, moves little ---- */
    {
        int8_t iv[8];
        uint8_t prev[8], cur[8];
        int np = 0, n, k, roots[] = {0, 5, 7, 0, 9, 2, 7, 0};
        int maxmove = 0;
        for (k = 0; k < 8; k++) {
            int nn = fl_chord_intervals(k == 4 || k == 5 ? FL_M_MIN : 0, roots[k], -1, iv), sum = 0, j, mv = 0;
            n = fl_voice_chord(iv, nn, roots[k], 62, FL_VOICING_CLOSE, prev, np, cur);
            CHECK(n == 3, "voicing count %d", n);
            for (j = 0; j < n; j++)
                sum += cur[j];
            CHECK(abs(sum / n - 62) <= 7, "voicing drifts: mean %d", sum / n);
            if (np) {
                for (j = 0; j < n; j++) {
                    int d = 99, q;
                    for (q = 0; q < np; q++)
                        d = abs(cur[j] - prev[q]) < d ? abs(cur[j] - prev[q]) : d;
                    mv += d;
                }
                if (mv > maxmove)
                    maxmove = mv;
            }
            memcpy(prev, cur, (size_t)n);
            np = n;
        }
        CHECK(maxmove <= 6, "voice leading moves %d semitones in total at worst", maxmove);
        printf("voice leading: worst total move %d semitones\n", maxmove);
    }

    /* ---- the player: a demo through every sound and mode ---- */
    fl_defaults(&fl_params);
    CHECK(fl_params_valid(&fl_params), "defaults invalid");
    fl_init();
    snprintf(path, sizeof path, "%s/flora_demo.wav", dir);
    wav_open(path);
    {
        static const struct { int root; uint32_t mods; } PROG[4] = {
            {KEY_C4 + 5, FL_M_MAJ | FL_M_M7},              /* Fmaj7 */
            {KEY_C4 + 4, FL_M_MIN | FL_M_m7},              /* Em7 */
            {KEY_C4 + 2, FL_M_MIN | FL_M_m7 | FL_M_9},     /* Dm9 */
            {KEY_C4, FL_M_MAJ | FL_M_M7 | FL_M_9},         /* Cmaj9 */
        };
        static const uint8_t PERF_FOR[8] = {FL_PERF_CHORD, FL_PERF_STRUM, FL_PERF_PATTERN, FL_PERF_UP,
                                                      FL_PERF_UPDOWN, FL_PERF_CHORD, FL_PERF_CHORD, FL_PERF_RANDOM};
        int p, c;
        for (p = 0; p < FL_NPRESETS; p++) {
            fl_params.preset = (uint8_t)p;
            fl_params.perf = PERF_FOR[p % 8];
            fl_params.bass_type = (uint8_t)(p % FL_NBASS);
            fl_params.rate = p == 2 ? 40 : 64;
            fl_params.voicing = (uint8_t)(p % FL_NVOICING);
            fl_params.bass = p == 3 ? 2 : 1;
            for (c = 0; c < 4; c++) {
                play(PROG[c].root, PROG[c].mods, 1.25f);
                {
                    static const char *const WANT[4] = {"Fmaj7", "Em7", "Dm9", "Cmaj9"};
                    CHECK(!strcmp(played, WANT[c]), "progression: '%s' want '%s'", played, WANT[c]);
                }
            }
            run(0.8f);
        }
    }
    /* hold + looper: record two chords, play the loop back */
    fl_params.preset = 0;
    fl_params.perf = FL_PERF_CHORD;
    fl_params.hold = 1;
    fl_post(FL_EV_LOOP_REC, 0, 0);
    run(0.05f);
    CHECK(fl_view.loop_state == 1, "loop not recording");
    play(KEY_C4 + 9, FL_M_MIN | FL_M_m7, 1.25f);   /* Am7, 2 beats at 96 */
    play(KEY_C4 + 2, FL_M_MAJ | FL_M_m7, 1.25f);   /* D7 */
    fl_post(FL_EV_LOOP_REC, 0, 0);
    run(0.05f);
    CHECK(fl_view.loop_state == 2, "loop not playing: %d", fl_view.loop_state);
    CHECK(fl_view.loop_beats == 4, "loop beats %d, want 4", fl_view.loop_beats);
    {
        int saw_am = 0, saw_d = 0, k;
        for (k = 0; k < 60; k++) {
            run(0.1f);
            if (!strcmp((const char *)fl_view.name, "Am7"))
                saw_am = 1;
            if (!strcmp((const char *)fl_view.name, "D7"))
                saw_d = 1;
        }
        CHECK(saw_am && saw_d, "loop did not replay both chords (%d %d)", saw_am, saw_d);
    }
    fl_post(FL_EV_LOOP_PLAY, 0, 0);
    run(0.1f);
    CHECK(fl_view.loop_state == 3, "loop not stopped");
    /* hold: the last live chord keeps sounding */
    CHECK(fl_view.nnotes > 0, "hold: nothing sounds");
    fl_params.hold = 0;
    fl_post(FL_EV_HOLD_OFF, 0, 0);
    run(2.5f);
    CHECK(fl_view.nnotes == 0, "hold off: still a chord");
    CHECK(fl_view.active_voices == 0, "voices still sounding: %d", fl_view.active_voices);
    /* chord buttons let go just before the root: the chord does not change at the release */
    {
        uint32_t serial;
        fl_post(FL_EV_MODS, 0, FL_M_MIN);
        fl_post(FL_EV_ROOT_ON, KEY_C4 + 9, FL_M_MIN);
        run(0.3f);
        serial = fl_view.serial;
        fl_post(FL_EV_MODS, 0, 0);
        run(0.02f);
        fl_post(FL_EV_ROOT_OFF, KEY_C4 + 9, 0);
        run(0.02f);
        CHECK(fl_view.serial == serial + 1, "chord changed on the button's release (%u -> %u)", serial, fl_view.serial);
        run(1.0f);
    }
    wav_close();
    wav = 0;

    /* cost: every voice busy, the heaviest sound */
    fl_params.preset = 6;
    fl_params.perf = FL_PERF_CHORD;
    render_s = 0;
    rendered = 0;
    fl_post(FL_EV_ROOT_ON, KEY_C4, FL_M_MAJ | FL_M_M7 | FL_M_9 | FL_M_6);
    run(5.0f);
    printf("render cost here: %.2f%% of real time (strings, %d voices)\n",
           100.0 * render_s / ((double)rendered / 44100.0), fl_view.active_voices);

    /* every effect type with everything at most: finite, and with short repeats dying away (nothing stuck) */
    {
        static float sb[2 * 256];
        int ct, dt, rt, b, j, sbad = 0, stuck = 0;
        for (ct = 0; ct < FL_NCHO; ct++)
            for (dt = 0; dt < FL_NDLY; dt++)
                for (rt = 0; rt < FL_NREV; rt++) {
                    fl_sound_t *sd;
                    float ms = 0.0f;
                    fl_defaults(&fl_params);
                    fl_init();
                    fl_params.space = 127;
                    fl_params.bpm = 240;
                    fl_params.bass_type = (uint8_t)((ct + dt + rt) % FL_NBASS);
                    sd = &fl_params.sound[0];
                    sd->cho_type = (uint8_t)ct;
                    sd->dly_type = (uint8_t)dt;
                    sd->rev_type = (uint8_t)rt;
                    sd->chorus = sd->delay = sd->reverb = sd->cho_depth = sd->dly_fb = 127;
                    sd->rev_size = 100;
                    sd->dly_time = 0;
                    fl_post(FL_EV_ROOT_ON, KEY_C4, FL_M_MAJ | FL_M_M7);
                    for (b = 0; b < 2400; b++) {      /* 14 s: 2 held, then 12 to die away */
                        if (b == 350)
                            fl_post(FL_EV_ROOT_OFF, KEY_C4, 0);
                        fl_render(sb, 256);
                        for (j = 0; j < 512; j++) {
                            if (!(sb[j] == sb[j]) || fabsf(sb[j]) > 1.0001f)
                                sbad++;
                            if (b >= 2300)
                                ms += sb[j] * sb[j];
                        }
                    }
                    if (sqrtf(ms / (100.0f * 512.0f)) > 0.05f) {
                        stuck++;
                        printf("  still sounding: chorus %d delay %d reverb %d\n", ct, dt, rt);
                    }
                }
        CHECK(sbad == 0, "effects at their extremes: %d samples NaN or out of range", sbad);
        CHECK(stuck == 0, "effects at their extremes: %d never die away", stuck);
        printf("effects: %d types x types x types at their extremes, finite and dying away\n", FL_NCHO * FL_NDLY * FL_NREV);
    }

    /* 0.6: every LFO shape and sync with every target at most, on every engine, with sub and noise: finite */
    {
        static float sb[2 * 256];
        int sh, en, b, j, sbad = 0;
        float pk = 0.0f;
        for (sh = 0; sh < FL_NLFO; sh++)
            for (en = 0; en < 4; en++) {
                fl_sound_t *sd;
                fl_defaults(&fl_params);
                fl_init();
                sd = &fl_params.sound[0];
                sd->engine = (uint8_t)en;
                sd->wave = (uint8_t)(sh % 3 < (en == 1 ? 3 : en == 3 ? 2 : 1) ? sh % 3 : 0);
                sd->lfo_shape = (uint8_t)sh;
                sd->lfo_sync = (uint8_t)(sh + en) % FL_NLFO_SYNC;
                sd->lfo_retrig = (uint8_t)(sh & 1);
                sd->lfo_fade = (uint8_t)(sh * 20);
                sd->vib = sd->lfo_filter = sd->lfo_trem = sd->lfo_pan = sd->lfo_timbre = sd->drift = 127;
                sd->sub = sd->noise = sd->reso = 127;
                sd->f_attack = 60;
                sd->f_sustain = 100;
                sd->lfo_rate = 127;
                fl_params.perf = (uint8_t)(sh % FL_NPERF);
                fl_params.arp_range = (uint8_t)(1 + sh % 4);
                fl_params.strum_dir = (uint8_t)(sh % 3);
                fl_params.humanize = 127;
                fl_params.accent = 127;
                fl_params.transpose = (int8_t)(sh - 3);
                fl_params.tune = 50;
                fl_post(FL_EV_ROOT_ON, KEY_C4, FL_M_MAJ | FL_M_M7 | FL_M_9);
                for (b = 0; b < 300; b++) {
                    if (b == 200)
                        fl_post(FL_EV_ROOT_OFF, KEY_C4, 0);
                    fl_render(sb, 256);
                    for (j = 0; j < 512; j++) {
                        if (!(sb[j] == sb[j]) || fabsf(sb[j]) > 1.0001f)
                            sbad++;
                        if (fabsf(sb[j]) > pk)
                            pk = fabsf(sb[j]);
                    }
                }
            }
        CHECK(sbad == 0, "LFO at its extremes: %d samples NaN or out of range", sbad);
        CHECK(pk > 0.01f, "LFO at its extremes: silence");
        printf("lfo: %d shapes x 4 engines, every target at most: finite (peak %.3f)\n", FL_NLFO, pk);
    }

    /* 0.6: the key's mode, AUTO 7TH, TRANSPOSE, the bass's octave, the arp's range, an outside Start */
    fl_defaults(&fl_params);
    fl_init();
    fl_params.key = 9;                     /* A minor: the relative of C major */
    fl_params.scale = 5;
    CHECK(fl_key_major(9, 5) == 0, "A minor's major: %d", fl_key_major(9, 5));
    CHECK(fl_key_major(2, 1) == 0, "D dorian's major: %d", fl_key_major(2, 1));
    play(69, 0, 0.3f);
    CHECK(!strcmp(played, "Am"), "A in A minor: '%s'", played);
    play(71, 0, 0.3f);
    CHECK(!strcmp(played, "Bdim"), "B in A minor: '%s'", played);
    fl_params.auto7 = 1;
    play(69, 0, 0.3f);
    CHECK(!strcmp(played, "Am7"), "AUTO 7TH, A in A minor: '%s'", played);
    play(65, 0, 0.3f);
    CHECK(!strcmp(played, "Fmaj7"), "AUTO 7TH, F in A minor: '%s'", played);
    play(69, FL_M_MAJ, 0.3f);
    CHECK(!strcmp(played, "A"), "AUTO 7TH with MAJ held: '%s'", played);
    fl_params.auto7 = 0;
    fl_params.key = -1;
    fl_params.transpose = 2;
    play(60, FL_M_MAJ, 0.3f);
    CHECK(!strcmp(played, "D"), "TRANSPOSE +2 on C: '%s'", played);
    fl_params.transpose = 0;
    fl_params.bass_oct = 1;
    fl_post(FL_EV_ROOT_ON, 60, FL_M_MAJ);
    run(0.1f);
    CHECK(fl_view.bass_note == 48, "BASS OCT +1: bass %d, want 48", fl_view.bass_note);
    fl_post(FL_EV_ROOT_OFF, 60, 0);
    run(0.2f);
    fl_params.bass_oct = 0;
    fl_ext_bpm = 150.0f;                   /* an outside clock: its tempo, and Start from the top */
    fl_post(FL_EV_LOOP_REC, 0, 0);
    play(60, FL_M_MAJ, 0.5f);
    play(62, FL_M_MIN, 0.5f);
    fl_post(FL_EV_LOOP_REC, 0, 0);
    run(0.05f);
    CHECK(fl_view.loop_state == 2, "loop at an outside tempo: state %d", fl_view.loop_state);
    CHECK(fl_view.loop_beats == 2 || fl_view.loop_beats == 3, "loop at 150 BPM: %d beats", fl_view.loop_beats);
    fl_post(FL_EV_SYNC_STOP, 0, 0);
    run(0.05f);
    CHECK(fl_view.loop_state == 3, "outside Stop: state %d", fl_view.loop_state);
    fl_post(FL_EV_SYNC_START, 0, 0);
    run(0.02f);
    CHECK(fl_view.loop_state == 2 && fl_view.loop_pos < 60, "outside Start: state %d at %d", fl_view.loop_state,
          fl_view.loop_pos);
    fl_post(FL_EV_LOOP_CLEAR, 0, 0);
    fl_ext_bpm = 0.0f;
    CHECK(bad == 0, "%d samples NaN or out of range", bad);
    printf("peak %.3f, %s\n", peak, path);
    printf(fails ? "%d FAILED\n" : "all checks passed\n", fails);
    return fails != 0;
}
