/* ppu.h: the picture side: registers $2100-$213F and one line of picture at a time */
#ifndef VS_PPU_H
#define VS_PPU_H
#include <stdint.h>

typedef struct {
    uint8_t  inidisp, obsel, bgmode, mosaic, bgsc[4], nba[2], vmain, m7sel;
    uint16_t hofs[4], vofs[4];              /* 10 bits */
    int16_t  m7[4], m7hofs, m7vofs, m7x, m7y;
    uint8_t  m7_latch, ofs_latch, ofs_latch2;
    uint8_t  wsel[3], wh[4], wlog[2], tm, ts, tmw, tsw, cgwsel, cgadsub, setini;
    uint16_t fixed;                         /* COLDATA as a 15 bit color */
    uint16_t vmadd, vmbuf;
    uint16_t oamadd, oamreload;
    uint8_t  oambuf, cgadd, cgbuf, cgflip;
    uint16_t hcount, vcount;                /* latched by $2137 */
    uint8_t  hflip, vflip, latched, open1, open2;
    uint8_t  stat77;                        /* sprite overflow flags */
    uint16_t cg[256];
    uint8_t  oam[544];
    uint16_t vram[0x10000];                 /* 64 KB, and the second 64 KB of ext.h */
} ppu_t;

extern ppu_t ppu;
extern int ppu_view_top;                /* added lines shown above the console's first line, set by snes.c each frame */
extern int ppu_lift;                    /* X_LIFT as taken for this frame (0 when fewer added lines show above) */
void    ppu_reset(void);
uint8_t ppu_read(uint8_t reg);
void    ppu_write(uint8_t reg, uint8_t v);
void    ppu_vblank(void);                   /* start of vertical blank: sprite address goes back */
void    ppu_latch(void);
/* row: 0 is the console's first visible line, below 0 and from the console's height on are added lines */
void    ppu_line(int row, uint32_t *out);
static inline int ppu_height(void) { return ppu.setini & 4 ? 239 : 224; }
#endif
