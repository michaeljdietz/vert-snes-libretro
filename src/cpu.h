/* cpu.h: the 65C816 main processor */
#ifndef VS_CPU_H
#define VS_CPU_H
#include <stdint.h>

typedef struct {
    uint16_t a, x, y, s, d, pc;
    uint8_t  pbr, dbr;
    uint8_t  p;               /* nvmxdizc, always up to date between instructions */
    uint8_t  e;               /* emulation mode */
    uint8_t  waiting;         /* WAI */
    uint8_t  stopped;         /* STP */
    uint8_t  nmi;             /* set by snes.c on the edge, cleared when taken */
    uint8_t  irq;             /* level, set and cleared by snes.c */
} cpu_t;

extern cpu_t cpu;
void cpu_reset(void);         /* registers after reset, then PC from $00FFFC */
void cpu_step(void);          /* one instruction, or one interrupt entry, or one idle cycle while waiting/stopped */
#endif
