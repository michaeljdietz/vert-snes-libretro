/* dsp.c: the S-DSP, one whole sample at a time.
   Rounding, clamping and the order of the steps follow the hardware; registers are read once
   per sample rather than on their exact cycle. */
#include <string.h>
#include "dsp.h"

dsp_t dsp;

enum { VOLL, VOLR, PITCHL, PITCHH, SRCN, ADSR1, ADSR2, GAIN, ENVX, OUTX };
enum {
    MVOLL = 0x0C, MVOLR = 0x1C, EVOLL = 0x2C, EVOLR = 0x3C, KON = 0x4C, KOFF = 0x5C,
    FLG = 0x6C, ENDX = 0x7C, EFB = 0x0D, PMON = 0x2D, NON = 0x3D, EON = 0x4D,
    DIR = 0x5D, ESA = 0x6D, EDL = 0x7D, FIR = 0x0F
};
enum { ATTACK, DECAY, SUSTAIN, RELEASE };

/* Measured hardware values (the numbers were taken from LakeSnes, MIT).
   For any fraction the four that are used together add up to 2047..2049, so a loud sample
   can go just over full scale. */
static const int16_t gauss[512] = {
       0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
       1,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1,    2,    2,    2,    2,    2,
       2,    2,    3,    3,    3,    3,    3,    4,    4,    4,    4,    4,    5,    5,    5,    5,
       6,    6,    6,    6,    7,    7,    7,    8,    8,    8,    9,    9,    9,   10,   10,   10,
      11,   11,   11,   12,   12,   13,   13,   14,   14,   15,   15,   15,   16,   16,   17,   17,
      18,   19,   19,   20,   20,   21,   21,   22,   23,   23,   24,   24,   25,   26,   27,   27,
      28,   29,   29,   30,   31,   32,   32,   33,   34,   35,   36,   36,   37,   38,   39,   40,
      41,   42,   43,   44,   45,   46,   47,   48,   49,   50,   51,   52,   53,   54,   55,   56,
      58,   59,   60,   61,   62,   64,   65,   66,   67,   69,   70,   71,   73,   74,   76,   77,
      78,   80,   81,   83,   84,   86,   87,   89,   90,   92,   94,   95,   97,   99,  100,  102,
     104,  106,  107,  109,  111,  113,  115,  117,  118,  120,  122,  124,  126,  128,  130,  132,
     134,  137,  139,  141,  143,  145,  147,  150,  152,  154,  156,  159,  161,  163,  166,  168,
     171,  173,  175,  178,  180,  183,  186,  188,  191,  193,  196,  199,  201,  204,  207,  210,
     212,  215,  218,  221,  224,  227,  230,  233,  236,  239,  242,  245,  248,  251,  254,  257,
     260,  263,  267,  270,  273,  276,  280,  283,  286,  290,  293,  297,  300,  304,  307,  311,
     314,  318,  321,  325,  328,  332,  336,  339,  343,  347,  351,  354,  358,  362,  366,  370,
     374,  378,  381,  385,  389,  393,  397,  401,  405,  410,  414,  418,  422,  426,  430,  434,
     439,  443,  447,  451,  456,  460,  464,  469,  473,  477,  482,  486,  491,  495,  499,  504,
     508,  513,  517,  522,  527,  531,  536,  540,  545,  550,  554,  559,  563,  568,  573,  577,
     582,  587,  592,  596,  601,  606,  611,  615,  620,  625,  630,  635,  640,  644,  649,  654,
     659,  664,  669,  674,  678,  683,  688,  693,  698,  703,  708,  713,  718,  723,  728,  732,
     737,  742,  747,  752,  757,  762,  767,  772,  777,  782,  787,  792,  797,  802,  806,  811,
     816,  821,  826,  831,  836,  841,  846,  851,  855,  860,  865,  870,  875,  880,  884,  889,
     894,  899,  904,  908,  913,  918,  923,  927,  932,  937,  941,  946,  951,  955,  960,  965,
     969,  974,  978,  983,  988,  992,  997, 1001, 1005, 1010, 1014, 1019, 1023, 1027, 1032, 1036,
    1040, 1045, 1049, 1053, 1057, 1061, 1066, 1070, 1074, 1078, 1082, 1086, 1090, 1094, 1098, 1102,
    1106, 1109, 1113, 1117, 1121, 1125, 1128, 1132, 1136, 1139, 1143, 1146, 1150, 1153, 1157, 1160,
    1164, 1167, 1170, 1174, 1177, 1180, 1183, 1186, 1190, 1193, 1196, 1199, 1202, 1205, 1207, 1210,
    1213, 1216, 1219, 1221, 1224, 1227, 1229, 1232, 1234, 1237, 1239, 1241, 1244, 1246, 1248, 1251,
    1253, 1255, 1257, 1259, 1261, 1263, 1265, 1267, 1269, 1270, 1272, 1274, 1275, 1277, 1279, 1280,
    1282, 1283, 1284, 1286, 1287, 1288, 1290, 1291, 1292, 1293, 1294, 1295, 1296, 1297, 1297, 1298,
    1299, 1300, 1300, 1301, 1302, 1302, 1303, 1303, 1303, 1304, 1304, 1304, 1304, 1304, 1305, 1305,};

/* All rates come from one counter; a rate fires when (counter + offset) is a multiple. */
#define COUNTER_TOP (2048 * 5 * 3)
static const uint16_t rate_len[32] = {
    0, 2048, 1536, 1280, 1024, 768, 640, 512, 384, 320, 256, 192, 160, 128, 96, 80,
    64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4, 3, 2, 1
};
static const uint16_t rate_ofs[32] = {
    0, 0, 1040, 536, 0, 1040, 536, 0, 1040, 536, 0, 1040, 536, 0, 1040, 536,
    0, 1040, 536, 0, 1040, 536, 0, 1040, 536, 0, 1040, 536, 0, 1040, 0, 0
};

static inline int fires(int rate)
{
    return rate == 31 || (rate && (uint32_t)(dsp.counter + rate_ofs[rate]) % rate_len[rate] == 0);
}

static inline int clamp16(int v)
{
    return v == (int16_t)v ? v : v < 0 ? -32768 : 32767;
}

static inline int word(const uint8_t *ram, int a)
{
    return ram[a & 0xFFFF] | ram[(a + 1) & 0xFFFF] << 8;
}

void dsp_reset(void)
{
    memset(&dsp, 0, sizeof dsp);
    dsp.reg[FLG] = 0xE0;
    dsp.noise = 0x4000;
    dsp.odd = 1;
    for (int i = 0; i < 8; i++) {
        dsp.v[i].mode = RELEASE;
        dsp.v[i].block_at = 1;
    }
}

uint8_t dsp_read(uint8_t r)
{
    return dsp.reg[r & 0x7F];
}

void dsp_write(uint8_t r, uint8_t v)
{
    if (r & 0x80) return;
    dsp.reg[r] = v;
    if (r == KON) dsp.kon_new = v;
    if (r == ENDX) dsp.reg[ENDX] = 0;
}

/* four samples out of two BRR bytes */
static void decode(voice_t *v, const uint8_t *ram, int header)
{
    int at = v->addr + v->block_at, filter = header >> 2 & 3, shift = header >> 4;
    int in = (int16_t)(ram[at & 0xFFFF] << 8 | ram[(at + 1) & 0xFFFF]);
    int16_t *out = v->buf + v->buf_at;
    int p1 = out[11], p2 = out[10] >> 1;

    for (int i = 0; i < 4; i++, in = (int16_t)(in * 16)) {
        int s = in >> 12;
        if (shift < 13) s = (s * (1 << shift)) >> 1;
        else s = s < 0 ? -0x800 : 0;
        switch (filter) {
        case 1: s += (p1 >> 1) + (-p1 >> 5); break;
        case 2: s += p1 - p2 + (p2 >> 4) + ((p1 * -3) >> 6); break;
        case 3: s += p1 - p2 + ((p1 * -13) >> 7) + ((p2 * 3) >> 4); break;
        }
        s = (int16_t)(clamp16(s) * 2);         /* 15 bit: loud peaks wrap round */
        out[i] = out[i + 12] = (int16_t)s;
        p2 = p1 >> 1;
        p1 = s;
    }
    v->buf_at = v->buf_at == 8 ? 0 : v->buf_at + 4;
}

static inline int interpolate(const voice_t *v)
{
    const int16_t *s = v->buf + v->buf_at + (v->pos >> 12);
    int f = v->pos >> 4 & 0xFF;
    int out = (gauss[255 - f] * s[0] >> 11) + (gauss[511 - f] * s[1] >> 11) +
              (gauss[256 + f] * s[2] >> 11);
    out = (int16_t)out + (gauss[f] * s[3] >> 11);      /* the first three wrap, the last clamps */
    return clamp16(out) & ~1;
}

static void envelope(voice_t *v, const uint8_t *r)
{
    int env = v->env, rate, level = r[ADSR2];

    if (v->mode == RELEASE) {
        v->env = env > 8 ? env - 8 : 0;
        return;
    }
    if (r[ADSR1] & 0x80) {
        if (v->mode == ATTACK) {
            rate = (r[ADSR1] & 15) * 2 + 1;
            env += rate < 31 ? 0x20 : 0x400;
        } else {
            rate = v->mode == DECAY ? (r[ADSR1] >> 3 & 14) + 16 : level & 31;
            env--;
            env -= env >> 8;
        }
    } else {
        level = r[GAIN];
        rate = level & 31;
        switch (level >> 5) {
        default: env = level * 16; rate = 31; break;
        case 4: env -= 0x20; break;
        case 5: env--; env -= env >> 8; break;
        case 6: env += 0x20; break;
        case 7: env += (uint32_t)v->env_raw >= 0x600 ? 8 : 0x20; break;
        }
    }
    /* the level is the top bits of whichever register was in use, GAIN too */
    if (v->mode == DECAY && env >> 8 == level >> 5) v->mode = SUSTAIN;
    v->env_raw = env;
    if ((uint32_t)env > 0x7FF) {
        env = env < 0 ? 0 : 0x7FF;
        if (v->mode == ATTACK) v->mode = DECAY;
    }
    if (env != v->env && fires(rate)) v->env = env;
}

void dsp_sample(uint8_t *ram, int16_t out[2])
{
    uint8_t *reg = dsp.reg;
    int main_l = 0, main_r = 0, echo_l = 0, echo_r = 0, prev = 0;
    int dir = reg[DIR] << 8, flg = reg[FLG], noise = (int16_t)(dsp.noise * 2);
    int pmon = reg[PMON] & ~1, non = reg[NON], eon = reg[EON];
    int kon = dsp.odd ? dsp.kon : 0, koff = dsp.odd ? dsp.koff : 0;

    for (int i = 0; i < 8; i++) {
        voice_t *v = &dsp.v[i];
        uint8_t *r = reg + i * 16;
        int bit = 1 << i, header = ram[v->addr], s = 0, env;
        int pitch = (r[PITCHL] | r[PITCHH] << 8) & 0x3FFF;

        if (pmon & bit) pitch += ((prev >> 5) * pitch) >> 10;

        if (v->kon_delay) {
            if (v->kon_delay == 5) {
                v->addr = (uint16_t)word(ram, dir + r[SRCN] * 4);
                v->block_at = 1;
                v->buf_at = 0;
                header = 0;
            }
            v->env = v->env_raw = 0;
            v->pos = --v->kon_delay & 3 ? 0x4000 : 0;  /* fills the buffer in three samples */
            pitch = 0;
        }

        env = v->env;
        if (env) {
            s = non & bit ? noise : interpolate(v);
            s = (s * env >> 11) & ~1;
        }
        prev = s;
        r[ENVX] = (uint8_t)(env >> 4);
        r[OUTX] = (uint8_t)(s >> 8);

        /* a last block without loop bit is silent from its first sample */
        if (flg & 0x80 || (header & 3) == 1) {
            v->mode = RELEASE;
            v->env = 0;
        }
        if (koff & bit) v->mode = RELEASE;
        if (kon & bit) {
            v->kon_delay = 5;
            v->mode = ATTACK;
            reg[ENDX] &= ~bit;
        }
        if (!v->kon_delay) envelope(v, r);

        if (v->pos >= 0x4000) {
            decode(v, ram, header);
            if ((v->block_at += 2) >= 9) {
                v->block_at = 1;
                v->addr += 9;
                if (header & 1) {
                    v->addr = (uint16_t)word(ram, dir + r[SRCN] * 4 + 2);
                    if (v->kon_delay != 5) reg[ENDX] |= bit;
                }
            }
        }
        v->pos = (v->pos & 0x3FFF) + pitch;
        if (v->pos > 0x7FFF) v->pos = 0x7FFF;

        if (s) {
            int l = s * (int8_t)r[VOLL] >> 7, rr = s * (int8_t)r[VOLR] >> 7;
            main_l = clamp16(main_l + l);
            main_r = clamp16(main_r + rr);
            if (eon & bit) {
                echo_l = clamp16(echo_l + l);
                echo_r = clamp16(echo_r + rr);
            }
        }
    }

    int mixed[2] = { main_l, main_r }, send[2] = { echo_l, echo_r };
    int at = ((dsp.echo_page << 8) + dsp.echo_at) & 0xFFFF;

    dsp.hist_at = (dsp.hist_at + 1) & 7;
    for (int c = 0; c < 2; c++) {
        int16_t *h = dsp.hist[c] + dsp.hist_at;
        int sum = 0, wet, ea = at + c * 2;

        h[0] = h[8] = (int16_t)((int16_t)word(ram, ea) >> 1);
        for (int i = 0; i < 7; i++) sum += h[i + 1] * (int8_t)reg[FIR + i * 16] >> 6;
        sum = (int16_t)sum + (int16_t)(h[8] * (int8_t)reg[FIR + 7 * 16] >> 6);
        wet = clamp16(sum) & ~1;

        out[c] = flg & 0x40 ? 0 : (int16_t)clamp16(
            (int16_t)(mixed[c] * (int8_t)reg[MVOLL + c * 16] >> 7) +
            (int16_t)(wet * (int8_t)reg[EVOLL + c * 16] >> 7));

        if (!(flg & 0x20)) {
            int back = clamp16(send[c] + (int16_t)(wet * (int8_t)reg[EFB] >> 7)) & ~1;
            ram[ea & 0xFFFF] = (uint8_t)back;
            ram[(ea + 1) & 0xFFFF] = (uint8_t)(back >> 8);
        }
    }
    /* a new delay counts only from the next lap on, a new page from the next sample */
    if (!dsp.echo_at) dsp.echo_len = (reg[EDL] & 15) << 11;
    dsp.echo_at += 4;
    if (dsp.echo_at >= dsp.echo_len) dsp.echo_at = 0;
    dsp.echo_page = reg[ESA];

    /* KON and KOFF are looked at every other sample; a KON is forgotten once acted on */
    if ((dsp.odd ^= 1)) {
        dsp.kon_new &= ~dsp.kon;
        dsp.kon = dsp.kon_new;
        dsp.koff = reg[KOFF];
    }
    dsp.counter = dsp.counter ? dsp.counter - 1 : COUNTER_TOP - 1;
    if (fires(flg & 31))
        dsp.noise = dsp.noise >> 1 | ((dsp.noise ^ dsp.noise >> 1) & 1) << 14;
}
