/* apu.h: the sound side: SPC700 processor, its 64 KB, timers and the S-DSP */
#ifndef VS_APU_H
#define VS_APU_H
#include <stdint.h>

#define APU_RATE 32000        /* samples per second given out */

void    apu_reset(void);
void    apu_run(int cycles);                     /* SPC700 cycles (1.024 MHz) to go on; overshoot is remembered */
uint8_t apu_port_read(int i);                    /* main processor reads $2140+i */
void    apu_port_write(int i, uint8_t v);        /* main processor writes $2140+i */
int     apu_samples(int16_t *out, int max);      /* takes up to max stereo pairs out of the buffer, returns how many */

int     apu_state_size(void);                    /* save states: plain bytes, no pointers in them */
void    apu_state_save(uint8_t *to);
void    apu_state_load(const uint8_t *from);
#endif
