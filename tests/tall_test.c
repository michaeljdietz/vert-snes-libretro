/* Checks everything of ext.h without a game: a made-up cartridge that does nothing, registers written from here.
 *   cc -Isrc tests/tall_test.c $(ls src/[!l]*.c) -o tall_test && ./tall_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bus.h"
#include "cpu.h"
#include "ppu.h"
#include "snes.h"
#include "ext.h"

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


/* Two cartridges that count in a loop for one frame, with an NMI that notes Y. In "added" the loop's four INYs are
 * replaced by a JML into the added bank, which does them and charges back what they cost, after each one (pieces 4)
 * or once after all four (pieces 1). Added code and the jump into it cost nothing, so both must count to the same
 * number; with a charge after each INY the NMI also sees the same Y. */
static uint8_t nmi_seen[64];                                                      /* Y at each NMI */
static uint16_t count_one_frame(int added, int charge, int pieces) {
    static uint8_t rom[0x10000];
    memset(rom, 0xFF, sizeof rom);
    const uint8_t init[] = { 0x78, 0x18, 0xFB, 0xC2, 0x30, 0xA2, 0x00, 0x00,     /* $8030: SEI CLC XCE REP #$30 LDX #0 */
                             0xA0, 0x00, 0x00, 0x9C, 0x04, 0x00,                /* LDY #0, STZ $0004 */
                             0xA9, 0x80, 0x00, 0x8D, 0x00, 0x42,                /* NMI on */
                             0x4C, 0x08, 0x80 };                                  /* JMP $8008 */
    memcpy(rom + 0x30, init, sizeof init);
    const uint8_t nmi[] = { 0xDA, 0xAE, 0x04, 0x00, 0x98, 0x9D, 0x10, 0x00,      /* $8020: PHX LDX $0004 TYA STA $0010,X */
                            0xE8, 0xE8, 0x8E, 0x04, 0x00, 0xFA, 0x40 };           /* INX INX STX $0004 PLX RTI */
    memcpy(rom + 0x20, nmi, sizeof nmi);
    rom[0x7FEA] = 0x20; rom[0x7FEB] = 0x80;
    const uint8_t nops[] = { 0xC8, 0xC8, 0xC8, 0xC8 }, jml[] = { 0x5C, 0x00, 0x80, 0x81 };
    const uint8_t loop[] = { 0xE8, 0x8E, 0x00, 0x00 };                            /* $8008: INX, STX $0000 */
    memcpy(rom + 8, loop, 4);
    memcpy(rom + 12, added ? jml : nops, 4);                                      /* $800C */
    rom[16] = 0x80; rom[17] = 0xF6;                                               /* $8010: BRA $8008 */
    const uint8_t back[] = { 0xA9, 'V', 0x00, 0x8D, 0xDF, 0x21,                   /* LDA #'V' (16 bit) STA $21DF */
                             0xA9, 'S', 0x00, 0x8D, 0xDF, 0x21};
    memcpy(rom + 0x8000, back, sizeof back);
    size_t at = 0x8000 + sizeof back;
    for (int i = 0; i < 4; i++) {
        rom[at++] = 0xC8;                                                         /* INY */
        if ((i + 1) % (4 / pieces)) continue;
        int c = charge / pieces;
        const uint8_t pay[] = { 0xA9, (uint8_t)c, (uint8_t)(c >> 8), 0x8D, 0xD0, 0x21 };   /* STA $21D0-$21D1 */
        memcpy(rom + at, pay, sizeof pay); at += sizeof pay;
    }
    const uint8_t jml_back[] = { 0x5C, 0x10, 0x80, 0x80 };                        /* JML $808010 */
    memcpy(rom + at, jml_back, sizeof jml_back);
    memset(rom + 0x7FC0, ' ', 21);
    rom[0x7FD5] = 0x20; rom[0x7FD6] = 0; rom[0x7FD7] = 6; rom[0x7FD8] = 0; rom[0x7FDE] = rom[0x7FDF] = 0; rom[0x7FDC] = rom[0x7FDD] = 0xFF; rom[0x7FFC] = 0x30; rom[0x7FFD] = 0x80;
    memcpy(rom + sizeof rom - 16, "VERTSNES\x01\0\0\0\0\0\0", 16);
    if (!snes_load(rom, sizeof rom)) { puts(snes_error()); exit(1); }
    snes_frame(); snes_frame();
    uint16_t n = snes.wram[0] | snes.wram[1] << 8;
    for (int f = 0; f < 28; f++) snes_frame();
    memcpy(nmi_seen, snes.wram + 0x10, sizeof nmi_seen);
    return n;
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
    w(0x21C7, 2); w(0x21DB, 0x18); w(0x21DB, 1);                 /* BG1 band VOFS 280, the layer's own stays 0 */
    w(0x21C8, B_MAP | B_SCROLL); show();
    check("band scroll on the added lines only", at(230, 128) == rgb(GREEN) && at(231, 128) == rgb(RED) && at(238, 128) == rgb(RED) && at(239, 128) == rgb(GREEN) && at(0, 128) == rgb(RED) && ext.bvofs[0] == 280 && ext.bsidx == 4);
    w(0x21C8, B_BLANK);

    vram(0x0400, 3, 0x20);                                       /* the console map's first row blue: a HUD, lines 0-7 */
    w(0x21C8, B_BLANK | B_LIFT); w(0x21BF, 8); show();
    check("lift: the HUD's lines at the top of the picture, the added lines below them as before",
          at(-60, 128) == rgb(BLUE) && at(-54, 128) == rgb(BLUE) && at(-53, 128) == rgb(RED) && at(-52, 128) == 0 && at(-1, 128) == 0
          && r(0x21BF) == 8);                                    /* line 7 shows the map's line 8, as on the console */
    check("lift: the console's own first lines draw the layer as added lines (here: blank)",
          at(0, 128) == 0 && at(7, 128) == 0 && at(8, 128) == rgb(RED) && at(223, 128) == rgb(RED) && at(224, 128) == 0);
    w(0x21C8, B_MAP | B_SCROLL | B_LIFT); show();                /* band scroll still 280: the second map's row 35, green */
    check("lift: and with the band's map and scroll there", at(0, 128) == rgb(GREEN) && at(7, 128) == rgb(GREEN) && at(-60, 128) == rgb(BLUE) && at(8, 128) == rgb(RED));
    w(0x21C8, B_BLANK); show();
    check("lift: only the layers marked B_LIFT", at(0, 128) == rgb(BLUE) && at(-60, 128) == 0);
    w(0x21C8, B_BLANK | B_LIFT); w(0x21C1, 4); show();
    check("lift: nothing moves when fewer added lines show above",                 /* 4 above, 60 below: centered */
          snes_picture[(32 + 0) * 256 + 128] == rgb(BLUE) && snes_picture[(32 - 4) * 256 + 128] == 0);
    w(0x21C1, 60); w(0x21DC, 0); w(0x21DD, 0); show();             /* a 16-bit STA to take 2 doesn't reach it */
    check("lift: not touched by a 16-bit write to the take registers", at(-60, 128) == rgb(BLUE) && at(0, 128) == 0);
    snes_view = VIEW_ORIGINAL; show();
    check("lift: nor on the console's own 224 lines", at(0, 128) == rgb(BLUE) && at(6, 128) == rgb(BLUE));
    snes_view = VIEW_AUTO; w(0x21BF, 0); w(0x21C8, B_BLANK); vram(0x0400, 1, 0x20);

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
    w(0x21E0, 0x12); w(0x21FF, 0x34);
    check("32 bytes of memory for added code", r(0x21E0) == 0x12 && r(0x21FF) == 0x34);
    ext_setting[1] = 3;
    check("settings from the core options, $FF for default", r(0x21D2) == 0xFF && r(0x21D3) == 3);
    ext_setting[1] = 0xFF;
    w(0x420D, 1); ok = r(0x21DE) == 1; w(0x420D, 0);
    check("ROM speed readable", ok && r(0x21DE) == 0);
    w(0x21D6, 18); w(0x21D7, 0); w(0x21D8, 0x22); w(0x21D9, 1); ext.charge = 0;
    w(0x21DA, 0x55); w(0x21DB, 0x55);
    check("take adds the first preset, whatever is written", ext.charge == 18);
    w(0x21DC, 0); w(0x21DD, 0);
    check("and the second", ext.charge == 18 + 0x122);
    ext.charge = 0;
    w(0x21DF, 0);
    check("closed again by 0", r(0x21DF) != X_VERSION);
    free(s); free(s2); snes_unload();

    uint8_t plain_nmi[64], exact_nmi[64];
    uint16_t plain = count_one_frame(0, 0, 1); memcpy(plain_nmi, nmi_seen, 64);
    uint16_t exact = count_one_frame(1, 56, 4); memcpy(exact_nmi, nmi_seen, 64);
    uint16_t none = count_one_frame(1, 0, 1);
    count_one_frame(1, 56, 1);
    bus_write(0x016000, 0x5A); bus_write(0x017FFF, 0xA5); bus_write(0x006000, 0x77);
    check("added-bank memory: $6000-$7FFF of an added bank is memory, the same in its mirror",
          bus_read(0x016000) == 0x5A && bus_read(0x817FFF) == 0xA5 && bus_read(0x816000) == 0x5A);
    check("(not in the game's own banks)", bus_read(0x006000) != 0x77);
    { size_t n = snes_state_size(); uint8_t *st = malloc(n); snes_state_save(st); bus_write(0x016000, 0);
      check("and it is kept in save states", snes_state_load(st, n) && bus_read(0x016000) == 0x5A); free(st); }
    { static uint8_t big[0x10000];                         /* a game of 2 MB: its added banks start at $40 */
      memcpy(big, "\x78\x80\xFE", 3); memset(big + 0x7FC0, ' ', 21);
      big[0x7FD5] = 0x20; big[0x7FD7] = 5; big[0x7FDC] = big[0x7FDD] = 0xFF; big[0x7FFD] = 0x80;
      memcpy(big + sizeof big - 16, "VERTSNES\x40\0\0\0\0\0\0", 16);
      if (!snes_load(big, sizeof big)) { puts(snes_error()); exit(1); }
      bus_write(0x406000, 0x3C); bus_write(0xC17FFE, 0xC3); bus_write(0x3F6000, 0x99);
      check("added-bank memory in banks $40 up too (games of 2 MB and more), the same in the mirror",
            bus_read(0xC06000) == 0x3C && bus_read(0x417FFE) == 0xC3 && bus_read(0x7D6000) == 0x3C);
      check("(not in banks below the first added one)", bus_read(0x406000) == 0x3C);
      snes_unload(); }
    check("added banks and the jump into them cost nothing, the charge gives back the replaced time exactly", plain == exact && none > plain);
    check("interrupts come where the charges are, as they would have", !memcmp(plain_nmi, exact_nmi, 64) && plain_nmi[2]);
    check("(and the test can tell: one charge for all four lets an NMI see Y late)", memcmp(plain_nmi, nmi_seen, 64));
    snes_unload();
    printf("%s\n", bad ? "FAILED" : "all fine");
    return bad != 0;
}
