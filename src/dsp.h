/* dsp.h: the S-DSP, eight sample voices with echo */
#ifndef VS_DSP_H
#define VS_DSP_H
#include <stdint.h>

typedef struct {
    int16_t  buf[24];          /* last 12 decoded samples, kept twice so reads never wrap */
    int32_t  pos;              /* 4.12 position from the oldest sample in use */
    int32_t  env, env_raw;     /* env_raw: what the envelope would be if every sample counted */
    uint16_t addr;             /* current BRR block */
    uint8_t  buf_at, block_at;
    uint8_t  mode, kon_delay;
} voice_t;

typedef struct {
    voice_t  v[8];
    uint8_t  reg[128];
    int16_t  hist[2][16];      /* echo FIR input, also kept twice */
    int32_t  counter;
    int32_t  noise;
    uint16_t echo_at, echo_len;
    uint8_t  echo_page, hist_at;
    uint8_t  odd, kon, kon_new, koff;
} dsp_t;

extern dsp_t dsp;

void    dsp_reset(void);
void    dsp_sample(uint8_t *ram, int16_t out[2]);   /* one stereo pair, 32 SPC cycles */
uint8_t dsp_read(uint8_t r);
void    dsp_write(uint8_t r, uint8_t v);
#endif
