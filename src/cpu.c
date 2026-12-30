/* cpu.c: the 65C816. Every bus cycle is one bus_read, bus_write or bus_idle, in the order the chip does them */
#include "cpu.h"
#include "bus.h"

enum { C = 0x01, Z = 0x02, I = 0x04, D = 0x08, X = 0x10, M = 0x20, V = 0x40, N = 0x80 };
enum { BANK0 = 0xFFFF, FAR = 0xFFFFFF };  /* where the second byte of a 16-bit operand wraps */
enum { B8 = 0x80, B16 = 0x8000 };         /* operand width, given as its sign bit */

#define UNLIKELY(c) __builtin_expect(!!(c), 0)
#define MW (cpu.p & M ? B8 : B16)
#define XW (cpu.p & X ? B8 : B16)
#define PC ((uint32_t)cpu.pbr << 16 | cpu.pc)
#define DB ((uint32_t)cpu.dbr << 16)

cpu_t cpu;

/* ---- fetch, memory, stack ---- */

static inline unsigned fetch(void) {
    unsigned v = bus_read(PC);
    cpu.pc++;
    return v;
}
static inline unsigned fetch16(void) {
    uint32_t bank = (uint32_t)cpu.pbr << 16;
    uint16_t pc = cpu.pc;
    cpu.pc = pc + 2;
    unsigned v = bus_read(bank | pc++);
    return v | bus_read(bank | pc) << 8;
}
static inline unsigned fetch_w(unsigned w) { return w == B8 ? fetch() : fetch16(); }

static inline unsigned load(uint32_t ea, uint32_t wrap, unsigned w) {
    unsigned v = bus_read(ea);
    if (w == B16) v |= bus_read((ea + 1) & wrap) << 8;
    return v;
}
static inline void store(uint32_t ea, uint32_t wrap, unsigned v, unsigned w) {
    bus_write(ea, v);
    if (w == B16) bus_write((ea + 1) & wrap, v >> 8);
}

/* Instructions the 6502 had keep the stack in page 1 in emulation mode. The new
   ones (push_n, pull_n) run over the edge and S is only put right at the end. */
static inline void fix_s(void) { if (cpu.e) cpu.s = 0x100 | (cpu.s & 0xFF); }
static inline void push_n(unsigned v) { bus_write(cpu.s, v); cpu.s--; }
static inline unsigned pull_n(void) { cpu.s++; return bus_read(cpu.s); }
static inline void push(unsigned v) { push_n(v); fix_s(); }
static inline unsigned pull(void) { cpu.s++; fix_s(); return bus_read(cpu.s); }

static inline void push16(unsigned v) { push(v >> 8); push(v); }
static inline unsigned pull16(void) { unsigned v = pull(); return v | pull() << 8; }
static inline void push16_n(unsigned v) { push_n(v >> 8); push_n(v); }
static inline unsigned pull16_n(void) { unsigned v = pull_n(); return v | pull_n() << 8; }

static inline void push_w(unsigned v, unsigned w) {
    bus_idle();
    if (w == B16) push(v >> 8);
    push(v);
}
static inline unsigned pull_w(unsigned w) {
    bus_idle(); bus_idle();
    return w == B8 ? pull() : pull16();
}

/* ---- addressing modes: each returns the effective address ---- */

static inline uint32_t dp(void) {
    unsigned o = fetch();
    if (cpu.d & 0xFF) bus_idle();
    return (cpu.d + o) & 0xFFFF;
}
static inline uint32_t dp_idx(unsigned i) {
    uint32_t ea = dp();
    bus_idle();
    /* emulation mode stays inside the page, but only if D is page aligned */
    if (cpu.e && !(cpu.d & 0xFF)) return (ea & 0xFF00) | ((ea + i) & 0xFF);
    return (ea + i) & 0xFFFF;
}
static inline uint32_t dp_ptr(uint32_t ea) {
    unsigned lo = bus_read(ea);
    uint32_t hi = (ea + 1) & 0xFFFF;
    if (cpu.e && !(cpu.d & 0xFF)) hi = (ea & 0xFF00) | (hi & 0xFF);
    return DB | bus_read(hi) << 8 | lo;
}
static uint32_t dp_ptr24(void) {
    uint32_t ea = dp();
    unsigned v = load(ea, BANK0, B16);
    return (uint32_t)bus_read((ea + 2) & 0xFFFF) << 16 | v;
}
/* the extra cycle for fixing the high byte: always for writes and 16-bit index registers */
static inline uint32_t indexed(uint32_t base, unsigned i, int wr) {
    uint32_t ea = base + i;
    if (wr || !(cpu.p & X) || ((base ^ ea) & 0xFF00)) bus_idle();
    return ea & 0xFFFFFF;
}
static inline uint32_t absolute(void) { return DB | fetch16(); }
static inline uint32_t abs_idx(unsigned i, int wr) { return indexed(absolute(), i, wr); }
static inline uint32_t far(void) { uint32_t v = fetch16(); return v | (uint32_t)fetch() << 16; }
static inline uint32_t far_x(void) { return (far() + cpu.x) & 0xFFFFFF; }
static inline uint32_t dp_ind(void) { return dp_ptr(dp()); }
static inline uint32_t dp_x_ind(void) { return dp_ptr(dp_idx(cpu.x)); }
static inline uint32_t dp_ind_y(int wr) { return indexed(dp_ind(), cpu.y, wr); }
static inline uint32_t dp_ind24_y(void) { return (dp_ptr24() + cpu.y) & 0xFFFFFF; }
static inline uint32_t sr(void) {
    unsigned o = fetch();
    bus_idle();
    return (cpu.s + o) & 0xFFFF;
}
static uint32_t sr_ind_y(void) {
    uint32_t base = DB | load(sr(), BANK0, B16);
    bus_idle();
    return (base + cpu.y) & 0xFFFFFF;
}

/* ---- flags and arithmetic ---- */

static inline void flags(unsigned mask, unsigned set) { cpu.p = (cpu.p & ~mask) | set; }
static inline unsigned nz(unsigned v, unsigned w) { return ((w == B8 ? v : v >> 8) & N) | (v ? 0 : Z); }
static inline void set_nz(unsigned v, unsigned w) { flags(N | Z, nz(v, w)); }

static inline void set_a(unsigned v, unsigned w) {
    set_nz(v, w);
    cpu.a = w == B8 ? (cpu.a & 0xFF00) | v : v;
}
#define ACC(w) (cpu.a & ((w) * 2 - 1))
/* does something once for each width, so that the compiler sees a constant */
#define BY_WIDTH(flag, f) do { if (cpu.p & (flag)) f(B8); else f(B16); } while (0)

static void set_p(unsigned p) {
    if (cpu.e) p |= M | X;
    if (p & X) { cpu.x &= 0xFF; cpu.y &= 0xFF; }
    cpu.p = p;
}

/* Decimal, digit by digit. V comes from the top digit before it is adjusted. */
static void add_bcd(unsigned v, unsigned w, int sub) {
    unsigned a = ACC(w), r = 0, f = 0;
    int c = cpu.p & C;
    for (unsigned s = 0; s < (w == B8 ? 8 : 16); s += 4) {
        int da = a >> s & 15, dv = v >> s & 15, t = da + dv + c;
        f = ~(da ^ dv) & (da ^ t) & 8 ? V : 0;
        if (sub) {
            c = t > 15;
            if (!c) t -= 6;
        } else {
            if (t > 9) t += 6;
            c = t > 15;
        }
        r |= (unsigned)(t & 15) << s;
    }
    flags(C | V, f | c);
    set_a(r, w);
}
static inline void add(unsigned v, unsigned w, int sub) {
    if (UNLIKELY(cpu.p & D)) { add_bcd(v, w, sub); return; }
    unsigned a = ACC(w), r = a + v + (cpu.p & C), m = w * 2 - 1;
    flags(C | V, (r > m) | (~(a ^ v) & (a ^ r) & w ? V : 0));
    set_a(r & m, w);
}
static inline void compare(unsigned r, unsigned v, unsigned w) {
    flags(N | Z | C, nz((r - v) & (w * 2 - 1), w) | (r >= v));
}

/* operations on A with a value already read at the width of M */
static void adc(unsigned v) {
#define F(w) add(v, w, 0)
    BY_WIDTH(M, F);
#undef F
}
static void sbc(unsigned v) {
#define F(w) add(v ^ (w * 2 - 1), w, 1)
    BY_WIDTH(M, F);
#undef F
}
static inline void lda(unsigned v) {
#define F(w) set_a(v, w)
    BY_WIDTH(M, F);
#undef F
}
static inline void ora(unsigned v) { lda(ACC(MW) | v); }
static inline void and(unsigned v) { lda(ACC(MW) & v); }
static inline void eor(unsigned v) { lda(ACC(MW) ^ v); }
static inline void cmp(unsigned v) {
#define F(w) compare(ACC(w), v, w)
    BY_WIDTH(M, F);
#undef F
}
static inline void bit(unsigned v) {
#define F(w) flags(N | V | Z, ((w == B8 ? v : v >> 8) & (N | V)) | (ACC(w) & v ? 0 : Z))
    BY_WIDTH(M, F);
#undef F
}
static inline void ld_xy(uint16_t *r, unsigned v) { *r = v; set_nz(v, XW); }

/* read-modify-write: new value from the old one, w is constant */
static inline unsigned shl(unsigned v, unsigned w, unsigned in) {
    unsigned r = (v << 1 | in) & (w * 2 - 1);
    flags(N | Z | C, nz(r, w) | !!(v & w));
    return r;
}
static inline unsigned shr(unsigned v, unsigned w, unsigned in) {
    unsigned r = v >> 1 | (in ? w : 0);
    flags(N | Z | C, nz(r, w) | (v & 1));
    return r;
}
static inline unsigned asl(unsigned v, unsigned w) { return shl(v, w, 0); }
static inline unsigned rol(unsigned v, unsigned w) { return shl(v, w, cpu.p & C); }
static inline unsigned lsr(unsigned v, unsigned w) { return shr(v, w, 0); }
static inline unsigned ror(unsigned v, unsigned w) { return shr(v, w, cpu.p & C); }
static inline unsigned inc(unsigned v, unsigned w) { v = (v + 1) & (w * 2 - 1); set_nz(v, w); return v; }
static inline unsigned dec(unsigned v, unsigned w) { v = (v - 1) & (w * 2 - 1); set_nz(v, w); return v; }
static inline unsigned tsb(unsigned v, unsigned w) { flags(Z, ACC(w) & v ? 0 : Z); return v | ACC(w); }
static inline unsigned trb(unsigned v, unsigned w) { flags(Z, ACC(w) & v ? 0 : Z); return v & ~ACC(w); }

/* The 16-bit write goes high byte first. In emulation mode the internal cycle also
   pulls the write line, but with no valid address, so on the SNES it is just idle. */
#define RMW(addr, wrap, op) do {                                      \
        uint32_t ea = addr;                                           \
        if (cpu.p & M) {                                              \
            unsigned v = bus_read(ea);                                \
            bus_idle();                                               \
            bus_write(ea, op(v, B8));                                 \
        } else {                                                      \
            unsigned v = load(ea, wrap, B16);                         \
            bus_idle();                                               \
            v = op(v, B16);                                           \
            bus_write((ea + 1) & wrap, v >> 8);                       \
            bus_write(ea, v);                                         \
        }                                                             \
    } while (0)

#define RMW_A(op) do {                                                \
        bus_idle();                                                   \
        if (cpu.p & M) cpu.a = (cpu.a & 0xFF00) | op(cpu.a & 0xFF, B8); \
        else cpu.a = op(cpu.a, B16);                                  \
    } while (0)

/* ---- control flow ---- */

static inline void branch(int taken) {
    int8_t o = fetch();
    if (!taken) return;
    uint16_t to = cpu.pc + o;
    bus_idle();
    if (cpu.e && ((to ^ cpu.pc) & 0xFF00)) bus_idle();
    cpu.pc = to;
}

/* native vectors sit 16 bytes below the emulation ones, except that BRK shares $FFFE there */
static void interrupt(uint16_t native, uint16_t emulation, unsigned p) {
    uint16_t vec = cpu.e ? emulation : native;
    if (!cpu.e) push(cpu.pbr);
    push16(cpu.pc);
    push(p);
    flags(D, I);
    cpu.pbr = 0;
    cpu.pc = load(vec, BANK0, B16);
}

/* returns 1 if this step is used up */
static int not_running(void) {
    if (cpu.stopped) { bus_idle(); return 1; }
    if (cpu.waiting) {
        if (!cpu.nmi && !cpu.irq) { bus_idle(); return 1; }
        cpu.waiting = 0;
    }
    if (!cpu.nmi && (!cpu.irq || (cpu.p & I))) return 0;
    bus_read(PC);
    bus_idle();
    unsigned p = cpu.e ? cpu.p & ~X : cpu.p;     /* B is clear for hardware interrupts */
    if (cpu.nmi) { cpu.nmi = 0; interrupt(0xFFEA, 0xFFFA, p); }
    else interrupt(0xFFEE, 0xFFFE, p);
    return 1;
}

static void move(int step) {
    cpu.dbr = fetch();
    uint32_t src = (uint32_t)fetch() << 16;
    bus_write(DB | cpu.y, bus_read(src | cpu.x));
    bus_idle(); bus_idle();
    cpu.x += step;
    cpu.y += step;
    if (cpu.p & X) { cpu.x &= 0xFF; cpu.y &= 0xFF; }
    if (cpu.a--) cpu.pc -= 3;
}

void cpu_reset(void) {
    cpu = (cpu_t){ .s = 0x1FF, .p = M | X | I, .e = 1 };
    cpu.pc = load(0xFFFC, BANK0, B16);
}

/* ---- the opcodes ---- */

#define LOAD_M(ea, wrap) load(ea, wrap, MW)
#define LOAD_X(ea, wrap) load(ea, wrap, XW)

#define ALU(n, op)                                                    \
    case n | 0x01: op(LOAD_M(dp_x_ind(), FAR)); break;                \
    case n | 0x03: op(LOAD_M(sr(), BANK0)); break;                    \
    case n | 0x05: op(LOAD_M(dp(), BANK0)); break;                    \
    case n | 0x07: op(LOAD_M(dp_ptr24(), FAR)); break;                \
    case n | 0x09: op(fetch_w(MW)); break;                            \
    case n | 0x0D: op(LOAD_M(absolute(), FAR)); break;                \
    case n | 0x0F: op(LOAD_M(far(), FAR)); break;                     \
    case n | 0x11: op(LOAD_M(dp_ind_y(0), FAR)); break;               \
    case n | 0x12: op(LOAD_M(dp_ind(), FAR)); break;                  \
    case n | 0x13: op(LOAD_M(sr_ind_y(), FAR)); break;                \
    case n | 0x15: op(LOAD_M(dp_idx(cpu.x), BANK0)); break;           \
    case n | 0x17: op(LOAD_M(dp_ind24_y(), FAR)); break;              \
    case n | 0x19: op(LOAD_M(abs_idx(cpu.y, 0), FAR)); break;         \
    case n | 0x1D: op(LOAD_M(abs_idx(cpu.x, 0), FAR)); break;         \
    case n | 0x1F: op(LOAD_M(far_x(), FAR)); break;

#define SHIFT(n, op)                                                  \
    case n | 0x06: RMW(dp(), BANK0, op); break;                       \
    case n | 0x0E: RMW(absolute(), FAR, op); break;                   \
    case n | 0x16: RMW(dp_idx(cpu.x), BANK0, op); break;              \
    case n | 0x1E: RMW(abs_idx(cpu.x, 1), FAR, op); break;

#define STORE_M(ea, wrap, v) do { uint32_t to = ea; store(to, wrap, v, MW); } while (0)
#define STORE_X(ea, wrap, v) do { uint32_t to = ea; store(to, wrap, v, XW); } while (0)

void cpu_step(void) {
    if (UNLIKELY(cpu.nmi | cpu.irq | cpu.waiting | cpu.stopped) && not_running()) return;

    switch (fetch()) {
    ALU(0x00, ora)
    ALU(0x20, and)
    ALU(0x40, eor)
    ALU(0x60, adc)
    ALU(0xA0, lda)
    ALU(0xC0, cmp)
    ALU(0xE0, sbc)

    SHIFT(0x00, asl)
    SHIFT(0x20, rol)
    SHIFT(0x40, lsr)
    SHIFT(0x60, ror)
    SHIFT(0xC0, dec)
    SHIFT(0xE0, inc)
    case 0x0A: RMW_A(asl); break;
    case 0x2A: RMW_A(rol); break;
    case 0x4A: RMW_A(lsr); break;
    case 0x6A: RMW_A(ror); break;
    case 0x3A: RMW_A(dec); break;
    case 0x1A: RMW_A(inc); break;

    case 0x04: RMW(dp(), BANK0, tsb); break;
    case 0x0C: RMW(absolute(), FAR, tsb); break;
    case 0x14: RMW(dp(), BANK0, trb); break;
    case 0x1C: RMW(absolute(), FAR, trb); break;

    case 0x24: bit(LOAD_M(dp(), BANK0)); break;
    case 0x2C: bit(LOAD_M(absolute(), FAR)); break;
    case 0x34: bit(LOAD_M(dp_idx(cpu.x), BANK0)); break;
    case 0x3C: bit(LOAD_M(abs_idx(cpu.x, 0), FAR)); break;
    case 0x89: flags(Z, fetch_w(MW) & cpu.a ? 0 : Z); break;

    /* STA, STZ */
    case 0x81: STORE_M(dp_x_ind(), FAR, cpu.a); break;
    case 0x83: STORE_M(sr(), BANK0, cpu.a); break;
    case 0x85: STORE_M(dp(), BANK0, cpu.a); break;
    case 0x87: STORE_M(dp_ptr24(), FAR, cpu.a); break;
    case 0x8D: STORE_M(absolute(), FAR, cpu.a); break;
    case 0x8F: STORE_M(far(), FAR, cpu.a); break;
    case 0x91: STORE_M(dp_ind_y(1), FAR, cpu.a); break;
    case 0x92: STORE_M(dp_ind(), FAR, cpu.a); break;
    case 0x93: STORE_M(sr_ind_y(), FAR, cpu.a); break;
    case 0x95: STORE_M(dp_idx(cpu.x), BANK0, cpu.a); break;
    case 0x97: STORE_M(dp_ind24_y(), FAR, cpu.a); break;
    case 0x99: STORE_M(abs_idx(cpu.y, 1), FAR, cpu.a); break;
    case 0x9D: STORE_M(abs_idx(cpu.x, 1), FAR, cpu.a); break;
    case 0x9F: STORE_M(far_x(), FAR, cpu.a); break;
    case 0x64: STORE_M(dp(), BANK0, 0); break;
    case 0x74: STORE_M(dp_idx(cpu.x), BANK0, 0); break;
    case 0x9C: STORE_M(absolute(), FAR, 0); break;
    case 0x9E: STORE_M(abs_idx(cpu.x, 1), FAR, 0); break;

    /* X and Y */
    case 0xA2: ld_xy(&cpu.x, fetch_w(XW)); break;
    case 0xA6: ld_xy(&cpu.x, LOAD_X(dp(), BANK0)); break;
    case 0xAE: ld_xy(&cpu.x, LOAD_X(absolute(), FAR)); break;
    case 0xB6: ld_xy(&cpu.x, LOAD_X(dp_idx(cpu.y), BANK0)); break;
    case 0xBE: ld_xy(&cpu.x, LOAD_X(abs_idx(cpu.y, 0), FAR)); break;
    case 0xA0: ld_xy(&cpu.y, fetch_w(XW)); break;
    case 0xA4: ld_xy(&cpu.y, LOAD_X(dp(), BANK0)); break;
    case 0xAC: ld_xy(&cpu.y, LOAD_X(absolute(), FAR)); break;
    case 0xB4: ld_xy(&cpu.y, LOAD_X(dp_idx(cpu.x), BANK0)); break;
    case 0xBC: ld_xy(&cpu.y, LOAD_X(abs_idx(cpu.x, 0), FAR)); break;
    case 0x86: STORE_X(dp(), BANK0, cpu.x); break;
    case 0x8E: STORE_X(absolute(), FAR, cpu.x); break;
    case 0x96: STORE_X(dp_idx(cpu.y), BANK0, cpu.x); break;
    case 0x84: STORE_X(dp(), BANK0, cpu.y); break;
    case 0x8C: STORE_X(absolute(), FAR, cpu.y); break;
    case 0x94: STORE_X(dp_idx(cpu.x), BANK0, cpu.y); break;
    case 0xE0: compare(cpu.x, fetch_w(XW), XW); break;
    case 0xE4: compare(cpu.x, LOAD_X(dp(), BANK0), XW); break;
    case 0xEC: compare(cpu.x, LOAD_X(absolute(), FAR), XW); break;
    case 0xC0: compare(cpu.y, fetch_w(XW), XW); break;
    case 0xC4: compare(cpu.y, LOAD_X(dp(), BANK0), XW); break;
    case 0xCC: compare(cpu.y, LOAD_X(absolute(), FAR), XW); break;
    case 0xE8: bus_idle(); cpu.x = inc(cpu.x, XW); break;
    case 0xC8: bus_idle(); cpu.y = inc(cpu.y, XW); break;
    case 0xCA: bus_idle(); cpu.x = dec(cpu.x, XW); break;
    case 0x88: bus_idle(); cpu.y = dec(cpu.y, XW); break;

    /* transfers */
#define TO_XY(r, from) bus_idle(); ld_xy(&r, cpu.p & X ? (from) & 0xFF : (from)); break
    case 0xAA: TO_XY(cpu.x, cpu.a);
    case 0xA8: TO_XY(cpu.y, cpu.a);
    case 0xBA: TO_XY(cpu.x, cpu.s);
    case 0xBB: TO_XY(cpu.x, cpu.y);
    case 0x9B: TO_XY(cpu.y, cpu.x);
    case 0x8A: bus_idle(); lda(cpu.p & M ? cpu.x & 0xFF : cpu.x); break;
    case 0x98: bus_idle(); lda(cpu.p & M ? cpu.y & 0xFF : cpu.y); break;
    case 0x9A: bus_idle(); cpu.s = cpu.x; fix_s(); break;
    case 0x1B: bus_idle(); cpu.s = cpu.a; fix_s(); break;
    case 0x3B: bus_idle(); set_nz(cpu.a = cpu.s, B16); break;
    case 0x5B: bus_idle(); set_nz(cpu.d = cpu.a, B16); break;
    case 0x7B: bus_idle(); set_nz(cpu.a = cpu.d, B16); break;
    case 0xEB:
        bus_idle(); bus_idle();
        cpu.a = cpu.a << 8 | cpu.a >> 8;
        set_nz(cpu.a & 0xFF, B8);
        break;

    /* flags */
    case 0x18: bus_idle(); flags(C, 0); break;
    case 0x38: bus_idle(); flags(0, C); break;
    case 0x58: bus_idle(); flags(I, 0); break;
    case 0x78: bus_idle(); flags(0, I); break;
    case 0xB8: bus_idle(); flags(V, 0); break;
    case 0xD8: bus_idle(); flags(D, 0); break;
    case 0xF8: bus_idle(); flags(0, D); break;
    case 0xC2: { unsigned v = fetch(); bus_idle(); set_p(cpu.p & ~v); break; }
    case 0xE2: { unsigned v = fetch(); bus_idle(); set_p(cpu.p | v); break; }
    case 0xFB: {
        unsigned c = cpu.p & C;
        bus_idle();
        flags(C, cpu.e);
        cpu.e = c;
        set_p(cpu.p);
        fix_s();
        break;
    }

    /* stack */
    case 0x48: push_w(cpu.a, MW); break;
    case 0xDA: push_w(cpu.x, XW); break;
    case 0x5A: push_w(cpu.y, XW); break;
    case 0x08: push_w(cpu.p, B8); break;
    case 0x4B: push_w(cpu.pbr, B8); break;
    case 0x8B: push_w(cpu.dbr, B8); break;
    case 0x0B: bus_idle(); push16_n(cpu.d); fix_s(); break;
    case 0x68: lda(pull_w(MW)); break;
    case 0xFA: ld_xy(&cpu.x, pull_w(XW)); break;
    case 0x7A: ld_xy(&cpu.y, pull_w(XW)); break;
    case 0x28: set_p(pull_w(B8)); break;
    case 0xAB: bus_idle(); bus_idle(); set_nz(cpu.dbr = pull_n(), B8); fix_s(); break;
    case 0x2B: bus_idle(); bus_idle(); set_nz(cpu.d = pull16_n(), B16); fix_s(); break;
    case 0xF4: push16_n(fetch16()); fix_s(); break;
    case 0xD4: push16_n(load(dp(), BANK0, B16)); fix_s(); break;
    case 0x62: {
        unsigned o = fetch16();
        bus_idle();
        push16_n(cpu.pc + o);
        fix_s();
        break;
    }

    /* branches, jumps */
    case 0x10: branch(!(cpu.p & N)); break;
    case 0x30: branch(cpu.p & N); break;
    case 0x50: branch(!(cpu.p & V)); break;
    case 0x70: branch(cpu.p & V); break;
    case 0x90: branch(!(cpu.p & C)); break;
    case 0xB0: branch(cpu.p & C); break;
    case 0xD0: branch(!(cpu.p & Z)); break;
    case 0xF0: branch(cpu.p & Z); break;
    case 0x80: branch(1); break;
    case 0x82: { unsigned o = fetch16(); bus_idle(); cpu.pc += o; break; }
    case 0x4C: cpu.pc = fetch16(); break;
    case 0x5C: { uint32_t to = far(); cpu.pc = to; cpu.pbr = to >> 16; break; }
    case 0x6C: cpu.pc = load(fetch16(), BANK0, B16); break;
    case 0xDC: {
        unsigned ea = fetch16();
        cpu.pc = load(ea, BANK0, B16);
        cpu.pbr = bus_read((ea + 2) & 0xFFFF);
        break;
    }
    case 0x7C: {
        uint16_t ea = fetch16() + cpu.x;
        bus_idle();
        cpu.pc = ea;
        cpu.pc = fetch16();
        break;
    }
    case 0x20: {
        unsigned to = fetch16();
        bus_idle();
        push16(cpu.pc - 1);
        cpu.pc = to;
        break;
    }
    case 0x22: {
        unsigned to = fetch16();
        push_n(cpu.pbr);
        bus_idle();
        unsigned bank = fetch();
        push16_n(cpu.pc - 1);
        fix_s();
        cpu.pc = to;
        cpu.pbr = bank;
        break;
    }
    case 0xFC: {              /* pushes the return address between its two operand bytes */
        unsigned lo = fetch();
        push16_n(cpu.pc);
        fix_s();
        cpu.pc = (fetch() << 8 | lo) + cpu.x;
        bus_idle();
        cpu.pc = fetch16();
        break;
    }
    case 0x60: cpu.pc = pull_w(B16) + 1; bus_idle(); break;
    case 0x6B:
        bus_idle(); bus_idle();
        cpu.pc = pull16_n() + 1;
        cpu.pbr = pull_n();
        fix_s();
        break;
    case 0x40:
        set_p(pull_w(B8));
        cpu.pc = pull16();
        if (!cpu.e) cpu.pbr = pull();
        break;

    case 0x00: fetch(); interrupt(0xFFE6, 0xFFFE, cpu.p); break;
    case 0x02: fetch(); interrupt(0xFFE4, 0xFFF4, cpu.p); break;
    case 0x54: move(1); break;
    case 0x44: move(-1); break;
    case 0xCB: bus_idle(); bus_idle(); cpu.waiting = 1; break;
    case 0xDB: bus_idle(); bus_idle(); cpu.stopped = 1; break;
    case 0x42: cpu.pc++; bus_idle(); break;      /* WDM skips its operand without reading it */
    case 0xEA: bus_idle(); break;
    }
}
