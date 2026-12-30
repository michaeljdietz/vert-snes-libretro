/* spc700.c: the sound processor, one cycle per bus access or idle step.
   Bus order follows the hardware: most stores read their target first, which matters
   because reading $FD-$FF clears a timer. */
#include "spc700.h"

spc_t spc;

#ifdef VS_SPC_TEST             /* flat memory, every bus step reported */
uint8_t t_read(uint16_t a);
void    t_write(uint16_t a, uint8_t v);
void    t_idle(void);
#define RD(ad)    (clk++, t_read((uint16_t)(ad)))
#define WR(ad, v) (clk++, t_write((uint16_t)(ad), (uint8_t)(v)))
#define IDLE      (clk++, t_idle())
#define FETCH()   RD(pc++)
#define DUMMY     (void)RD(pc)
#define IN_BOOT   0
#else
static inline uint8_t rd(uint16_t a, uint32_t clk)
{
    if (__builtin_expect((uint16_t)(a - 0xF0) >= 16 && a < 0xFFC0, 1))
        return apu_ram[a];
    return apu_io_read(a, clk);
}
static inline void wr(uint16_t a, uint8_t v, uint32_t clk)
{
    apu_ram[a] = v;
    if (__builtin_expect((uint16_t)(a - 0xF0) < 16, 0))
        apu_io_write(a, v, clk);
}
#define RD(ad)    (clk++, rd((uint16_t)(ad), clk))
#define WR(ad, v) (clk++, wr((uint16_t)(ad), (uint8_t)(v), clk))
#define IDLE      (clk++)
#define FETCH()   (clk++, apu_ram[pc++])
#define DUMMY     (clk++)
#define IN_BOOT   (pc >= 0xFFC0 && apu_boot_on())
#endif

enum { C = 1, Z = 2, I = 4, H = 8, B = 16, P = 32, V = 64, N = 128 };

#define DP(o)     (((f & P) << 3) | (uint8_t)(o))
#define NZ(v)     (f = (uint8_t)((f & ~(N | Z)) | ((v) & N) | (((v) & 0xFF) == 0) << 1))
#define SETC(on)  (f = (uint8_t)((f & ~C) | !!(on)))
#define PUSH(v)   (WR(0x100 | sp, v), sp--)
#define POP()     (sp++, RD(0x100 | sp))

#define OR(d, s)  (d |= (s), NZ(d))
#define AND(d, s) (d &= (s), NZ(d))
#define EOR(d, s) (d ^= (s), NZ(d))
#define MOV(d, s) (d = (s), NZ(d))
#define CMP(d, s) (t = (d) - (s), SETC(t >= 0), NZ(t))
#define ADC(d, s) (d = add(d, s, &f))
#define SBC(d, s) (d = add(d, (uint8_t)~(s), &f))
#define ASL(d)    (t = d, d = (uint8_t)(t << 1), SETC(t & 0x80), NZ(d))
#define ROL(d)    (t = d, d = (uint8_t)(t << 1 | (f & C)), SETC(t & 0x80), NZ(d))
#define LSR(d)    (t = d, d = (uint8_t)(t >> 1), SETC(t & 1), NZ(d))
#define ROR(d)    (t = d, d = (uint8_t)(t >> 1 | (f & C) << 7), SETC(t & 1), NZ(d))
#define INC(d)    (d++, NZ(d))
#define DEC(d)    (d--, NZ(d))

/* addressing: leaves the address in ad */
#define A_DP      (ad = DP(FETCH()))
#define A_DPX     (t = FETCH(), IDLE, ad = DP(t + x))
#define A_DPY     (t = FETCH(), IDLE, ad = DP(t + y))
#define A_ABS     (ad = FETCH(), ad |= FETCH() << 8)
#define A_ABSX    (A_ABS, IDLE, ad += x)
#define A_ABSY    (A_ABS, IDLE, ad += y)
#define A_X       (DUMMY, ad = DP(x))
#define PTR(o)    (t = (o), ad = RD(DP(t)), ad |= RD(DP(t + 1)) << 8)
#define A_DPXI    (t = FETCH(), IDLE, PTR(t + x))               /* [dp+X] */
#define A_DPIY    (t = FETCH(), IDLE, PTR(t), ad += y)          /* [dp]+Y */
#define A_BIT     (A_ABS, t = ad >> 13, bit = (uint8_t)(1 << t), ad &= 0x1FFF)

#define BRANCH(on) do { t = FETCH(); if (on) { IDLE; IDLE; pc += (int8_t)t; } } while (0)
#define STORE(mode, v) mode; (void)RD(ad); WR(ad, v); break
#define KEEP      WR(ad, m)

#define ALU(base, OP, END) \
    case base + 0x04: A_DP;   m = RD(ad); OP(a, m); break; \
    case base + 0x05: A_ABS;  m = RD(ad); OP(a, m); break; \
    case base + 0x06: A_X;    m = RD(ad); OP(a, m); break; \
    case base + 0x07: A_DPXI; m = RD(ad); OP(a, m); break; \
    case base + 0x08: m = FETCH(); OP(a, m); break; \
    case base + 0x14: A_DPX;  m = RD(ad); OP(a, m); break; \
    case base + 0x15: A_ABSX; m = RD(ad); OP(a, m); break; \
    case base + 0x16: A_ABSY; m = RD(ad); OP(a, m); break; \
    case base + 0x17: A_DPIY; m = RD(ad); OP(a, m); break; \
    case base + 0x09: A_DP; n = RD(ad); A_DP; m = RD(ad); OP(m, n); END; break; \
    case base + 0x18: n = FETCH(); A_DP; m = RD(ad); OP(m, n); END; break; \
    case base + 0x19: DUMMY; n = RD(DP(y)); ad = DP(x); m = RD(ad); OP(m, n); END; break

#define RMW(base, OP) \
    case base + 0x0B: A_DP;  m = RD(ad); OP(m); KEEP; break; \
    case base + 0x0C: A_ABS; m = RD(ad); OP(m); KEEP; break; \
    case base + 0x1B: A_DPX; m = RD(ad); OP(m); KEEP; break; \
    case base + 0x1C: DUMMY; OP(a); break

#define CASE8(o) case o: case o + 0x20: case o + 0x40: case o + 0x60: \
                 case o + 0x80: case o + 0xA0: case o + 0xC0: case o + 0xE0

static uint8_t add(int a, int b, uint8_t *f)
{
    int r = a + b + (*f & C);
    *f = (uint8_t)((*f & (I | B | P)) | (r & N) | ((r & 0xFF) == 0) << 1 | r >> 8 |
                   ((a ^ b ^ r) & 0x10) >> 1 | (~(a ^ b) & (a ^ r) & 0x80) >> 1);
    return (uint8_t)r;
}

void spc_run(uint32_t until)
{
    uint32_t clk = spc.clk;
    uint16_t pc = spc.pc, ad;
    uint8_t a = spc.a, x = spc.x, y = spc.y, sp = spc.sp, f = spc.psw;
    uint8_t op, m, n, bit;
    int t;

    if (spc.stopped) {
        if ((int32_t)(until - clk) > 0) spc.clk = until;
        return;
    }
    while ((int32_t)(until - clk) > 0 && !IN_BOOT) {
        op = FETCH();
        switch (op) {
        ALU(0x00, OR,  KEEP);
        ALU(0x20, AND, KEEP);
        ALU(0x40, EOR, KEEP);
        ALU(0x60, CMP, IDLE);
        ALU(0x80, ADC, KEEP);
        ALU(0xA0, SBC, KEEP);
        RMW(0x00, ASL);
        RMW(0x20, ROL);
        RMW(0x40, LSR);
        RMW(0x60, ROR);
        RMW(0x80, DEC);
        RMW(0xA0, INC);

        case 0xC8: m = FETCH(); CMP(x, m); break;
        case 0x3E: A_DP;  m = RD(ad); CMP(x, m); break;
        case 0x1E: A_ABS; m = RD(ad); CMP(x, m); break;
        case 0xAD: m = FETCH(); CMP(y, m); break;
        case 0x7E: A_DP;  m = RD(ad); CMP(y, m); break;
        case 0x5E: A_ABS; m = RD(ad); CMP(y, m); break;

        case 0x1D: DUMMY; DEC(x); break;
        case 0x3D: DUMMY; INC(x); break;
        case 0xDC: DUMMY; DEC(y); break;
        case 0xFC: DUMMY; INC(y); break;

        /* loads */
        case 0xE8: MOV(a, FETCH()); break;
        case 0xE4: A_DP;   MOV(a, RD(ad)); break;
        case 0xE5: A_ABS;  MOV(a, RD(ad)); break;
        case 0xE6: A_X;    MOV(a, RD(ad)); break;
        case 0xE7: A_DPXI; MOV(a, RD(ad)); break;
        case 0xF4: A_DPX;  MOV(a, RD(ad)); break;
        case 0xF5: A_ABSX; MOV(a, RD(ad)); break;
        case 0xF6: A_ABSY; MOV(a, RD(ad)); break;
        case 0xF7: A_DPIY; MOV(a, RD(ad)); break;
        case 0xBF: A_X;    MOV(a, RD(ad)); IDLE; x++; break;
        case 0xCD: MOV(x, FETCH()); break;
        case 0xF8: A_DP;   MOV(x, RD(ad)); break;
        case 0xF9: A_DPY;  MOV(x, RD(ad)); break;
        case 0xE9: A_ABS;  MOV(x, RD(ad)); break;
        case 0x8D: MOV(y, FETCH()); break;
        case 0xEB: A_DP;   MOV(y, RD(ad)); break;
        case 0xFB: A_DPX;  MOV(y, RD(ad)); break;
        case 0xEC: A_ABS;  MOV(y, RD(ad)); break;

        /* stores */
        case 0xC4: STORE(A_DP, a);
        case 0xC5: STORE(A_ABS, a);
        case 0xC6: STORE(A_X, a);
        case 0xC7: STORE(A_DPXI, a);
        case 0xD4: STORE(A_DPX, a);
        case 0xD5: STORE(A_ABSX, a);
        case 0xD6: STORE(A_ABSY, a);
        case 0xD7: t = FETCH(); PTR(t); IDLE; ad += y; (void)RD(ad); WR(ad, a); break;
        case 0xAF: A_X; IDLE; WR(ad, a); x++; break;
        case 0xD8: STORE(A_DP, x);
        case 0xD9: STORE(A_DPY, x);
        case 0xC9: STORE(A_ABS, x);
        case 0xCB: STORE(A_DP, y);
        case 0xDB: STORE(A_DPX, y);
        case 0xCC: STORE(A_ABS, y);
        case 0x8F: n = FETCH(); STORE(A_DP, n);
        case 0xFA: A_DP; n = RD(ad); A_DP; WR(ad, n); break;

        case 0x7D: DUMMY; MOV(a, x); break;
        case 0xDD: DUMMY; MOV(a, y); break;
        case 0x5D: DUMMY; MOV(x, a); break;
        case 0xFD: DUMMY; MOV(y, a); break;
        case 0x9D: DUMMY; MOV(x, sp); break;
        case 0xBD: DUMMY; sp = x; break;

        /* 16 bit */
        case 0xBA: A_DP; a = RD(ad); IDLE; y = RD(DP(ad + 1)); NZ(y); if (a) f &= ~Z; break;
        case 0xDA: A_DP; (void)RD(ad); WR(ad, a); WR(DP(ad + 1), y); break;
        case 0x1A: case 0x3A:
            A_DP;
            t = RD(ad) + (op == 0x3A ? 1 : -1);
            WR(ad, t);
            m = (uint8_t)(RD(DP(ad + 1)) + (t >> 8));
            WR(DP(ad + 1), m);
            NZ(m);
            if (t & 0xFF) f &= ~Z;
            break;
        case 0x5A:
            A_DP;
            t = (y << 8 | a) - RD(ad);
            t -= RD(DP(ad + 1)) << 8;
            SETC(t >= 0);
            NZ(t >> 8);
            if (t & 0xFF) f &= ~Z;
            break;
        case 0x7A: case 0x9A:
            A_DP; m = RD(ad); IDLE; n = RD(DP(ad + 1));
            if (op == 0x7A) f &= ~C; else { f |= C; m = ~m; n = ~n; }
            a = add(a, m, &f);
            y = add(y, n, &f);
            if (a) f &= ~Z;
            break;
        case 0xCF:
            DUMMY; for (t = 7; t--; ) IDLE;
            t = y * a; a = (uint8_t)t; y = (uint8_t)(t >> 8); NZ(y);
            break;
        case 0x9E: {
            int ya = y << 8 | a, q, r;
            DUMMY; for (t = 10; t--; ) IDLE;
            f &= ~(V | H);
            if (y >= x) f |= V;
            if ((y & 15) >= (x & 15)) f |= H;
            if (y < x * 2) { q = ya / x; r = ya % x; }
            else {             /* the divider runs out of quotient bits */
                q = 255 - (ya - x * 512) / (256 - x);
                r = x + (ya - x * 512) % (256 - x);
            }
            a = (uint8_t)q; y = (uint8_t)r; NZ(a);
            break;
        }
        case 0x9F: DUMMY; IDLE; IDLE; IDLE; a = (uint8_t)(a >> 4 | a << 4); NZ(a); break;
        case 0xDF:
            DUMMY; IDLE;
            if ((f & C) || a > 0x99) { t = 0x60; f |= C; } else t = 0;
            if ((f & H) || (a & 15) > 9) t += 6;
            a = (uint8_t)(a + t); NZ(a);
            break;
        case 0xBE:
            DUMMY; IDLE;
            if (!(f & C) || a > 0x99) { t = 0x60; f &= ~C; } else t = 0;
            if (!(f & H) || (a & 15) > 9) t += 6;
            a = (uint8_t)(a - t); NZ(a);
            break;

        /* bits */
        CASE8(0x02): A_DP; m = RD(ad); m |= 1 << (op >> 5); KEEP; break;
        CASE8(0x12): A_DP; m = RD(ad); m &= ~(1 << (op >> 5)); KEEP; break;
        CASE8(0x03): A_DP; m = RD(ad); IDLE; BRANCH(m >> (op >> 5) & 1); break;
        CASE8(0x13): A_DP; m = RD(ad); IDLE; BRANCH(!(m >> (op >> 5) & 1)); break;
        case 0x0E: A_ABS; m = RD(ad); (void)RD(ad); NZ(a - m); m |= a; KEEP; break;
        case 0x4E: A_ABS; m = RD(ad); (void)RD(ad); NZ(a - m); m &= ~a; KEEP; break;
        case 0x0A: A_BIT; m = RD(ad); IDLE; if (m & bit) f |= C; break;
        case 0x2A: A_BIT; m = RD(ad); IDLE; if (!(m & bit)) f |= C; break;
        case 0x4A: A_BIT; m = RD(ad); if (!(m & bit)) f &= ~C; break;
        case 0x6A: A_BIT; m = RD(ad); if (m & bit) f &= ~C; break;
        case 0x8A: A_BIT; m = RD(ad); IDLE; if (m & bit) f ^= C; break;
        case 0xAA: A_BIT; m = RD(ad); SETC(m & bit); break;
        case 0xCA: A_BIT; m = RD(ad); IDLE; if (f & C) m |= bit; else m &= ~bit; KEEP; break;
        case 0xEA: A_BIT; m = RD(ad); m ^= bit; KEEP; break;

        case 0x20: DUMMY; f &= ~P; break;
        case 0x40: DUMMY; f |= P; break;
        case 0x60: DUMMY; f &= ~C; break;
        case 0x80: DUMMY; f |= C; break;
        case 0xE0: DUMMY; f &= ~(V | H); break;
        case 0xED: DUMMY; IDLE; f ^= C; break;
        case 0xA0: DUMMY; IDLE; f |= I; break;
        case 0xC0: DUMMY; IDLE; f &= ~I; break;
        case 0x00: DUMMY; break;

        /* flow */
        case 0x10: BRANCH(!(f & N)); break;
        case 0x30: BRANCH(f & N); break;
        case 0x50: BRANCH(!(f & V)); break;
        case 0x70: BRANCH(f & V); break;
        case 0x90: BRANCH(!(f & C)); break;
        case 0xB0: BRANCH(f & C); break;
        case 0xD0: BRANCH(!(f & Z)); break;
        case 0xF0: BRANCH(f & Z); break;
        case 0x2F: BRANCH(1); break;
        case 0x2E: A_DP;  m = RD(ad); IDLE; BRANCH(a != m); break;
        case 0xDE: A_DPX; m = RD(ad); IDLE; BRANCH(a != m); break;
        case 0x6E: A_DP;  m = RD(ad); m--; KEEP; BRANCH(m); break;
        case 0xFE: DUMMY; IDLE; y--; BRANCH(y); break;
        case 0x5F: A_ABS; pc = ad; break;
        case 0x1F: A_ABSX; pc = RD(ad); pc |= RD(ad + 1) << 8; break;
        case 0x3F: A_ABS; IDLE; PUSH(pc >> 8); PUSH(pc); IDLE; IDLE; pc = ad; break;
        case 0x4F: ad = FETCH(); IDLE; PUSH(pc >> 8); PUSH(pc); IDLE; pc = 0xFF00 | ad; break;
        CASE8(0x01): CASE8(0x11):
            DUMMY; IDLE; PUSH(pc >> 8); PUSH(pc); IDLE;
            ad = (uint16_t)(0xFFDE - (op >> 4) * 2);
            pc = RD(ad); pc |= RD(ad + 1) << 8;
            break;
        case 0x0F:
            DUMMY; PUSH(pc >> 8); PUSH(pc); PUSH(f); IDLE;
            f = (f | B) & ~I;
            pc = RD(0xFFDE); pc |= RD(0xFFDF) << 8;
            break;
        case 0x6F: DUMMY; IDLE; pc = POP(); pc |= POP() << 8; break;
        case 0x7F: DUMMY; IDLE; f = POP(); pc = POP(); pc |= POP() << 8; break;

        case 0x0D: DUMMY; PUSH(f); IDLE; break;
        case 0x2D: DUMMY; PUSH(a); IDLE; break;
        case 0x4D: DUMMY; PUSH(x); IDLE; break;
        case 0x6D: DUMMY; PUSH(y); IDLE; break;
        case 0x8E: DUMMY; IDLE; f = POP(); break;
        case 0xAE: DUMMY; IDLE; a = POP(); break;
        case 0xCE: DUMMY; IDLE; x = POP(); break;
        case 0xEE: DUMMY; IDLE; y = POP(); break;

        case 0xEF: case 0xFF:
            DUMMY; IDLE; DUMMY; IDLE; DUMMY; IDLE;
            spc.stopped = 1;
            until = clk;
            break;
        }
    }
    spc.clk = clk; spc.pc = pc;
    spc.a = a; spc.x = x; spc.y = y; spc.sp = sp; spc.psw = f;
}
