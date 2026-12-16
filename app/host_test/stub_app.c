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
int plat_midi_in(uint32_t *p, int *port) { (void)p; (void)port; return 0; }
void plat_midi_send(uint32_t p, uint32_t to) { (void)p; (void)to; midi_out_n++; }
int plat_store_load(uint32_t o, void *d, uint32_t max) { (void)o; if (store_len < 0 || (uint32_t)store_len > max) return -1; memcpy(d, store, (size_t)store_len); return store_len; }
int plat_store_save(uint32_t o, const void *s, uint32_t len) { (void)o; memcpy(store, s, len); store_len = (int)len; store_n++; return 0; }
/* gfx.c's and announce.c's part */
typedef struct { int h; } felucca_font_t;
static const felucca_font_t FONT_XS = {9}, FONT_S = {12}, FONT_B = {16}, FONT_L = {32};
#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define C_BLACK 0u
#define C_WHITE 0xFFFFu
#define C_LINE 1u
#define C_DIM 2u
#define C_GRAY 3u
#define C_AMB 4u
#define C_HI 5u
static uint32_t draws;
static void cv_begin(uint32_t w, uint32_t h, uint16_t bg) { (void)w; (void)h; (void)bg; }
static void cv_blit(uint32_t x, uint32_t y) { (void)x; (void)y; draws++; }
static void cv_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static int32_t text_w(const felucca_font_t *f, const char *s) { return (int32_t)strlen(s) * f->h * 6 / 10; }
static int32_t cv_text(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c) { (void)y; (void)c; return x + text_w(f, s); }
static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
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

int main(void)
{
    app_init();
    app_ui_init();
    step(100);
    /* MIN (key 1) + A4 (key 16): A minor, 3 notes, near the middle */
    keys = 1u << 1;
    step(20);
    keys |= 1u << 16;
    step(50);
    expect("notes", 3);
    CHECK(!strcmp((const char *)fl_view.name, "Am"), "chord '%s'", fl_view.name);
    CHECK(midi_out_n >= 4, "no MIDI out (%u)", midi_out_n);
    /* + m7 (key 5): Am7 at once */
    keys |= 1u << 5;
    step(30);
    CHECK(!strcmp((const char *)fl_view.name, "Am7"), "chord '%s'", fl_view.name);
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
    /* ARP cycles the mode; SEQ holds; OCT+ */
    tap(B_ARP);
    expect("perf", 1);
    tap(B_SEQ);
    expect("hold", 1);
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
        btns |= 1u << B_ENV;
        step(20);
        enc[EN_K1] = 3;
        step(20);
        btns = 0;
        step(20);
        CHECK(set.p.sound[set.p.preset].attack == a0 + 3, "attack %d -> %d", a0, set.p.sound[set.p.preset].attack);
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
    /* SAVE, then a reboot keeps it */
    expect("dirty", 1);
    tap(B_SAVE);
    expect("dirty", 0);
    CHECK(store_n == 1, "store writes %u", store_n);
    memset(&set, 0, sizeof set);
    app_init();
    expect("octave", 1);
    expect("hold", 1);
    expect("key", 0);
    printf("screen strips drawn: %u, last said: %s\n", draws, said);
    printf(fails ? "%d FAILED\n" : "app checks passed\n", fails);
    return fails != 0;
}
