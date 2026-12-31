/* Checks everything of ext.h without a game: a made-up cartridge that does nothing, registers written from here.
 *   cc -Isrc tests/tall_test.c $(ls src/[!l]*.c) -o tall_test && ./tall_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bus.h"
#include "cpu.h"
#include "ppu.h"
#include "snes.h"

static int bad;
static void check(const char *what, int ok) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }

static void w(uint16_t reg, uint8_t v) { bus_write(0x800000 | reg, v); }
static void ww(uint16_t reg, uint16_t v) { w(reg, v); w(reg + 1, v >> 8); }
static uint8_t r(uint16_t reg) { return bus_read(0x800000 | reg); }
static uint32_t at(int row, int x) { return snes_picture[(TALL_PAD + row) * 256 + x]; }
static uint32_t rgb(uint16_t c) { int k[3]; for (int i = 0; i < 3; i++) { k[i] = (c >> (5 * i)) & 31; k[i] = k[i] << 3 | k[i] >> 2; } return k[0] << 16 | k[1] << 8 | k[2]; }
static void color(int i, uint16_t c) { w(0x2121, i); w(0x2122, c); w(0x2122, c >> 8); }
static void vram(uint16_t to, uint16_t v, int n) { ww(0x2116, to); while (n--) ww(0x2118, v); }
static void sprite(int i, int x, int y, int hi) {
    ww(0x2102, i * 2); w(0x2104, x); w(0x2104, y); w(0x2104, 0); w(0x2104, 0x30);
    w(0x21C5, i); w(0x21C6, hi);
}

enum { RED = 31, GREEN = 31 << 5, BLUE = 31 << 10, WHITE = 0x7FFF, YELLOW = 0x03FF };


/* Two cartridges that count in a loop for one frame. In "added" the loop's four NOPs are replaced by a JML into
 * the added bank, which charges back what the NOPs cost (4 x 14 clocks) minus the JML (4 x 8). Both must count
 * to the same number: added code costs nothing, the charge is exact. */
static uint16_t count_one_frame(int added, int charge) {
    static uint8_t rom[0x10000];
    memset(rom, 0xFF, sizeof rom);
    const uint8_t init[] = { 0x78, 0x18, 0xFB, 0xC2, 0x30, 0xA2, 0x00, 0x00 };   /* SEI CLC XCE REP #$30 LDX #0 */
    memcpy(rom, init, sizeof init);
    const uint8_t nops[] = { 0xEA, 0xEA, 0xEA, 0xEA }, jml[] = { 0x5C, 0x00, 0x80, 0x81 };
    const uint8_t loop[] = { 0xE8, 0x8E, 0x00, 0x00 };                            /* $8008: INX, STX $0000 */
    memcpy(rom + 8, loop, 4);
    memcpy(rom + 12, added ? jml : nops, 4);                                      /* $800C */
    rom[16] = 0x80; rom[17] = 0xF6;                                               /* $8010: BRA $8008 */
    const uint8_t back[] = { 0xA9, 'V', 0x00, 0x8D, 0xDF, 0x21,                   /* LDA #'V' (16 bit) STA $21DF */
                             0xA9, 'S', 0x00, 0x8D, 0xDF, 0x21,
                             0xA9, (uint8_t)charge, (uint8_t)(charge >> 8), 0x8D, 0xD0, 0x21,  /* STA $21D0-$21D1 */
                             0x5C, 0x10, 0x80, 0x80 };                            /* JML $808010 */
    memcpy(rom + 0x8000, back, sizeof back);
    memset(rom + 0x7FC0, ' ', 21);
    rom[0x7FD5] = 0x20; rom[0x7FD6] = 0; rom[0x7FD7] = 6; rom[0x7FD8] = 0; rom[0x7FDE] = rom[0x7FDF] = 0; rom[0x7FDC] = rom[0x7FDD] = 0xFF; rom[0x7FFC] = 0x00; rom[0x7FFD] = 0x80;
    memcpy(rom + sizeof rom - 16, "VERTSNES\x01\0\0\0\0\0\0", 16);
    if (!snes_load(rom, sizeof rom)) { puts(snes_error()); exit(1); }
    snes_frame(); snes_frame();
    return snes.wram[0] | snes.wram[1] << 8;
}

static void setup(void) {
    static uint8_t rom[0x8000];
    memcpy(rom, "\x78\x80\xFE", 3);                              /* SEI, then stay here */
    memset(rom + 0x7FC0, ' ', 21);
    rom[0x7FD5] = 0x20; rom[0x7FD7] = 5; rom[0x7FDC] = rom[0x7FDD] = 0xFF; rom[0x7FFD] = 0x80;
    if (!snes_load(rom, sizeof rom)) { puts(snes_error()); exit(1); }
    snes_frame();
    w(0x2100, 0x80);
    w(0x2115, 0x80);
    w(0x2105, 1);                                                /* mode 1, BG1: map at 0400, tiles at 1000 */
    w(0x2107, 0x04); w(0x210B, 0x01);
    color(0, 0); color(1, RED); color(2, GREEN); color(3, BLUE); color(129, WHITE);
    for (int t = 0; t < 4; t++) for (int p = 0; p < 2; p++) vram(0x1000 + t * 16 + p * 8, p ? 0 : (t & 1 ? 0xFF : 0) | (t & 2 ? 0xFF00 : 0), 8);
    vram(0x0400, 1, 0x400);                                      /* red everywhere */
    vram(0x4000, 0x00FF, 8); vram(0x4008, 0, 8);                 /* sprite tile 0: color 1 */
    w(0x2101, 2);
    for (int i = 0; i < 128; i++) sprite(i, 0, 224, 0);
    ww(0x210D, 0); w(0x210E, 0); w(0x210E, 0);
    w(0x212C, 0x11);
}
static void show(void) { w(0x2100, 0x0F); snes_frame(); snes_frame(); w(0x2100, 0x80); }

int main(void) {
    setup();
    w(0x21C0, T_ON); show();
    check("closed: the registers do nothing", at(-1, 128) == 0 && at(224, 128) == 0 && at(0, 128) == rgb(RED) && at(223, 128) == rgb(RED));
    check("closed: reads show an empty bus", r(0x21DF) != X_VERSION);
    w(0x21DF, 'V'); w(0x21DF, 'S');
    check("opened by V, S", r(0x21DF) == X_VERSION);
    w(0x21C0, T_ON); show();
    check("the map goes round", at(-60, 128) == rgb(RED) && at(283, 128) == rgb(RED));

    w(0x21C8, B_BLANK); show();
    check("added lines blank", at(-1, 128) == 0 && at(224, 128) == 0 && at(0, 128) == rgb(RED) && at(223, 128) == rgb(RED));

    w(0x21C4, 1); vram(0x0800, 2, 0x800); w(0x21C4, 0);          /* green map, 32 x 64, in the second 64 KB */
    w(0x21CC, 0x0A); w(0x21C8, B_MAP); show();
    check("added lines from the second map", at(-1, 128) == rgb(GREEN) && at(224, 128) == rgb(GREEN) && at(0, 128) == rgb(RED) && at(223, 128) == rgb(RED));
    w(0x21C8, B_MAP | B_ALL); show();
    check("the second map everywhere", at(-60, 128) == rgb(GREEN) && at(100, 128) == rgb(GREEN));
    w(0x21C4, 1); vram(0x1000 + 32, 0xFFFF, 8); w(0x21C4, 0);
    w(0x21C8, B_MAP | B_TILES); show();
    check("tiles from the second 64 KB", at(-1, 128) == rgb(BLUE) && at(0, 128) == rgb(RED));
    w(0x21C4, 1);
    vram(0x0800, 1, 0x20);                                       /* first map row red; line 1 + 511 = row 0 again */
    w(0x21C4, 0); w(0x21C8, B_MAP); w(0x210E, 0x18); w(0x210E, 1); show();   /* scroll 280: line 231 shows map line 512 */
    check("a map 64 tiles high, to the pixel", at(230, 128) == rgb(GREEN) && at(231, 128) == rgb(RED) && at(238, 128) == rgb(RED) && at(239, 128) == rgb(GREEN));
    w(0x210E, 0); w(0x210E, 0); w(0x21C8, B_BLANK);

    sprite(0, 40, 220, 0); sprite(1, 60, 224, 0); sprite(2, 80, 252, 0); sprite(3, 100, 240, 0); show();
    check("sprites on both edges are completed", at(220, 40) == rgb(WHITE) && at(227, 40) == rgb(WHITE) && at(228, 40) == 0 && at(-4, 80) == rgb(WHITE) && at(3, 80) == rgb(WHITE) && at(-5, 80) == 0);
    check("parked sprites stay hidden", at(224, 60) == 0 && at(240, 100) == 0 && at(-16, 100) == 0);
    w(0x21C0, T_ON | T_OAMY);
    sprite(4, 120, 196, 0xFF); sprite(5, 140, 16, 1); show();
    check("sprites placed with the high byte", at(-60, 120) == rgb(WHITE) && at(-53, 120) == rgb(WHITE) && at(-52, 120) == 0 && at(272, 140) == rgb(WHITE) && at(279, 140) == rgb(WHITE) && at(280, 140) == 0 && at(240, 100) == rgb(WHITE));
    for (int i = 0; i < 40; i++) sprite(i, i * 6, 250, 0);
    show();
    int limited = at(250, 39 * 6 + 2) == 0;
    w(0x21C0, T_ON | T_OAMY | T_NOLIMIT); show();
    check("the limit per line can be lifted", limited && at(250, 39 * 6 + 2) == rgb(WHITE));
    for (int i = 0; i < 40; i++) sprite(i, 0, 0, 0x7F);

    /* HDMA: backdrop through CGRAM color 0, one new color for each line */
    w(0x212C, 0);
    uint8_t *t = snes.wram + 0x1000;
    int n = 0;
    for (int i = 0; i < 344; i++) { t[n++] = 1; t[n++] = 0; t[n++] = 0; int c = 1 + i; t[n++] = c; t[n++] = c >> 8; }
    t[n] = 0;
    ww(0x4302, 0x1000); w(0x4304, 0); w(0x4301, 0x21); w(0x4300, 3); w(0x420C, 1);
    w(0x21C0, T_ON); show();
    int ok = 1;
    for (int i = 0; i < 224; i++) ok &= at(i, 9) == rgb(1 + i);
    check("HDMA as on the console, first and last line continued", ok && at(-60, 9) == rgb(1) && at(-1, 9) == rgb(1) && at(224, 9) == rgb(224) && at(283, 9) == rgb(224));
    w(0x21C0, T_ON | T_HDMA); show(); ok = 1;
    for (int i = -60; i < 284; i++) ok &= at(i, 9) == rgb(61 + i);
    check("HDMA over the whole tall picture", ok);
    w(0x21C1, 20); w(0x21C2, 100); w(0x21C0, T_ON | T_HDMA); show();
    check("other shares above and below", snes_picture[9] == rgb(1) && snes_picture[343 * 256 + 9] == rgb(344));
    w(0x21C1, 60); w(0x21C2, 60); w(0x420C, 0); color(0, 0);

    uint32_t clock = bus.clock;
    w(0x21C3, 1); clock = bus.clock;
    for (int i = 0; i < 100; i++) snes.wram[0x1800 + i] = i;
    ww(0x4302, 0x1800); w(0x4304, 0); w(0x4301, 0x18); w(0x4300, 1); ww(0x4305, 0x8000); w(0x2100, 0x0F); ww(0x2116, 0x3000);
    uint32_t before = bus.clock; w(0x420B, 1);
    check("free time: DMA costs nothing and reaches the picture memory", bus.clock - before <= 6 && ppu.vram[0x3001] == 0x0302);
    w(0x21C3, 0); (void)clock;

    uint8_t *s = malloc(snes_state_size()), *s2 = malloc(snes_state_size());
    snes_state_save(s); snes_frame(); snes_frame(); snes_state_save(s2);
    ok = snes_state_load(s, snes_state_size()); snes_frame(); snes_frame(); snes_state_save(s);
    check("save states go on the same way", ok && !memcmp(s, s2, snes_state_size()));
    w(0x21DF, 0);
    check("closed again by 0", r(0x21DF) != X_VERSION);
    free(s); free(s2); snes_unload();

    uint16_t plain = count_one_frame(0, 0), exact = count_one_frame(1, 56 - 32), none = count_one_frame(1, 0);
    check("added banks cost nothing and the charge gives back the replaced time exactly", plain == exact && none > plain);
    snes_unload();
    printf("%s\n", bad ? "FAILED" : "all fine");
    return bad != 0;
}
