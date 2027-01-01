/* snes.h: the console around the chips: memory map, DMA, interrupts, controllers, frame timing */
#ifndef VS_SNES_H
#define VS_SNES_H
#include <stdint.h>
#include <stddef.h>
#include "ext.h"

#define WRAM_SIZE 0x20000
#define SRAM_MAX  0x20000

typedef struct {
    uint8_t  ctrl, bbus, abank, ibank, hram, count;     /* $43x0, 1, 4, 7, B, A */
    uint16_t aaddr, size, table;                        /* $43x2, 5, 8 */
    uint8_t  dead, go;                                  /* HDMA: finished for this frame; transfer on the next line */
} dma_t;

typedef struct {
    dma_t    dma[8];
    uint8_t  hdmaen, nmitimen, memsel, wrio;
    uint16_t htime, vtime, line;                        /* line: 0-261 */
    uint32_t line_start;                                /* master clock of its beginning */
    uint8_t  phase, irq_done, nmi_flag, irq_flag, field;
    uint8_t  mul_a; uint16_t div_a, div_q, mul_r;
    uint32_t wmadd;
    uint16_t pad[2], auto_joy[2];                       /* held now; as read at vertical blank */
    uint32_t shift[2]; uint8_t strobe;
    uint32_t apu_clock; uint64_t apu_rest;
    uint8_t  frame_done, lag;
    uint8_t  wram[WRAM_SIZE], sram[SRAM_MAX];
    uint8_t  pram[0x2000];                              /* added-bank memory: $6000-$7FFF of the added banks */
} snes_t;

extern snes_t snes;

int  snes_load(const uint8_t *rom, size_t size);        /* 0: not a Super NES game this core can run */
void snes_unload(void);
void snes_reset(void);
void snes_frame(void);                                  /* fills snes_picture and snes_picture_rows */
size_t snes_sram_size(void);
const char *snes_error(void);

enum { VIEW_AUTO, VIEW_ORIGINAL, VIEW_TALL };           /* tall only if the game asks; never; always */
extern int snes_view;
extern uint32_t snes_picture[TALL_H * 256];

size_t snes_state_size(void);
void   snes_state_save(uint8_t *to);
int    snes_state_load(const uint8_t *from, size_t size);

/* for ppu.c */
int      snes_can_touch_vram(void);
uint16_t snes_hcount(void), snes_vcount(void);
uint8_t  snes_field(void);
#endif
