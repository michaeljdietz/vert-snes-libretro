/* apu.c: what holds the sound side together: memory, registers $F0-$FF, timers, the boot
   helper and the sample buffer. Everything is timed by spc.clk (1.024 MHz). */
#include <string.h>
#include "apu.h"
#include "spc700.h"
#include "dsp.h"

#define SAMPLE_CYCLES 32
#define RING 8192              /* stereo pairs, a power of two */
#define BOOT_PC 0xFFC0

uint8_t apu_ram[0x10000];

typedef struct { uint8_t target, count, out, on; } counter_t;

static struct {
    uint32_t  until;           /* how far apu_run was asked to go */
    uint32_t  next_sample;
    uint32_t  timer_clk;       /* timers are right up to here */
    counter_t timer[3];
    uint8_t   in[4], out[4];   /* ports as the SPC700 sees them */
    uint8_t   control, dsp_reg;
    uint8_t   boot, boot_data;
} apu;

static int16_t  ring[RING][2]; /* not part of save states */
static uint32_t ring_in, ring_out;

/* ---- timers and samples, brought up to date when somebody looks ---- */

static void timers_to(uint32_t clk)
{
    for (int i = 0; i < 3; i++) {
        counter_t *t = &apu.timer[i];
        int shift = i == 2 ? 4 : 7;
        uint32_t mask = ~0u << shift;
        uint32_t ticks = ((clk & mask) - (apu.timer_clk & mask)) >> shift;
        uint32_t left = (uint8_t)(t->target - t->count);
        uint32_t period = t->target ? t->target : 256;

        if (!t->on || !ticks) continue;
        if (!left) left = 256; /* only equality counts, a lowered target goes round */
        if (ticks < left) {
            t->count = (uint8_t)(t->count + ticks);
        } else {
            ticks -= left;
            t->out = (uint8_t)((t->out + 1 + ticks / period) & 15);
            t->count = (uint8_t)(ticks % period);
        }
    }
    apu.timer_clk = clk;
}

static void samples_to(uint32_t clk)
{
    while ((int32_t)(clk - apu.next_sample) >= 0) {
        dsp_sample(apu_ram, ring[ring_in++ % RING]);
        if (ring_in - ring_out > RING) ring_out++;
        apu.next_sample += SAMPLE_CYCLES;
    }
}

/* ---- registers ---- */

int apu_boot_on(void) { return apu.control & 0x80; }

uint8_t apu_io_read(uint16_t a, uint32_t clk)
{
    uint8_t v;

    if (a >= BOOT_PC) return apu_boot_on() ? 0 : apu_ram[a];
    switch (a) {
    case 0xF2: return apu.dsp_reg;
    case 0xF3: samples_to(clk); return dsp_read(apu.dsp_reg);
    case 0xF4: case 0xF5: case 0xF6: case 0xF7: return apu.in[a & 3];
    case 0xF8: case 0xF9: return apu_ram[a];
    case 0xFD: case 0xFE: case 0xFF:
        timers_to(clk);
        v = apu.timer[a - 0xFD].out;
        apu.timer[a - 0xFD].out = 0;
        return v;
    }
    return 0;                  /* $F0, $F1 and the timer targets can't be read back */
}

void apu_io_write(uint16_t a, uint8_t v, uint32_t clk)
{
    switch (a) {
    case 0xF1:
        timers_to(clk);
        for (int i = 0; i < 3; i++) {
            counter_t *t = &apu.timer[i];
            int on = v >> i & 1;
            if (on && !t->on) t->count = t->out = 0;
            t->on = (uint8_t)on;
        }
        if (v & 0x10) apu.in[0] = apu.in[1] = 0;
        if (v & 0x20) apu.in[2] = apu.in[3] = 0;
        apu.control = v;
        if (!(v & 0x80)) apu.boot = 0;
        break;
    case 0xF2: apu.dsp_reg = v; break;
    case 0xF3: samples_to(clk); dsp_write(apu.dsp_reg, v); break;
    case 0xF4: case 0xF5: case 0xF6: case 0xF7: apu.out[a & 3] = v; break;
    case 0xFA: case 0xFB: case 0xFC: timers_to(clk); apu.timer[a - 0xFA].target = v; break;
    }
}

/* ---- boot helper ----
   Does the job of the boot ROM as far as the ports can tell, at about its speed. The main
   processor writes index and data as one 16-bit store, so port 0 changes a little before
   port 1: a match on port 0 must be followed by a pause before the others are read. */

enum { B_ENTER, B_HELLO, B_WAIT, B_ADDR, B_COMMAND, B_GO, B_FIRST, B_INDEX, B_DATA, B_STORE, B_AGAIN };

static void boot_step(void)
{
    uint8_t *in = apu.in;
    int cost = 0, a;

    switch (apu.boot) {
    case B_ENTER:
        if (spc.pc == BOOT_PC) {
            memset(apu_ram, 0, 0xF0);
            spc.sp = 0xEF;
            cost = 2396;
        }
        spc.psw &= ~0x20;
        apu.boot = B_HELLO;
        break;
    case B_HELLO:
        apu.out[0] = 0xAA; apu.out[1] = 0xBB;
        apu.boot = B_WAIT; cost = 8;
        break;
    case B_WAIT:
        if (in[0] == 0xCC) { apu.boot = B_ADDR; cost = 12; }
        else cost = 9;
        break;
    case B_ADDR:
        apu_ram[0] = in[2]; apu_ram[1] = in[3];
        apu.boot = B_COMMAND; cost = 10;
        break;
    case B_COMMAND:
        spc.a = in[0]; spc.x = in[1];
        apu.boot = B_GO; cost = 5;
        break;
    case B_GO:
        apu.out[0] = spc.a;
        spc.a = spc.x;
        spc.y = 0;
        if (spc.x) { apu.boot = B_FIRST; cost = 11; }
        else {
            spc.psw = 0x02;
            spc.pc = (uint16_t)(apu_ram[0] | apu_ram[1] << 8);
            apu.boot = B_ENTER; cost = 12;
        }
        break;
    case B_FIRST:
        if (in[0] == 0) { apu.boot = B_INDEX; cost = 5; }
        else cost = 7;
        break;
    case B_INDEX:
        if (in[0] == spc.y) { apu.boot = B_DATA; cost = 5; }
        else if ((int8_t)(spc.y - in[0]) >= 0) cost = 11;
        else { apu.boot = B_AGAIN; cost = 9; }
        break;
    case B_AGAIN:              /* the ROM looks twice before it believes in a new block */
        apu.boot = (int8_t)(spc.y - in[0]) < 0 ? B_ADDR : B_INDEX;
        cost = 7;
        break;
    case B_DATA:
        apu.boot_data = in[1];
        apu.boot = B_STORE; cost = 4;
        break;
    case B_STORE:
        apu.out[0] = spc.y;
        a = ((apu_ram[0] | apu_ram[1] << 8) + spc.y) & 0xFFFF;
        apu.boot = B_INDEX; cost = 16;
        apu_ram[a] = apu.boot_data;
        if (a >= 0xF0 && a < 0x100) apu_io_write((uint16_t)a, apu.boot_data, spc.clk);
        if (!++spc.y) { apu_ram[1]++; cost += 5; }
        break;
    }
    spc.clk += cost;
}

/* ---- interface ---- */

void apu_reset(void)
{
    memset(&apu, 0, sizeof apu);
    memset(&spc, 0, sizeof spc);
    memset(apu_ram, 0, sizeof apu_ram);
    dsp_reset();
    spc.pc = BOOT_PC;
    spc.psw = 0x02;
    apu.control = 0xB0;
    apu.next_sample = SAMPLE_CYCLES;
    ring_in = ring_out = 0;
}

void apu_run(int cycles)
{
    apu.until += cycles;
    while ((int32_t)(apu.until - spc.clk) > 0) {
        if (spc.pc >= BOOT_PC && apu_boot_on() && !spc.stopped) boot_step();
        else spc_run((int32_t)(apu.until - apu.next_sample) < 0 ? apu.until : apu.next_sample);
        samples_to(spc.clk);
    }
    if ((spc.clk - apu.timer_clk) >> 24) timers_to(spc.clk);     /* before the clock wraps */
}

uint8_t apu_port_read(int i)             { return apu.out[i & 3]; }
void    apu_port_write(int i, uint8_t v) { apu.in[i & 3] = v; }

int apu_samples(int16_t *out, int max)
{
    int n = 0;

    for (; n < max && ring_out != ring_in; n++, ring_out++)
        memcpy(out + n * 2, ring[ring_out % RING], sizeof ring[0]);
    return n;
}

int apu_state_size(void)
{
    return sizeof apu_ram + sizeof spc + sizeof dsp + sizeof apu;
}

void apu_state_save(uint8_t *to)
{
    memcpy(to, apu_ram, sizeof apu_ram); to += sizeof apu_ram;
    memcpy(to, &spc, sizeof spc);        to += sizeof spc;
    memcpy(to, &dsp, sizeof dsp);        to += sizeof dsp;
    memcpy(to, &apu, sizeof apu);
}

void apu_state_load(const uint8_t *from)
{
    memcpy(apu_ram, from, sizeof apu_ram); from += sizeof apu_ram;
    memcpy(&spc, from, sizeof spc);        from += sizeof spc;
    memcpy(&dsp, from, sizeof dsp);        from += sizeof dsp;
    memcpy(&apu, from, sizeof apu);
}
