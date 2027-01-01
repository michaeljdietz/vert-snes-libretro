/* ext.h: what a tall game can ask for that a Super NES can't do.
 *
 * Eight-bit registers at $21C0-$21DF, reachable by the processor and by DMA. They answer only after the
 * game has written 'V' and then 'S' to $21DF. Until then the core is a plain Super NES. Full description:
 * docs/tall-games.md */
#ifndef VS_EXT_H
#define VS_EXT_H
#include <stdint.h>

#define TALL_H       344      /* picture handed to RetroArch: 256 x 344, a 3:4 upright screen */
#define TALL_PAD     60       /* added lines above and below the console's 224 */
#define TALL_PAD_MAX 120

enum {
    X_CTRL = 0xC0,            /* T_* below */
    X_PADTOP,                 /* added lines above */
    X_PADBOT,                 /* added lines below */
    X_FREE,                   /* 1: from the next instruction on, code and DMA take no time. 0: normal */
    X_VMBANK,                 /* 1: $2116-$2119 and $2139 reach the second 64 KB of video memory */
    X_OAMIDX,                 /* sprite number for X_OAMY */
    X_OAMY,                   /* high byte of that sprite's Y, signed; the number goes up by itself */
    X_BSIDX,                  /* band scroll number for X_BSCROLL: 4 per background (HOFS low, high, VOFS low, high) */
    X_BGBAND = 0xC8,          /* four: B_* below, BG1 to BG4 */
    X_BGBSC = 0xCC,           /* four: map place and size like $2107-$210A, in the second 64 KB */
    X_CHARGE = 0xD0,          /* two, low then high: writing the high byte adds that many master clocks */
    X_SETTING = 0xD2,         /* four, read only: core options "Setting 1-4 for the game", 0-15, or $FF for default */
    X_PRESET = 0xD6,          /* two amounts, each low then high, for X_TAKE */
    X_TAKE = 0xDA,            /* write anything: adds the first preset amount of clocks; X_TAKE + 2 the second */
    X_BSCROLL = 0xDB,         /* band scroll byte (see X_BSIDX, B_SCROLL); the number goes up by itself */
    X_SPEED = 0xDE,           /* read only: 1 while banks $80-$FF run fast ($420D bit 0), for added code that charges
                                 back the time of the game's instructions it replaced there */
    X_RAM = 0xE0,             /* to $21FF: 32 bytes of memory for the game's added code, kept in save states */
    X_KEY = 0xDF,             /* write 'V', 'S' to open, 0 to close and forget everything; read: X_VERSION */
    X_LIFT = 0xBF             /* $21BF, just below the block: lines lifted. 0 off; else a game's first lines on the layers
                                 marked B_LIFT (a HUD) show at the top of the tall picture, and on those lines of its own
                                 these layers draw as added lines. Not in the block because a 16-bit STA to the take
                                 registers also writes $21DB and $21DD */
};
#define X_VERSION 2

#define T_ON       0x01       /* tall picture */
#define T_HDMA     0x02       /* HDMA runs on added lines too: tables start at the very top and are longer */
#define T_OAMY     0x04       /* sprites use the high bytes of X_OAMY */
#define T_NOLIMIT  0x08       /* no limit of 32 sprites and 34 tiles per line */

#define B_MODE     0x03       /* added lines of this background: */
#define B_WRAP     0          /*   the map goes round, as on the console */
#define B_BLANK    1          /*   nothing */
#define B_MAP      2          /*   the map at X_BGBSC */
#define B_ALL      0x04       /* with B_MAP: use that map on every line, not only on the added ones */
#define B_TILES    0x08       /* with B_MAP: its tiles are in the second 64 KB as well */
#define B_LIFT     0x20       /* this layer is the HUD that X_LIFT moves to the top of the tall picture */
#define B_SCROLL   0x10       /* on the added lines, scroll by X_BSCROLL's values instead of $210D-$2114 (a game that
                                 changes a layer's setup partway down the screen: the lines above see the first setup) */

typedef struct {
    uint8_t open, key;        /* unlocked; last byte written to X_KEY */
    uint8_t ctrl, padtop, padbot, vmbank, oamidx;
    uint8_t band[4], bsc[4];
    uint8_t bsidx;
    uint16_t bhofs[4], bvofs[4];  /* X_BSCROLL */
    uint8_t lift;             /* X_LIFT */
    uint8_t oamy[128];
    uint8_t charge_lo;
    uint16_t charge;          /* clocks still to add, see X_CHARGE */
    uint16_t preset[2];       /* X_PRESET */
    uint8_t ram[32];          /* X_RAM */
} ext_t;
extern uint8_t ext_setting[4];         /* from the core options, read through X_SETTING */

/* Added code that costs nothing: a game whose file ends with the 16-byte footer
 *   "VERTSNES", first added bank, 7 bytes 0
 * runs every instruction fetched from that bank on (up to $7D, and mirrors at $80+) in free time, the jump
 * back into the game's own code included, and so does the JML into it. With X_CHARGE or X_TAKE it gives back
 * exactly the time of the original instructions it replaced, so the game keeps its timing to the master clock.
 * Interrupts wait in added code, except right after a charge: there they come as they would have after the
 * replaced instruction that took that time. X_TAKE leaves registers and flags alone, so they match too. */
#define FOOTER_LEN 16
extern uint8_t ext_free_bank;          /* 0: none; set by snes_load from the footer */

extern ext_t ext;
void    ext_reset(void);
uint8_t ext_read(uint8_t reg);
void    ext_write(uint8_t reg, uint8_t v);
#endif
