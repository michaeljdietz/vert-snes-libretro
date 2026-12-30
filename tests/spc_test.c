/* spc_test.c: the SPC700 against the SingleStepTests vectors: registers, memory, and every
   bus step in order.
   python3 -I tests/spc_vectors.py ~/testdata/spc700
   cc -O2 -DVS_SPC_TEST -Isrc tests/spc_test.c src/spc700.c -o spc_test
   ./spc_test ~/testdata/spc700/vectors.txt */
#include <stdio.h>
#include <string.h>
#include "spc700.h"

uint8_t t_read(uint16_t a);
void    t_write(uint16_t a, uint8_t v);
void    t_idle(void);

static uint8_t mem[0x10000];
static struct { int kind, ad, v; } want[32];
static int steps, wanted, bad_bus;

static void step(int kind, int ad, int v)
{
    if (steps >= wanted || want[steps].kind != kind ||
        (want[steps].ad >= 0 && want[steps].ad != ad) || (want[steps].v >= 0 && want[steps].v != v))
        bad_bus = 1;
    steps++;
}
uint8_t t_read(uint16_t a)             { step(0, a, mem[a]); return mem[a]; }
void    t_write(uint16_t a, uint8_t v) { step(1, a, v); mem[a] = v; }
void    t_idle(void)                   { step(2, -1, -1); }

static int num(FILE *f)
{
    int v;
    return fscanf(f, "%d", &v) == 1 ? v : -2;
}

int main(int argc, char **argv)
{
    int op, i, k, total = 0, good = 0, bad_ops = 0, bad_in_op = 0, last = -1;
    FILE *f = argc == 2 ? fopen(argv[1], "r") : 0;
    if (!f) { fprintf(stderr, "usage: spc_test vectors.txt\n"); return 2; }

    while ((op = num(f)) >= 0) {
        int r[2][7], ad[2][32], v[2][32], bad_reg, bad_mem = 0, bad_clk;
        if (op != last) { bad_ops += bad_in_op != 0; bad_in_op = 0; last = op; }
        for (k = 0; k < 2; k++) for (i = 0; i < 7; i++) r[k][i] = num(f);
        if (r[0][6] > 32 || r[1][6] > 32) return 2;
        for (k = 0; k < 2; k++) for (i = 0; i < r[k][6]; i++) { ad[k][i] = num(f) & 0xFFFF; v[k][i] = num(f); }
        if ((wanted = num(f)) > 32) return 2;
        for (i = 0; i < wanted; i++) { want[i].kind = num(f); want[i].ad = num(f); want[i].v = num(f); }

        for (i = 0; i < r[0][6]; i++) mem[ad[0][i]] = (uint8_t)v[0][i];
        memset(&spc, 0, sizeof spc);
        spc.pc = (uint16_t)r[0][0];
        spc.a = (uint8_t)r[0][1]; spc.x = (uint8_t)r[0][2]; spc.y = (uint8_t)r[0][3];
        spc.sp = (uint8_t)r[0][4]; spc.psw = (uint8_t)r[0][5];
        steps = bad_bus = 0;
        spc_run(1);

        bad_reg = spc.pc != r[1][0] || spc.a != r[1][1] || spc.x != r[1][2] || spc.y != r[1][3] ||
                  spc.sp != r[1][4] || spc.psw != r[1][5];
        for (i = 0; i < r[1][6]; i++) bad_mem |= mem[ad[1][i]] != v[1][i];
        bad_clk = steps != wanted || (int)spc.clk != wanted;
        total++;
        if (bad_reg || bad_mem || bad_clk || bad_bus) {
            if (!bad_in_op++) printf("%02X:%s%s%s%s\n", op, bad_reg ? " registers" : "",
                                     bad_mem ? " memory" : "", bad_clk ? " cycles" : "", bad_bus ? " bus order" : "");
        } else good++;
    }
    bad_ops += bad_in_op != 0;
    printf("%d of %d cases right, %d opcodes with failures\n", good, total, bad_ops);
    return good != total || total == 0;
}
