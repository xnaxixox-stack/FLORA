/* A stand-in for fm1-base's platform, just enough to compile app.c and drive its input on a computer (no screen):
 *   cc -std=c99 -DFLORA_TEST -DPLAT_HOST -I. -Ihost_test host_test/stub_app.c flora_engine.c -lm */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
/* plat.h's part */
enum { B_FX, B_SEL, B_ENV, B_LFO, B_EDIT, B_GLO, B_HOME, B_SAVE, B_ARP, B_SEQ, B_PLAY, B_REC, B_OCTDN, B_OCTUP, NB };
enum { EN_SELECT, EN_ALGO, EN_PRESET, EN_K1, EN_K2, EN_K3, EN_K4, NE };
#define NKEYS 27
#define LED_PLAY_GREEN (1u << NB)
#define TO_USB 1u
static inline int32_t clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static uint32_t now_ms, keys, btns, master = 4096;
static int32_t enc[NE];
static uint32_t midi_out_n, store_n;
static unsigned char store[4096];
static int store_len = -1;
uint32_t plat_ms(void) { return now_ms; }
uint32_t plat_keys(void) { return keys; }
uint32_t plat_buttons(void) { return btns; }
int32_t plat_enc(int r) { int32_t e = enc[r]; enc[r] = 0; return e; }
void plat_lights(uint32_t a, uint32_t b, uint32_t c, uint32_t d, int g) { (void)a; (void)b; (void)c; (void)d; (void)g; }
void plat_lights_mid(uint32_t a, uint32_t b) { (void)a; (void)b; }
int plat_midi_in(uint32_t *p, int *port) { (void)p; (void)port; return 0; }
void plat_midi_send(uint32_t p, uint32_t to) { (void)p; (void)to; midi_out_n++; }
int plat_store_load(uint32_t o, void *d, uint32_t max) { (void)o; if (store_len < 0 || (uint32_t)store_len > max) return -1; memcpy(d, store, (size_t)store_len); return store_len; }
int plat_store_save(uint32_t o, const void *s, uint32_t len) { (void)o; memcpy(store, s, len); store_len = (int)len; store_n++; return 0; }
/* gfx.c's part, drawn for real: shapes into a 240 x 240 frame, the text kept as a list that
 * host_test/shot.py sets in the FM-1's own fonts (Barlow Semi Condensed) */
typedef struct { int h, px, face; } felucca_font_t;     /* face: 0 SemiBold, 1 Medium, 2 Bold */
static const felucca_font_t FONT_XS = {15, 12, 0}, FONT_S = {16, 15, 1}, FONT_B = {16, 15, 2}, FONT_L = {32, 31, 2};
#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define C_BLACK 0u
#define C_WHITE 0xFFFFu
#define C_LINE RGB(34, 34, 40)
#define C_DIM RGB(74, 74, 82)
#define C_GRAY RGB(150, 150, 158)
#define C_AMB RGB(232, 136, 30)
#define C_HI RGB(255, 184, 70)
static uint16_t fb[240 * 240], cvb[240 * 144];
static int32_t cw, ch;
static uint32_t draws;
typedef struct { int x, y, face, px; uint16_t c; char s[48]; } txt_t;
static txt_t txt[512], ctxt[128];
static int ntxt, nctxt;
static void cv_begin(uint32_t w, uint32_t h, uint16_t bg)
{
    int32_t i;
    cw = (int32_t)w;
    ch = (int32_t)h;
    for (i = 0; i < cw * ch; i++)
        cvb[i] = bg;
    nctxt = 0;
}
static inline void cv_pset(int32_t x, int32_t y, uint16_t c)
{
    if (x >= 0 && y >= 0 && x < cw && y < ch)
        cvb[y * cw + x] = c;
}
static void cv_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    int32_t i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++)
            cv_pset(i, j, c);
}
static void cv_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c)
{
    int32_t dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
    for (;;) {
        cv_pset(x0, y0, c);
        if (x0 == x1 && y0 == y1)
            break;
        int32_t e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}
static int32_t text_w(const felucca_font_t *f, const char *s)   /* about Barlow Semi Condensed's advances */
{
    float w = 0;
    for (; *s; s++)
        w += (*s == ' ' ? 0.22f : *s == 'I' || *s == '1' || *s == '/' ? 0.3f : *s >= 'a' && *s <= 'z' ? 0.47f
              : *s == 'M' || *s == 'W' ? 0.7f : 0.53f) * (float)f->px;
    return (int32_t)(w + 0.5f);
}
static int32_t cv_text(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    if (nctxt < 128) {
        txt_t *t = &ctxt[nctxt++];
        t->x = x; t->y = y; t->face = f->face; t->px = f->px; t->c = c;
        strncpy(t->s, s, 47); t->s[47] = 0;
    }
    return x + text_w(f, s);
}
static void cv_blit(uint32_t x, uint32_t y)
{
    int32_t i, j, k = 0;
    for (j = 0; j < ch; j++)
        for (i = 0; i < cw; i++)
            fb[(j + (int32_t)y) * 240 + i + (int32_t)x] = cvb[j * cw + i];
    for (i = 0; i < ntxt; i++)           /* the strip's old text goes */
        if (!(txt[i].y >= (int)y && txt[i].y < (int)y + ch && txt[i].x >= (int)x - 40 && txt[i].x < (int)x + cw))
            txt[k++] = txt[i];
    ntxt = k;
    for (i = 0; i < nctxt && ntxt < 512; i++) {
        txt[ntxt] = ctxt[i];
        txt[ntxt].x += (int)x;
        txt[ntxt].y += (int)y;
        ntxt++;
    }
    draws++;
}
static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static const char *shot_dir;
static void shot(const char *name)       /* the frame (RGB565, raw) and its text, for host_test/shot.py */
{
    char p[512];
    FILE *f;
    int i;
    if (!shot_dir)
        return;
    snprintf(p, sizeof p, "%s/%s.raw", shot_dir, name);
    f = fopen(p, "wb");
    fwrite(fb, 2, 240 * 240, f);
    fclose(f);
    snprintf(p, sizeof p, "%s/%s.txt", shot_dir, name);
    f = fopen(p, "w");
    for (i = 0; i < ntxt; i++)
        fprintf(f, "%d\t%d\t%d\t%d\t%u\t%s\n", txt[i].x, txt[i].y, txt[i].face, txt[i].px, txt[i].c, txt[i].s);
    fclose(f);
}
/* announce.c's part */
#define ANN_NOW 1u
static char said[64];
static int ann_on(void) { return 1; }
static void ann_say(const char *a, const char *b, uint32_t f) { (void)b; (void)f; strncpy(said, a, 63); }
static int ann_where(void) { return 0; }
static void ann_tick(uint32_t t) { (void)t; }
#include "app.h"
#include "app.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void step(int ms)                  /* the main loop at 60 Hz, the render in step */
{
    static int32_t lr[2 * 256];
    int i;
    for (i = 0; i < ms; i += 6) {
        now_ms += 6;
        app_render(lr, 256, master);
        if (i % 17 < 6)
            app_frame();
        else
            app_input_only();
    }
}
static void expect(const char *w, int want)
{
    int got = -999;
    app_expect(w, &got);
    CHECK(got == want, "expect %s %d, got %d", w, want, got);
}
static void tap(int b) { btns |= 1u << b; step(40); btns &= ~(1u << b); step(40); }

int main(int argc, char **argv)
{
    shot_dir = argc > 1 ? argv[1] : 0;   /* screenshots there (host_test/shot.py makes the PNGs) */
    app_init();
    app_ui_init();
    step(1000);
    expect("splash", 1);                  /* the flower, opening */
    shot("splash");
    step(2000);
    expect("splash", 0);                  /* done by itself */
    app_ui_init();
    step(100);
    expect("splash", 1);
    /* MIN (key 1) + A4 (key 16): A minor, 3 notes, near the middle */
    keys = 1u << 1;
    step(20);
    expect("splash", 0);                  /* a key ends it */
    keys |= 1u << 16;
    step(50);
    expect("notes", 3);
    CHECK(!strcmp((const char *)fl_view.name, "Am"), "chord '%s'", fl_view.name);
    CHECK(midi_out_n >= 4, "no MIDI out (%u)", midi_out_n);
    /* + m7 (key 5): Am7 at once */
    keys |= 1u << 5;
    step(30);
    CHECK(!strcmp((const char *)fl_view.name, "Am7"), "chord '%s'", fl_view.name);
    step(1500);                           /* (the message gone) */
    shot("play");
    /* the pages: one press enters, the same again leaves; HOME leaves too */
    tap(B_ENV);
    expect("page", 2);
    step(1500);
    shot("env");
    tap(B_LFO);
    expect("page", 3);
    step(1500);
    shot("lfo");
    tap(B_EDIT);
    expect("page", 4);
    step(1500);
    shot("edit");
    tap(B_FX);
    expect("page", 1);
    step(1500);
    shot("fx");
    /* FX again: each effect in turn, K1 its type; then back to PLAY */
    tap(B_FX);
    expect("page", 10);
    enc[EN_K1] = 1;
    step(60);
    expect("chotype", 1);
    step(1500);
    shot("chorus");
    tap(B_FX);
    expect("page", 11);
    enc[EN_K1] = 1;
    step(60);
    expect("dlytype", 1);
    enc[EN_K3] = -1;
    step(60);
    CHECK(set.p.sound[set.p.preset].dly_time == 2, "delay time %d", set.p.sound[set.p.preset].dly_time);
    step(1500);
    shot("delay");
    tap(B_FX);
    expect("page", 12);
    enc[EN_K1] = 4;
    step(60);
    expect("revtype", 1);                 /* (one a turn, however far) */
    step(1500);
    shot("reverb");
    tap(B_FX);
    expect("page", 13);
    enc[EN_K1] = 1;
    step(60);
    expect("basstype", 1);
    step(1500);
    shot("bass");
    tap(B_FX);
    expect("page", 0);
    tap(B_FX);
    tap(B_HOME);
    expect("page", 0);
    expect("notes", 4);                   /* HOME off a page: back to PLAY, the chord still sounds */
    keys = 0;
    step(400);
    expect("notes", 0);
    /* KEY C (SELECT +1), no button: D is minor */
    enc[EN_SELECT] = 1;
    step(30);
    expect("key", 0);
    keys = 1u << 9;                       /* D4 */
    step(30);
    CHECK(!strcmp((const char *)fl_view.name, "Dm"), "key mode chord '%s'", fl_view.name);
    keys = 0;
    step(300);
    /* ARP: its page; K1 the mode, K4 hold */
    tap(B_ARP);
    expect("page", 5);
    enc[EN_K1] = 1;
    step(60);
    enc[EN_K1] = 1;
    step(60);
    expect("perf", 2);
    enc[EN_K4] = 1;
    step(60);
    expect("hold", 1);
    enc[EN_K3] = 30;
    step(60);
    CHECK(set.p.gate == 30, "gate %d", set.p.gate);
    keys = (1u << 5) | (1u << 16);        /* Am7, arpeggiated */
    step(700);
    keys = 0;
    step(1500);
    shot("arp");
    enc[EN_K1] = -1;
    step(60);
    expect("perf", 1);
    tap(B_ARP);
    expect("page", 0);
    /* SEQ: tempo, swing, length, click */
    tap(B_SEQ);
    expect("page", 6);
    enc[EN_K2] = 40;
    step(60);
    enc[EN_K3] = 1;
    step(60);
    expect("looplen", 1);
    enc[EN_K4] = 20;
    step(60);
    expect("click", 20);
    step(1500);
    shot("seq");
    enc[EN_K3] = -1;                      /* (free length for the looper below) */
    step(60);
    expect("looplen", 0);
    tap(B_SEQ);
    expect("page", 0);
    /* SEL: the key's page */
    tap(B_SEL);
    expect("page", 7);
    step(1500);
    shot("key");
    tap(B_HOME);
    /* GLO: MIDI */
    tap(B_GLO);
    expect("page", 8);
    enc[EN_K2] = 1;
    step(60);
    expect("midich", 1);
    step(1500);
    shot("glo");
    tap(B_GLO);
    /* OCT+ */
    tap(B_OCTUP);
    expect("octave", 1);
    keys = 1u << 19;                      /* C5 */
    step(200);
    keys = 0;
    step(500);
    expect("notes", 3);                   /* held */
    /* a page: ENV held, K1 turned -> the sound's attack */
    {
        uint8_t a0 = set.p.sound[set.p.preset].attack;
        tap(B_ENV);                       /* pressed and let go: the page stays */
        enc[EN_K1] = 3;
        step(20);
        CHECK(set.p.sound[set.p.preset].attack == a0 + 3, "attack %d -> %d", a0, set.p.sound[set.p.preset].attack);
        tap(B_ENV);
        expect("page", 0);
    }
    /* the looper from the panel */
    tap(B_REC);
    expect("loop", 1);
    keys = (1u << 2) | (1u << 12);        /* MAJ + F4 */
    step(1200);
    keys = 0;
    step(50);
    keys = (1u << 2) | (1u << 14);        /* MAJ + G4 */
    step(1200);
    keys = 0;
    tap(B_REC);
    step(50);
    expect("loop", 2);
    tap(B_PLAY);
    expect("loop", 3);
    btns |= 1u << B_REC;                  /* held: cleared */
    step(1100);
    btns = 0;
    step(50);
    expect("loop", 0);
    /* a set length: the loop closes itself after a bar */
    tap(B_SEQ);
    enc[EN_K3] = 1;
    step(60);
    tap(B_SEQ);
    tap(B_REC);
    keys = (1u << 2) | (1u << 12);
    step(2700);                           /* a bar at 96: 2.5 s */
    keys = 0;
    step(50);
    expect("loop", 2);
    CHECK(fl_view.loop_beats == 4, "loop beats %d", fl_view.loop_beats);
    btns |= 1u << B_REC;
    step(1100);
    btns = 0;
    step(50);
    /* SAVE: its page first; K4 all the way: the sound as it came; SAVE again stores */
    expect("dirty", 1);
    tap(B_SAVE);
    expect("page", 9);
    expect("dirty", 1);
    CHECK(store_n == 0, "stored on entering SAVE");
    CHECK(sound_changed(set.p.preset), "the attack edit not seen");
    enc[EN_K4] = 10;
    step(60);
    step(1500);
    shot("save");
    CHECK(sound_changed(set.p.preset), "reset too soon");
    enc[EN_K4] = 15;
    step(60);
    CHECK(!sound_changed(set.p.preset), "not reset");
    tap(B_SAVE);
    expect("page", 0);
    expect("dirty", 0);
    CHECK(store_n == 1, "store writes %u", store_n);
    memset(&set, 0, sizeof set);
    app_init();
    expect("octave", 1);
    expect("hold", 1);
    expect("key", 0);
    expect("midich", 1);
    /* a 0.3 save (8 sounds of 20 bytes, then click and channel): its settings and sounds, the rest as new */
    {
        settings_1_t o;
        memset(&o, 0, sizeof o);
        o.magic = SET_MAGIC_1;
        memcpy(o.head, &set.p, 16);
        o.head[4] = (uint8_t)-1;          /* octave -1 */
        memcpy(o.sound[1], &FL_FACTORY[1], 17);
        o.sound[1][6] = 99;               /* E.PIANO's attack, edited */
        o.click = 33;
        o.midi_ch = 4;
        memcpy(store, &o, sizeof o);
        store_len = (int)sizeof o;
        memset(&set, 0, sizeof set);
        app_init();
        expect("octave", -1);
        expect("click", 33);
        expect("midich", 4);
        CHECK(set.p.sound[1].attack == 99, "0.3 sound not kept (%d)", set.p.sound[1].attack);
        CHECK(set.p.sound[1].cho_type == FL_FACTORY[1].cho_type && set.p.sound[12].level == FL_FACTORY[12].level,
              "0.3 save: the new parts not as new");
        store_len = SET1_SIZE_02;          /* 0.1 / 0.2: no click */
        memset(&set, 0, sizeof set);
        app_init();
        expect("octave", -1);
        expect("click", 0);
    }
    printf("screen strips drawn: %u, last said: %s\n", draws, said);
    printf(fails ? "%d FAILED\n" : "app checks passed\n", fails);
    return fails != 0;
}
