/* spc700.h: the sound processor */
#ifndef VS_SPC700_H
#define VS_SPC700_H
#include <stdint.h>

typedef struct {
    uint32_t clk;              /* cycles since reset, free to wrap */
    uint16_t pc;
    uint8_t  a, x, y, sp, psw;
    uint8_t  stopped;          /* after SLEEP or STOP: only a reset helps */
} spc_t;

extern spc_t spc;

void spc_run(uint32_t until);  /* runs whole instructions; returns early when PC gets into the boot area */

/* given by apu.c */
extern uint8_t apu_ram[0x10000];
int     apu_boot_on(void);
uint8_t apu_io_read(uint16_t a, uint32_t clk);
void    apu_io_write(uint16_t a, uint8_t v, uint32_t clk);
#endif
