/* cpu_test.c: runs cpu.c against the vectors packed by cpu_vectors.py, then a few interrupt tests

   cc -std=c99 -O2 -Wall -Wextra -DVS_CPU_TEST -Isrc tests/cpu_test.c src/cpu.c -o /tmp/cpu_test
   /tmp/cpu_test /home/claude/testdata/65816/vectors.bin

   Checked for every case: registers, memory, and the list of bus cycles. Reads and
   writes must have the right address and value, idle cycles only the right place.

   Two kinds of vector do not end after one cpu_step():
   - MVN/MVP: a vector is the whole block move, a cpu_step() is one byte. Stepped
     until the instruction is done, all cycles are compared.
   - WAI/STP: the vector has one cycle more than the instruction, the first one spent
     waiting. That is a second cpu_step() here. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cpu.h"
#include "bus.h"

typedef struct { uint32_t cell; char kind; } cycle_t;   /* cell: address | value << 24 */

static uint8_t mem[1 << 24];
static cycle_t trace[0x10000];
static unsigned traced;

static void record(uint32_t addr, uint8_t v, char kind) {
    if (traced == sizeof trace / sizeof *trace) { puts("runaway instruction"); exit(1); }
    trace[traced++] = (cycle_t){ addr | (uint32_t)v << 24, kind };
}
uint8_t bus_read(uint32_t addr) {
    addr &= 0xFFFFFF;
    record(addr, mem[addr], 'r');
    return mem[addr];
}
void bus_write(uint32_t addr, uint8_t v) {
    addr &= 0xFFFFFF;
    mem[addr] = v;
    record(addr, v, 'w');
}
void bus_idle(void) { record(0, 0, 'i'); }

/* ---- vectors ---- */

static const uint8_t *in, *in_end;

static uint32_t get(int bytes) {
    uint32_t v = 0;
    if (in_end - in < bytes) { puts("vector file is cut short"); exit(1); }
    for (int i = 0; i < bytes; i++) v |= (uint32_t)*in++ << 8 * i;
    return v;
}

static cpu_t get_cpu(void) {
    cpu_t r = { 0 };
    r.pc = get(2); r.s = get(2); r.p = get(2); r.a = get(2); r.x = get(2); r.y = get(2);
    r.dbr = get(2); r.d = get(2); r.pbr = get(2); r.e = get(2);
    /* The vectors start emulation mode with any S; the chip holds its high byte at 1. */
    if (r.e) r.s = 0x100 | (r.s & 0xFF);
    return r;
}

static int same_regs(const cpu_t *a, const cpu_t *b) {
    return a->pc == b->pc && a->s == b->s && a->p == b->p && a->a == b->a && a->x == b->x && a->y == b->y &&
           a->dbr == b->dbr && a->d == b->d && a->pbr == b->pbr && a->e == b->e;
}

static void show(const char *what, const cpu_t *r) {
    printf("  %s pc %02x:%04x a %04x x %04x y %04x s %04x d %04x dbr %02x p %02x e %d\n",
           what, r->pbr, r->pc, r->a, r->x, r->y, r->s, r->d, r->dbr, r->p, r->e);
}

/* returns 0 if the case passes, else what went wrong */
static const char *run_case(int op, int verbose) {
    static cycle_t want[0x10000];
    const char *bad = 0;
    cpu_t start = get_cpu(), end = get_cpu();

    for (unsigned n = get(2); n; n--) { uint32_t c = get(4); mem[c & 0xFFFFFF] = c >> 24; }
    const uint8_t *after = in;
    in += 4 * get(2);
    unsigned cycles = get(2);
    for (unsigned i = 0; i < cycles; i++) { want[i].cell = get(4); want[i].kind = get(1); }
    const uint8_t *next = in;

    traced = 0;
    cpu = start;
    cpu_step();
    if (op == 0x44 || op == 0x54) while (cpu.pc == start.pc && traced < cycles) cpu_step();
    if (op == 0xCB || op == 0xDB) cpu_step();

    if (!same_regs(&cpu, &end)) bad = "registers";
    if (cpu.waiting != (op == 0xCB) || cpu.stopped != (op == 0xDB)) bad = "waiting/stopped";
    in = after;
    for (unsigned n = get(2); n; n--) {
        uint32_t c = get(4);
        if (mem[c & 0xFFFFFF] != c >> 24) bad = "memory";
        mem[c & 0xFFFFFF] = 0;
    }
    in = next;
    if (traced != cycles) bad = bad ? bad : "number of cycles";
    for (unsigned i = 0; i < cycles && i < traced; i++)
        if (trace[i].kind != want[i].kind || trace[i].cell != want[i].cell) bad = bad ? bad : "bus cycles";

    if (bad && verbose) {
        show("start", &start); show("want ", &end); show("got  ", &cpu);
        for (unsigned i = 0; i < 12 && (i < cycles || i < traced); i++) {
            printf("  %2u", i);
            if (i < cycles) printf("  want %c %06x %02x", want[i].kind, want[i].cell & 0xFFFFFF, want[i].cell >> 24);
            else printf("  want -          ");
            if (i < traced) printf("  got %c %06x %02x", trace[i].kind, trace[i].cell & 0xFFFFFF, trace[i].cell >> 24);
            puts("");
        }
    }
    for (unsigned i = 0; i < traced; i++) if (trace[i].kind == 'w') mem[trace[i].cell & 0xFFFFFF] = 0;
    return bad;
}

static int run_vectors(const char *path) {
    static unsigned pass[2][256], fail[2][256];
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    uint8_t *data = malloc(size > 0 ? size : 1);
    if (!data || size < 8 || fread(data, 1, size, f) != (size_t)size || memcmp(data, "V816", 4)) {
        printf("%s is not a vector file\n", path);
        return 1;
    }
    fclose(f);
    in = data + 4;
    in_end = data + size;

    for (uint32_t n = get(4); n; n--) {
        int op = get(1), e = get(1), number = get(2);
        const char *bad = run_case(op, !fail[e][op]);
        if (!bad) { pass[e][op]++; continue; }
        if (!fail[e][op]++) printf("^ %02x %c case %d: %s\n", op, e ? 'e' : 'n', number, bad);
    }
    free(data);

    int failed = 0;
    for (int e = 0; e < 2; e++) {
        unsigned ok = 0, not_ok = 0, ops = 0;
        for (int op = 0; op < 256; op++) {
            ok += pass[e][op];
            not_ok += fail[e][op];
            ops += pass[e][op] && !fail[e][op];
            if (fail[e][op]) printf("%02x %c: %u of %u fail\n", op, e ? 'e' : 'n', fail[e][op], pass[e][op] + fail[e][op]);
        }
        printf("%s: %u opcodes all right, %u cases pass, %u fail\n", e ? "emulation" : "native", ops, ok, not_ok);
        failed |= not_ok != 0;
    }
    return failed;
}

/* ---- interrupts, WAI, STP, reset: not in the vectors ---- */

static int failures;

static void check(int ok, const char *what) {
    if (!ok) { printf("fail: %s\n", what); failures++; }
}
/* the kinds of the cycles since the last call, such as "riwwwwrr" */
static int cycles_were(const char *kinds) {
    unsigned n = strlen(kinds), ok = n == traced;
    for (unsigned i = 0; i < n && ok; i++) ok = trace[i].kind == kinds[i];
    traced = 0;
    return ok;
}
static void vector(uint16_t at, uint16_t to) { mem[at] = to; mem[at + 1] = to >> 8; }

static void run_interrupts(void) {
    vector(0xFFEA, 0x1111); vector(0xFFEE, 0x2222); vector(0xFFFA, 0x3333); vector(0xFFFE, 0x4444);
    vector(0xFFFC, 0x8000);
    memset(mem + 0x8000, 0xEA, 16);
    traced = 0;

    cpu_reset();
    check(cycles_were("rr") && cpu.pc == 0x8000 && cpu.e && cpu.p == 0x34 && cpu.s == 0x1FF && !cpu.pbr, "reset");

    cpu = (cpu_t){ .pc = 0x8000, .pbr = 0x12, .s = 0x1000, .p = 0x3B, .nmi = 1, .irq = 1 };
    cpu_step();
    check(cycles_were("riwwwwrr") && cpu.pc == 0x1111 && !cpu.pbr && cpu.s == 0xFFC && cpu.p == 0x37 && !cpu.nmi, "native NMI");
    check(mem[0x1000] == 0x12 && mem[0xFFF] == 0x80 && mem[0xFFE] == 0 && mem[0xFFD] == 0x3B, "native NMI stack");

    cpu = (cpu_t){ .pc = 0x8000, .s = 0x1000, .p = 0, .irq = 1 };
    cpu_step();
    check(cycles_were("riwwwwrr") && cpu.pc == 0x2222 && cpu.p == 0x04, "native IRQ");

    cpu = (cpu_t){ .pc = 0x8000, .s = 0x1000, .p = 0x04, .irq = 1 };
    cpu_step();
    check(cycles_were("ri") && cpu.pc == 0x8001, "IRQ masked by I");

    cpu = (cpu_t){ .pc = 0x8000, .s = 0x100, .p = 0x30, .e = 1, .irq = 1 };
    cpu_step();
    check(cycles_were("riwwwrr") && cpu.pc == 0x4444 && cpu.s == 0x1FD, "emulation IRQ");
    check(mem[0x100] == 0x80 && mem[0x1FF] == 0 && mem[0x1FE] == 0x20, "emulation IRQ stack, B clear");

    cpu = (cpu_t){ .pc = 0x8000, .s = 0x1FF, .p = 0x34, .e = 1, .nmi = 1 };
    cpu_step();
    check(cycles_were("riwwwrr") && cpu.pc == 0x3333, "emulation NMI");

    cpu = (cpu_t){ .pc = 0x8000, .s = 0x1000, .p = 0x04, .waiting = 1 };
    cpu_step();
    check(cycles_were("i") && cpu.pc == 0x8000 && cpu.waiting, "WAI waits");
    cpu.irq = 1;
    cpu_step();
    check(cycles_were("ri") && cpu.pc == 0x8001 && !cpu.waiting, "WAI goes on after a masked IRQ");
    cpu.waiting = 1;
    cpu.p = 0;
    cpu_step();
    check(cycles_were("riwwwwrr") && cpu.pc == 0x2222 && !cpu.waiting, "WAI takes an IRQ");

    cpu = (cpu_t){ .pc = 0x8000, .s = 0x1000, .stopped = 1, .nmi = 1, .irq = 1 };
    cpu_step();
    check(cycles_were("i") && cpu.pc == 0x8000 && cpu.stopped, "STP ignores interrupts");

    printf("interrupts: %s\n", failures ? "FAIL" : "all right");
}

int main(int argc, char **argv) {
    if (argc != 2) { printf("usage: %s vectors.bin\n", argv[0]); return 2; }
    int failed = run_vectors(argv[1]);
    run_interrupts();
    return failed || failures;
}
