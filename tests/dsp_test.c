/* dsp_test.c: checks of the S-DSP and of the whole sound side with home-made samples.
   cc -O2 -Isrc tests/dsp_test.c src/apu.c src/spc700.c src/dsp.c -lm -o dsp_test
   ./dsp_test          the checks
   ./dsp_test bench    speed */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "apu.h"
#include "spc700.h"
#include "dsp.h"

#define TAU 6.283185307179586

static int failed, checks;
static uint8_t ram[0x10000];
static int16_t o[2];

static void check(int ok, const char *what, double got, double want)
{
    checks++;
    failed += !ok;
    printf("%s  %-46s %10.2f  (want %.2f)\n", ok ? "ok  " : "FAIL", what, got, want);
}
static void near(const char *what, double got, double want, double tol)
{
    check(fabs(got - want) <= tol, what, got, want);
}

/* ---- samples: directory at $1000 ---- */

enum { SQUARE, SINE, SHORT, IMPULSE, SINE1, SINE2, SINE3 };

static void entry(uint8_t *m, int n, int start, int loop)
{
    m[0x1000 + n * 4] = (uint8_t)start; m[0x1001 + n * 4] = (uint8_t)(start >> 8);
    m[0x1002 + n * 4] = (uint8_t)loop;  m[0x1003 + n * 4] = (uint8_t)(loop >> 8);
}

/* what the decoder should make of a nibble, in 15 bit, from the documented fractions */
static double ideal(int filter, int nib, int shift, double p1, double p2)
{
    static const double a[4] = { 0, 15 / 16., 61 / 32., 115 / 64. }, b[4] = { 0, 0, 15 / 16., 13 / 16. };
    return nib * (double)(1 << shift) / 2 + a[filter] * p1 - b[filter] * p2;
}

/* a looped sine of 32 samples: first block plain, the rest with the wanted filter */
static void sine(uint8_t *m, int at, int filter, int blocks, double level)
{
    double p1 = 0, p2 = 0;
    for (int b = 0; b < blocks; b++) {
        int f = b ? filter : 0, best_shift = 0;
        double best = 1e30, bp1 = 0, bp2 = 0;
        uint8_t data[8] = { 0 };
        for (int shift = 0; shift <= 12; shift++) {
            double q1 = p1, q2 = p2, err = 0;
            uint8_t d[8] = { 0 };
            for (int i = 0; i < 16; i++) {
                double want = level * sin(TAU * (b * 16 + i) / 32);
                int n = (int)floor((want - ideal(f, 0, shift, q1, q2)) / (1 << shift) * 2 + .5);
                n = n < -8 ? -8 : n > 7 ? 7 : n;
                double got = ideal(f, n, shift, q1, q2);
                err += (got - want) * (got - want);
                q2 = q1; q1 = got;
                d[i / 2] |= (uint8_t)((n & 15) << (i & 1 ? 0 : 4));
            }
            if (err < best) { best = err; best_shift = shift; bp1 = q1; bp2 = q2; memcpy(data, d, 8); }
        }
        p1 = bp1; p2 = bp2;
        m[at + b * 9] = (uint8_t)(best_shift << 4 | f << 2 | (b == blocks - 1 ? 3 : 0));
        memcpy(m + at + b * 9 + 1, data, 8);
    }
}

static void samples(uint8_t *m)
{
    entry(m, SQUARE, 0x1100, 0x1100);           /* constant level: shows the bare envelope */
    m[0x1100] = 0xB3; memset(m + 0x1101, 0x77, 8);
    entry(m, SHORT, 0x1200, 0x1200);            /* two blocks, no loop */
    m[0x1200] = 0xB0; memset(m + 0x1201, 0x77, 8);
    m[0x1209] = 0xB1; memset(m + 0x120A, 0x77, 8);
    entry(m, IMPULSE, 0x1300, 0x1309);          /* one block of sound, then silence for good */
    m[0x1300] = 0xB0; memset(m + 0x1301, 0x77, 8);
    m[0x1309] = 0x03; memset(m + 0x130A, 0, 8);
    entry(m, SINE, 0x1400, 0x1400);  sine(m, 0x1400, 0, 2, 12000);
    entry(m, SINE1, 0x1500, 0x1509); sine(m, 0x1500, 1, 9, 12000);
    entry(m, SINE2, 0x1600, 0x1609); sine(m, 0x1600, 2, 9, 12000);
    entry(m, SINE3, 0x1700, 0x1709); sine(m, 0x1700, 3, 9, 12000);
}

/* ---- the DSP alone ---- */

static void start(int smp, int pitch, int adsr1, int adsr2, int gain)
{
    static const uint8_t common[][2] = {
        { 0x6C, 0x20 }, { 0x0C, 0x7F }, { 0x1C, 0x7F }, { 0x5D, 0x10 }, { 0x00, 0x7F }, { 0x01, 0x7F }
    };
    memset(ram, 0, sizeof ram);
    samples(ram);
    dsp_reset();
    for (unsigned i = 0; i < sizeof common / 2; i++) dsp_write(common[i][0], common[i][1]);
    dsp_write(2, (uint8_t)pitch); dsp_write(3, (uint8_t)(pitch >> 8));
    dsp_write(4, (uint8_t)smp);
    dsp_write(5, (uint8_t)adsr1); dsp_write(6, (uint8_t)adsr2); dsp_write(7, (uint8_t)gain);
    for (int i = 0; i < 8; i++) dsp_sample(ram, o);
}
static int until_env(int level, int up, int limit)
{
    int n = 0;
    while (n < limit && (up ? dsp.v[0].env < level : dsp.v[0].env > level)) { dsp_sample(ram, o); n++; }
    return n;
}
static void keyed(void)        /* on, and past the delay */
{
    dsp_write(0x4C, 1);
    do dsp_sample(ram, o); while (dsp.v[0].mode == 3 || dsp.v[0].kon_delay);
}

static void test_keyon(void)
{
    for (int odd = 0; odd < 2; odd++) {
        int n = 0;
        start(SQUARE, 0x1000, 0, 0, 0x7F);
        if (odd) dsp_sample(ram, o);
        dsp_write(0x4C, 1);
        do { dsp_sample(ram, o); n++; } while (!o[0] && n < 50);
        /* 1 or 2 until polled, 5 of delay, then the first envelope step is heard */
        near(odd ? "key-on to sound, samples (late)" : "key-on to sound, samples (early)", n, 8 + !odd, 0);
    }
    start(SHORT, 0x1000, 0, 0, 0x7F);
    keyed();
    int n = 0;
    while (dsp.v[0].env && n < 100) { dsp_sample(ram, o); n++; }
    near("last block without loop is cut at its start", n, 5, 1);    /* 12 of 16 are read ahead */
    for (n = 0; n < 40; n++) dsp_sample(ram, o);
    check(dsp_read(0x7C) & 1, "ENDX set", dsp_read(0x7C), 1);
    dsp_write(0x7C, 0xFF);
    check(!dsp_read(0x7C), "ENDX cleared by a write", dsp_read(0x7C), 0);
}

static void test_adsr(void)
{
    /* The published tables, in ms; attack 0 to 1, the falls 1 to 1/10. The falls were worked
       out for a perfect exponential, 589 steps of 1/256. The hardware rounds every step up
       (1 + (env-1 >> 8)) and needs 492 steps to 1/10, 440 instead of 532 to 1/8. */
    static const double attack[16] = { 4100, 2600, 1500, 1000, 640, 380, 260, 160, 96, 64, 40, 24, 16, 10, 6, 0 };
    static const double decay[8] = { 1200, 740, 440, 290, 180, 110, 74, 37 };
    static const double sustain[32] = { 0, 38000, 28000, 24000, 19000, 14000, 12000, 9400, 7100, 5900, 4700, 3500,
        2900, 2400, 1800, 1500, 1200, 880, 740, 590, 440, 370, 290, 220, 180, 150, 110, 92, 74, 55, 37, 18 };
    double worst = 0, off, ms;
    int n, r, env;

    for (r = 0; r < 15; r++) {
        start(SQUARE, 0x1000, 0x80 | r, 0xE0, 0);
        keyed();
        ms = until_env(0x7E0, 1, 400000) / 32.;
        off = fabs(ms / attack[r] - 1);
        if (off > worst) worst = off;
    }
    near("attack 0-14 against the table, worst %", worst * 100, 0, 8);
    start(SQUARE, 0x1000, 0x8F, 0xE0, 0);
    keyed();
    near("attack 15, samples", until_env(0x7FF, 1, 99), 1, 1);

    for (r = 0, worst = 0; r < 8; r++) {
        start(SQUARE, 0x1000, 0x8F | r << 4, 0x00, 0);
        keyed();
        until_env(0x7FF, 1, 99);
        ms = until_env(0x101, 0, 400000) / 32.;    /* sustain level 1/8 is the lowest */
        off = fabs(ms / (decay[r] * 440 / 589) - 1);
        if (off > worst) worst = off;
    }
    near("decay 0-7 against the table, worst %", worst * 100, 0, 8);

    for (r = 1, worst = 0; r < 32; r++) {
        start(SQUARE, 0x1000, 0xFF, 0xE0 | r, 0);
        keyed();
        until_env(0x7FF, 1, 99);
        ms = until_env(0x7FF / 10, 0, 2000000) / 32.;
        off = fabs(ms / (sustain[r] * 492 / 589) - 1);
        if (off > worst) worst = off;
    }
    near("sustain 1-31 against the table, worst %", worst * 100, 0, 8);

    for (r = 0, worst = 0; r < 8; r++) {
        start(SQUARE, 0x1000, 0xFF, r << 5, 0);
        keyed();
        for (n = 0; n < 4000; n++) dsp_sample(ram, o);
        env = dsp.v[0].env;
        worst += r < 7 ? env < (r + 1) * 256 || env > (r + 1) * 256 + 8 : env != 0x7FF;
    }
    near("sustain levels held wrongly", worst, 0, 0);

    start(SQUARE, 0x1000, 0xFF, 0xE0, 0);
    keyed();
    until_env(0x7FF, 1, 99);
    dsp_write(0x5C, 1);
    env = dsp.v[0].env;
    for (n = 0; dsp.v[0].env == env; n++) dsp_sample(ram, o);
    near("key-off release, samples", until_env(0, 0, 9999) + 1, 256, 1);
    dsp_sample(ram, o);
    near("silent after it", abs(o[0]) + abs(o[1]), 0, 0);
}

static void test_gain(void)
{
    start(SQUARE, 0x1000, 0, 0, 0xC0 | 20);        /* rate 20: every 24 samples */
    keyed();
    near("gain linear up, samples", until_env(0x7E0, 1, 99999), 63 * 24, 24);
    start(SQUARE, 0x1000, 0, 0, 0xE0 | 20);
    keyed();
    near("gain bent up, samples", until_env(0x7FF, 1, 99999), (47 + 68) * 24, 24);
    dsp_write(7, 0x80 | 20);
    near("gain linear down, samples", until_env(0, 0, 99999), 64 * 24, 24);
    dsp_write(7, 0x7F);
    dsp_sample(ram, o);
    near("gain direct", dsp.v[0].env, 0x7F0, 0);
    dsp_write(7, 0xA0 | 31);
    near("gain exponential down to 1/10, samples", until_env(204, 0, 99999), 492, 5);
}

static void test_pitch(void)
{
    static const int pitch[] = { 0x0400, 0x0800, 0x1000, 0x1800, 0x3FFF };
    static const char *name[] = { "filter 0", "filter 1", "filter 2", "filter 3" };
    static const int smp[] = { SINE, SINE1, SINE2, SINE3 };
    char what[64];

    for (int i = 0; i < 5; i++) {
        int ups = 0, last = 0, peak = 0;
        double sum = 0;
        start(SINE, pitch[i], 0, 0, 0x7F);
        keyed();
        for (int n = 0; n < 100; n++) dsp_sample(ram, o);
        for (int n = 0; n < 32000; n++, last = o[0]) {
            dsp_sample(ram, o);
            ups += last < 0 && o[0] >= 0;
            sum += o[0];
            if (abs(o[0]) > peak) peak = abs(o[0]);
        }
        sprintf(what, "sine at pitch %04X, Hz", pitch[i]);
        near(what, ups, 1000. * pitch[i] / 0x1000, 1);
        near("   mean (DC)", sum / 32000, 0, 60);
        if (pitch[i] == 0x1000) near("   peak", peak, 24000 * .99 * .992 * .992, 700);
    }
    for (int i = 0; i < 4; i++) {
        double si = 0, co = 0, all = 0, rest;
        start(smp[i], 0x1000, 0, 0, 0x7F);
        keyed();
        for (int n = 0; n < 160; n++) dsp_sample(ram, o);
        for (int n = 0; n < 3200; n++) {
            dsp_sample(ram, o);
            si += o[0] * sin(TAU * n / 32); co += o[0] * cos(TAU * n / 32); all += (double)o[0] * o[0];
        }
        rest = all - (si * si + co * co) * 2 / 3200;
        sprintf(what, "sine through %s, signal/rest in dB", name[i]);
        check(10 * log10(all / rest) > 24, what, 10 * log10(all / rest), 24);
    }
    /* voice 1 modulated by a constant voice 0 at half level: pitch goes up by that part */
    start(SQUARE, 0x1000, 0, 0, 0x7F);
    for (int r = 0; r < 8; r++) dsp_write((uint8_t)(0x10 + r), dsp_read((uint8_t)r));
    dsp_write(0x14, SINE); dsp_write(0, 0); dsp_write(1, 0);
    dsp_write(0x2D, 2); dsp_write(0x4C, 3);
    for (int n = 0; n < 100; n++) dsp_sample(ram, o);
    int ups = 0, last = 0;
    for (int n = 0; n < 32000; n++, last = o[0]) { dsp_sample(ram, o); ups += last < 0 && o[0] >= 0; }
    near("pitch modulation, Hz", ups, 1000 * (1 + 14336 * .992 / 32768), 3);
}

static void test_echo(void)
{
    for (int edl = 1; edl < 16; edl += 7) {
        int t = 0, dry = -1, wet = -1, again = -1, dry_peak = 0, wet_peak = 0, again_peak = 0, len = edl * 512;
        char what[64];
        start(IMPULSE, 0x1000, 0, 0, 0x7F);
        dsp_write(0x6D, 0x80); dsp_write(0x7D, (uint8_t)edl); dsp_write(0x4D, 1);
        dsp_write(0x7F, 0x7F);                     /* the newest tap only: no delay of its own */
        dsp_write(0x2C, 0x40); dsp_write(0x3C, 0x40); dsp_write(0x0D, 0x40); dsp_write(0x6C, 0);
        for (int i = 0; i < 9000; i++) dsp_sample(ram, o);
        dsp_write(0x4C, 1);
        for (; t < len * 2 + 400; t++) {
            int v;
            dsp_sample(ram, o);
            v = abs(o[0]);
            if (v > 20 && dry < 0) dry = t;
            if (dry < 0) continue;
            if (t < dry + len / 2) { if (v > dry_peak) dry_peak = v; }
            else if (t < dry + len * 3 / 2) { if (v > 20 && wet < 0) wet = t; if (v > wet_peak) wet_peak = v; }
            else { if (v > 20 && again < 0) again = t; if (v > again_peak) again_peak = v; }
        }
        sprintf(what, "echo with EDL %d comes after, samples", edl);
        near(what, wet - dry, len, 1);
        near("   level against dry, %", 100. * wet_peak / dry_peak, 50, 2);
        near("   second echo against first, %", 100. * again_peak / wet_peak, 50, 2);
    }
    start(SQUARE, 0x1000, 0, 0, 0x7F);
    dsp_write(0x6D, 0x80); dsp_write(0x7D, 1); dsp_write(0x4D, 1); dsp_write(0x4C, 1);
    int n, used = 0;
    for (n = 0; n < 2000; n++) dsp_sample(ram, o);
    for (n = 0x8000; n < 0x8800; n++) used |= ram[n];
    near("echo memory untouched when writes are off", used, 0, 0);
    dsp_write(0x6C, 0);
    for (n = 0; n < 2000; n++) dsp_sample(ram, o);
    for (n = 0x8800; n < 0x9000; n++) used |= ram[n];
    check(!used && ram[0x87FE] | ram[0x87FF], "echo fills exactly its memory when on", ram[0x87FF], 1);
}

static void test_noise(void)
{
    static const int len[] = { 0, 2048, 1536, 1280, 1024, 768, 640, 512, 384, 320, 256, 192, 160, 128, 96, 80,
        64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4, 3, 2, 1 };
    int bad = 0, n, last, period = 0;
    double sum = 0;

    for (int r = 0; r < 32; r++) {
        int moves = 0, want = r ? 30720 / len[r] : 0;
        start(SQUARE, 0x1000, 0, 0, 0x7F);
        dsp_write(0x6C, (uint8_t)(0x20 | r));
        for (n = 0; n < 30720; n++, moves += dsp.noise != last) { last = dsp.noise; dsp_sample(ram, o); }
        bad += moves != want;
    }
    near("noise rates that are off", bad, 0, 0);
    dsp_write(0x3D, 1);
    keyed();
    last = dsp.noise;
    do { dsp_sample(ram, o); period++; sum += o[0]; } while (dsp.noise != last && period < 40000);
    near("noise repeats after, samples", period, 32767, 0);
    near("   mean (DC)", sum / period, 0, 60);
}

/* ---- the whole sound side, driven the way a game does it ---- */

static const uint8_t program[] = {
    0x8F, 0x08, 0xFA,          /* mov $FA,#8     timer 0: 1000 a second */
    0x8F, 0x40, 0xFC,          /* mov $FC,#64    timer 2: 1000 a second */
    0x8F, 0x05, 0xF1,          /* mov $F1,#5     both on, boot area off */
    /* loop: */
    0xE4, 0xFD, 0x60, 0x84, 0x10, 0xC4, 0x10, 0xE8, 0x00, 0x84, 0x11, 0xC4, 0x11,  /* $10/$11 += $FD */
    0xE4, 0xFF, 0x60, 0x84, 0x12, 0xC4, 0x12, 0xE8, 0x00, 0x84, 0x13, 0xC4, 0x13,  /* $12/$13 += $FF */
    0xE4, 0xF5, 0x48, 0xFF, 0xC4, 0xF5,  /* port 1 = ~port 1 */
    0xE4, 0xF4, 0x68, 0xEE, 0xD0, 0xDA,  /* until port 0 is $EE */
    0x8F, 0x80, 0xF1,          /* mov $F1,#$80 */
    0x5F, 0xC0, 0xFF           /* jmp $FFC0 */
};

static int wait_port(int i, int v)
{
    for (int n = 0; n < 5000; n++) {
        if (apu_port_read(i) == v) return 1;
        apu_run(3);
    }
    return 0;
}
static void put16(int i, int v)          /* a 16-bit store: the second byte comes a little later */
{
    apu_port_write(i, (uint8_t)v);
    apu_run(1);
    apu_port_write(i + 1, (uint8_t)(v >> 8));
}
static int send(int *first, int *kick, int at, const uint8_t *data, int len)
{
    put16(2, at);
    apu_port_write(1, 1);
    apu_port_write(0, (uint8_t)*kick);
    if (*first ? !wait_port(0, 0xCC) : !wait_port(0, *kick)) return 0;
    *first = 0;
    for (int i = 0; i < len; i++) {
        put16(0, (i & 0xFF) | data[i] << 8);
        if (!wait_port(0, i & 0xFF)) return 0;
    }
    *kick = ((len - 1) & 0xFF) + 3;
    if (!(*kick & 0xFF)) *kick += 3;
    *kick &= 0xFF;
    return 1;
}
static int boot(const uint8_t *data, int len)
{
    int first = 1, kick = 0xCC;
    if (!wait_port(0, 0xAA) || !wait_port(1, 0xBB)) return 0;
    if (!send(&first, &kick, 0x0200, program, sizeof program) || !send(&first, &kick, 0x2FF0, data, len)) return 0;
    put16(2, 0x0200);
    put16(0, kick);
    return wait_port(0, kick);
}

static void test_apu(void)
{
    static uint8_t data[1000];
    static int16_t snd[4096][2], snd2[4096][2];
    int n, got = 0, bad = 0;
    uint8_t *state = malloc((size_t)apu_state_size());

    for (n = 0; n < 1000; n++) data[n] = (uint8_t)(n * 7 + (n >> 8));
    apu_reset();
    apu_ram[5] = 1;
    n = boot(data, sizeof data);
    check(n, "upload through the ports", n, 1);
    for (n = 0; n < 1000; n++) bad += apu_ram[0x2FF0 + n] != data[n];
    near("   wrong bytes", bad, 0, 0);
    near("   page 0 cleared", apu_ram[5], 0, 0);
    apu_run(100);
    apu_port_write(1, 0x5A);
    apu_run(200);
    near("program answers", apu_port_read(1), 0xA5, 0);

    while (apu_samples(snd[0], 4096)) ;
    apu_ram[0x10] = apu_ram[0x11] = apu_ram[0x12] = apu_ram[0x13] = 0;
    for (n = 0; n < 1000; n++) { apu_run(1024); got += apu_samples(snd[0], 4096); }
    near("samples in a second", got, 32000, 1);
    near("timer 0 at target 8, ticks in a second", apu_ram[0x10] | apu_ram[0x11] << 8, 1000, 1);
    near("timer 2 at target 64, ticks in a second", apu_ram[0x12] | apu_ram[0x13] << 8, 1000, 1);

    samples(apu_ram);
    dsp_write(0x6C, 0x10); dsp_write(0x0C, 0x7F); dsp_write(0x1C, 0x7F); dsp_write(0x5D, 0x10);
    dsp_write(0x6D, 0x80); dsp_write(0x7D, 2); dsp_write(0x4D, 1); dsp_write(0x2C, 0x40); dsp_write(0x7F, 0x7F);
    dsp_write(0, 0x7F); dsp_write(1, 0x40); dsp_write(3, 0x0B); dsp_write(4, SINE2); dsp_write(5, 0xAA); dsp_write(6, 0x6A);
    dsp_write(0x4C, 1);
    apu_run(5001);
    while (apu_samples(snd[0], 4096)) ;
    apu_state_save(state);
    apu_run(100000);
    n = apu_samples(snd[0], 4096);
    apu_run(77777);
    apu_state_load(state);
    while (apu_samples(snd2[0], 4096)) ;
    apu_run(100000);
    check(n > 3000 && apu_samples(snd2[0], 4096) == n && !memcmp(snd, snd2, (size_t)n * 4) && abs(snd[n / 2][0]) + abs(snd[n / 2 + 5][0]),
          "save state plays the same again, samples", n, 3125);
    free(state);

    apu_run(1024 * 1000);
    near("full buffer keeps the newest, pairs", apu_samples(snd[0], 4096), 4096, 0);
    while (apu_samples(snd[0], 4096)) ;

    apu_port_write(0, 0xEE);
    n = wait_port(0, 0xAA) && boot(data, 300);
    check(n, "back into the boot area and uploaded again", n, 1);
}

static void bench(void)
{
    static int16_t snd[4096][2];
    static uint8_t data[4];
    clock_t t0;
    int seconds = 60;
    double s;

    apu_reset();
    boot(data, 4);
    samples(apu_ram);
    dsp_write(0x6C, 0); dsp_write(0x0C, 0x7F); dsp_write(0x1C, 0x7F); dsp_write(0x5D, 0x10);
    dsp_write(0x6D, 0x80); dsp_write(0x7D, 5); dsp_write(0x4D, 0xFF); dsp_write(0x2C, 0x40); dsp_write(0x3C, 0x40);
    for (int i = 0; i < 8; i++) {
        uint8_t b = (uint8_t)(i << 4);
        dsp_write(b | 15, 0x10); dsp_write(b, 0x20); dsp_write(b | 1, 0x20);
        dsp_write(b | 2, (uint8_t)(i * 37)); dsp_write(b | 3, (uint8_t)(6 + i));
        dsp_write(b | 4, (uint8_t)(i & 1 ? SINE2 : SINE3));
        dsp_write(b | 5, 0xFA); dsp_write(b | 6, 0xE8 | (i & 3));
    }
    t0 = clock();
    for (int n = 0; n < seconds * 60; n++) {
        if (n % 30 == 0) dsp_write(0x4C, 0xFF);
        for (int i = 0; i < 262; i++) apu_run(65);
        apu_samples(snd[0], 4096);
    }
    s = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("8 voices, echo on: %.0f times real time\n", seconds / s);
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "bench")) { bench(); return 0; }
    test_keyon();
    test_adsr();
    test_gain();
    test_pitch();
    test_echo();
    test_noise();
    test_apu();
    printf("%d of %d checks right\n", checks - failed, checks);
    return failed != 0;
}
