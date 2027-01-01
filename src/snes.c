/* snes.c: memory map, DMA, interrupts, controllers, frame timing.
 *
 * Time is counted in master clocks (21.477 MHz), 1364 to a line, 262 lines to a frame. The processor runs until the
 * next event of the line, then events() does it: line start, interrupt, memory refresh, picture line, HDMA.
 * Added lines of the tall picture take no time at all: the game runs exactly as fast as on the console. */
#include <stdlib.h>
#include <string.h>
#include "snes.h"
#include "bus.h"
#include "cpu.h"
#include "ppu.h"
#include "apu.h"

#define LINE     1364u
#define LINES    262
#define DRAW_AT  1040u        /* the line is drawn. Late enough for changes at its start, early enough for games that
                                 change the scroll a few dots before its end, meaning the next line */
#define HDMA_AT  1104u
#define NEVER    0xFFFFFFFFu

bus_t bus;
snes_t snes;
int snes_view = VIEW_AUTO;
uint32_t snes_picture[TALL_H * 256];

static uint8_t *rom;
static size_t rom_size, sram_size;
static int hirom;
static uint32_t next_event;
static const char *error = "";

const char *snes_error(void) { return error; }
size_t snes_sram_size(void) { return sram_size; }

/* ---------------------------------------------------------------- time */

static uint32_t line_clock(void) { return bus.clock - snes.line_start; }
static int vblank(void) { return snes.line > ppu_height(); }
int snes_can_touch_vram(void) { return (ppu.inidisp & 0x80) || vblank() || snes.line == 0 || bus.free_time; }
uint16_t snes_hcount(void) { uint32_t h = line_clock() >> 2; return h > 340 ? 340 : h; }
uint16_t snes_vcount(void) { return snes.line; }
uint8_t snes_field(void) { return snes.field; }

static void apu_sync(void) {
    snes.apu_rest += (uint64_t)(bus.clock - snes.apu_clock) * 205032747u;     /* 1025280 / 21477272 * 2^32 */
    snes.apu_clock = bus.clock;
    int n = snes.apu_rest >> 32;
    snes.apu_rest &= 0xFFFFFFFFu;
    if (n) apu_run(n);
}

/* events of a line, in the order of snes.phase */
enum { P_START, P_REFRESH, P_DRAW, P_HDMA, P_END };
static const uint32_t phase_at[5] = { 0, 538, DRAW_AT, HDMA_AT, LINE };

static uint32_t irq_at(void) {                          /* clock within the line, or NEVER */
    int mode = (snes.nmitimen >> 4) & 3;
    if (!mode || snes.irq_done || ((mode & 2) && snes.line != snes.vtime)) return NEVER;
    if (mode == 2) return 10;
    return snes.htime > 339 ? NEVER : snes.htime * 4u + 14;
}

static void plan(void) {
    uint32_t e = phase_at[snes.phase], i = irq_at();
    next_event = snes.line_start + (i < e ? i : e);
}

/* ---------------------------------------------------------------- DMA */

static const uint8_t dma_step[8][4] = { {0,0,0,0}, {0,1,0,1}, {0,0,0,0}, {0,0,1,1}, {0,1,2,3}, {0,1,0,1}, {0,0,0,0}, {0,0,1,1} };
static const uint8_t dma_unit[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };

static uint8_t bbus_read(uint8_t reg);
static void bbus_write(uint8_t reg, uint8_t v);
static void events(void);

/* memory access of DMA: no wait states, and it can't reach the B bus or its own registers */
static uint8_t raw_read(uint32_t a) {
    uint8_t *m = bus.rd[a >> 12];
    if (m) return m[a & 0xFFF];
    if (!(a & 0x400000)) {
        uint16_t o = a;
        if ((o >= 0x2100 && o < 0x2200) || (o >= 0x4000 && o < 0x4400 && !(o >= 0x4210 && o < 0x4220))) return 0;
    }
    uint32_t c = bus.clock;
    uint8_t v = bus_read_slow(a);
    bus.clock = c;
    return v;
}
static void raw_write(uint32_t a, uint8_t v) {
    uint8_t *m = bus.wr[a >> 12];
    if (m) { m[a & 0xFFF] = v; return; }
    if (!(a & 0x400000)) {
        uint16_t o = a;
        if ((o >= 0x2100 && o < 0x2200) || (o >= 0x4000 && o < 0x4400)) return;
    }
    uint32_t c = bus.clock;
    bus_write_slow(a, v);
    bus.clock = c;
}

static void dma_byte(const dma_t *d, uint32_t a, int unit) {
    uint8_t b = d->bbus + dma_step[d->ctrl & 7][unit];
    if (d->ctrl & 0x80) raw_write(a, bbus_read(b));
    else bbus_write(b, raw_read(a));
}

static void dma_run(uint8_t mask) {
    int cost = bus.free_time ? 0 : 8;
    bus.clock += cost * 2;
    for (int i = 0; i < 8; i++) if (mask & (1 << i)) {
        dma_t *d = &snes.dma[i];
        int step = d->ctrl & 8 ? 0 : d->ctrl & 16 ? -1 : 1, unit = 0;
        bus.clock += cost;
        do {
            dma_byte(d, (uint32_t)d->abank << 16 | d->aaddr, unit);
            d->aaddr += step;
            unit = (unit + 1) & 3;
            bus.clock += cost;
            if (bus.clock >= next_event) events();
        } while (--d->size);
    }
}

static void hdma_load(dma_t *d) {
    d->count = raw_read((uint32_t)d->abank << 16 | d->table++);
    bus.clock += 8;
    if (d->ctrl & 0x40) {
        d->size = raw_read((uint32_t)d->abank << 16 | d->table++);
        d->size |= raw_read((uint32_t)d->abank << 16 | d->table++) << 8;
        bus.clock += 16;
    }
    d->dead = d->count == 0;
    d->go = 1;
}

static void hdma_start(void) {
    for (int i = 0; i < 8; i++) {
        dma_t *d = &snes.dma[i];
        d->dead = 0; d->go = 1;
        if (snes.hdmaen & (1 << i)) { d->table = d->aaddr; hdma_load(d); }
    }
}

static void hdma_line(void) {
    uint32_t c = bus.clock;
    for (int i = 0; i < 8; i++) if (snes.hdmaen & (1 << i)) {
        dma_t *d = &snes.dma[i];
        if (d->dead || !d->go) continue;
        for (int k = 0; k < dma_unit[d->ctrl & 7]; k++) {
            uint32_t a = d->ctrl & 0x40 ? (uint32_t)d->ibank << 16 | d->size++ : (uint32_t)d->abank << 16 | d->table++;
            dma_byte(d, a, k);
            bus.clock += 8;
        }
        bus.clock += 8;
    }
    for (int i = 0; i < 8; i++) if (snes.hdmaen & (1 << i)) {
        dma_t *d = &snes.dma[i];
        if (d->dead) continue;
        d->count--;
        d->go = d->count >> 7;
        if (!(d->count & 0x7F)) hdma_load(d);
    }
    if (bus.free_time) bus.clock = c;
}

/* ---------------------------------------------------------------- the picture */

static struct { int tall, top, bottom, hdma, offset, lift; } view;      /* offset: picture row of the console's first line */

static void picture_begin(void) {
    int h = ppu_height();
    memset(&view, 0, sizeof view);
    int asked = ext.open && (ext.ctrl & T_ON);
    if (snes_view == VIEW_TALL || (snes_view == VIEW_AUTO && asked)) {
        view.tall = 1;
        view.top = asked ? ext.padtop : TALL_PAD;
        view.bottom = asked ? ext.padbot : TALL_PAD;
        if (view.top + h > TALL_H) view.top = TALL_H - h;
        if (view.top + h + view.bottom > TALL_H) view.bottom = TALL_H - h - view.top;
    }
    view.hdma = asked && (ext.ctrl & T_HDMA) ? 1 : 0;              /* the tables are long even if nobody sees it */
    view.offset = (TALL_H - view.top - h - view.bottom) / 2 + view.top;
    ppu_view_top = view.top;
    ppu_lift = 0;
    memset(snes_picture, 0, sizeof snes_picture);
}

static void picture_row(int row) { ppu_line(row, snes_picture + (view.offset + row) * 256); }

/* Added lines look like their neighbour: they are drawn together with the console's first and last line, with the
 * same scroll values and so on. With T_HDMA the tables go on through all lines that the game asked for instead */
/* X_LIFT, taken at the first line for the whole frame: the lifted rows at the top of the picture are drawn together with
 * the console's line they show, with its setup (a HUD whose colors or scroll HDMA changes line by line stays right) */
static void lift_begin(void) { view.lift = ppu_lift = ext.lift && view.top >= ext.lift ? ext.lift : 0; }

static void draw(void) {
    int h = ppu_height(), row = snes.line - 1;
    if (row < 0 || row >= h) return;
    if (row == 0 && !view.hdma) { lift_begin(); for (int r = -view.top + view.lift; r < 0; r++) picture_row(r); }
    if (row < view.lift) picture_row(row - view.top);
    picture_row(row);
    if (row == h - 1 && !view.hdma) for (int r = h; r < h + view.bottom; r++) picture_row(r);
}

static void hdma(void) {
    int h = ppu_height();
    if (snes.line > h) return;
    if (snes.line == 0 && view.hdma) {
        lift_begin();
        for (int r = -ext.padtop; r < 0; r++) { hdma_line(); if (r >= -view.top + view.lift) picture_row(r); }
    }
    hdma_line();
    if (snes.line == h && view.hdma)
        for (int r = 0; r < ext.padbot; r++) { if (r < view.bottom) picture_row(h + r); hdma_line(); }
}

/* ---------------------------------------------------------------- events */

static void line_start(void) {
    if (snes.line == 0) {
        snes.nmi_flag = 0;
        ppu.stat77 = 0;
        picture_begin();
        hdma_start();
    } else if (snes.line == ppu_height() + 1) {
        ppu_vblank();
        snes.nmi_flag = 1;
        if (snes.nmitimen & 0x80) cpu.nmi = 1;
        if (snes.nmitimen & 1) { snes.auto_joy[0] = snes.pad[0]; snes.auto_joy[1] = snes.pad[1]; snes.lag = 0; }
    }
}

static void events(void) {
    while (bus.clock >= next_event && !snes.frame_done) {
        uint32_t i = irq_at();
        if (i < phase_at[snes.phase]) {
            snes.irq_done = 1;
            snes.irq_flag = cpu.irq = 1;
            plan();
            continue;
        }
        switch (snes.phase++) {
        case P_START:   line_start(); break;
        case P_REFRESH: bus.clock += 40; break;
        case P_DRAW:    draw(); break;
        case P_HDMA:    hdma(); break;
        case P_END:
            snes.phase = P_START;
            snes.irq_done = 0;
            snes.line_start += LINE;
            if (++snes.line == LINES) { snes.line = 0; snes.field ^= 1; snes.frame_done = 1; }
            break;
        }
        plan();
    }
}

static int sync_point;                                         /* added code just charged time: an interrupt may come here */

void snes_frame(void) {
    int free_steps = 0;
    snes.frame_done = 0;
    snes.lag = 1;
    plan();
    while (!snes.frame_done) {
        while (bus.clock < next_event) {
            int bank = cpu.pbr & 0x7F;
            int added = ext_free_bank && bank >= ext_free_bank && bank < 0x7E;
            if (!bus.free_time && !added) {
                uint32_t c = bus.clock;
                int jml = ext_free_bank && !(cpu.nmi || (cpu.irq && !(cpu.p & 0x04))) && bus_peek((uint32_t)cpu.pbr << 16 | cpu.pc) == 0x5C;
                cpu_step();
                if (jml && (cpu.pbr & 0x7F) >= ext_free_bank && (cpu.pbr & 0x7F) < 0x7E) bus.clock = c;   /* the jump into added code is free too */
            } else {
                uint32_t c = bus.clock;
                uint8_t nmi = cpu.nmi, irq = cpu.irq;
                int hold = added && !sync_point;                  /* interrupts only where the added code charged time */
                int taken = added && !hold && (nmi || (irq && !(cpu.p & 0x04)));
                if (hold) cpu.nmi = cpu.irq = 0;
                cpu_step();
                if (hold) { cpu.nmi |= nmi; cpu.irq |= irq; }
                if (!taken) bus.clock = c;                       /* an interrupt costs what it always does */
                if (bus.free_time && ++free_steps > 400000) bus.free_time = 0;   /* a game that forgot to switch it off */
            }
            sync_point = 0;
            if (ext.charge) { bus.clock += ext.charge; ext.charge = 0; sync_point = 1; }
        }
        events();
    }
    apu_sync();
    bus.clock -= snes.line_start;                                  /* clocks start again with every frame */
    snes.apu_clock -= snes.line_start;
    snes.line_start = 0;
}

/* ---------------------------------------------------------------- registers */

static uint8_t bbus_read(uint8_t reg) {
    if (reg < 0x40) return ppu_read(reg);
    if (reg < 0x80) { apu_sync(); return apu_port_read(reg & 3); }
    if (reg == 0x80) { uint8_t v = snes.wram[snes.wmadd]; snes.wmadd = (snes.wmadd + 1) & (WRAM_SIZE - 1); return v; }
    if (reg >= 0xC0 || reg == X_LIFT) return ext_read(reg);
    return bus.open;
}

static void bbus_write(uint8_t reg, uint8_t v) {
    if (reg < 0x40) { ppu_write(reg, v); return; }
    if (reg < 0x80) { apu_sync(); apu_port_write(reg & 3, v); return; }
    switch (reg) {
    case 0x80: snes.wram[snes.wmadd] = v; snes.wmadd = (snes.wmadd + 1) & (WRAM_SIZE - 1); return;
    case 0x81: snes.wmadd = (snes.wmadd & 0x1FF00) | v; return;
    case 0x82: snes.wmadd = (snes.wmadd & 0x100FF) | v << 8; return;
    case 0x83: snes.wmadd = (snes.wmadd & 0x0FFFF) | (v & 1) << 16; return;
    }
    if (reg >= 0xC0 || reg == X_LIFT) ext_write(reg, v);
}

static uint8_t dma_reg_read(uint16_t o) {
    const dma_t *d = &snes.dma[(o >> 4) & 7];
    switch (o & 15) {
    case 0: return d->ctrl;           case 1: return d->bbus;
    case 2: return d->aaddr;          case 3: return d->aaddr >> 8;
    case 4: return d->abank;          case 5: return d->size;
    case 6: return d->size >> 8;      case 7: return d->ibank;
    case 8: return d->table;          case 9: return d->table >> 8;
    case 10: return d->count;         case 11: case 15: return d->hram;
    }
    return bus.open;
}

static void dma_reg_write(uint16_t o, uint8_t v) {
    dma_t *d = &snes.dma[(o >> 4) & 7];
    switch (o & 15) {
    case 0: d->ctrl = v; break;       case 1: d->bbus = v; break;
    case 2: d->aaddr = (d->aaddr & 0xFF00) | v; break;
    case 3: d->aaddr = (d->aaddr & 0x00FF) | v << 8; break;
    case 4: d->abank = v; break;
    case 5: d->size = (d->size & 0xFF00) | v; break;
    case 6: d->size = (d->size & 0x00FF) | v << 8; break;
    case 7: d->ibank = v; break;
    case 8: d->table = (d->table & 0xFF00) | v; break;
    case 9: d->table = (d->table & 0x00FF) | v << 8; break;
    case 10: d->count = v; break;     case 11: case 15: d->hram = v; break;
    }
}

static uint8_t pad_bit(int i) {
    if (snes.strobe & 1) return snes.pad[i] >> 15;
    uint8_t b = snes.shift[i] >> 31;
    snes.shift[i] = snes.shift[i] << 1 | 1;
    return b;
}

static uint8_t io_read(uint16_t o) {
    uint8_t v;
    if (o >= 0x4300 && o < 0x4380) return dma_reg_read(o);
    switch (o) {
    case 0x4016: return (bus.open & 0xFC) | pad_bit(0);
    case 0x4017: return (bus.open & 0xE0) | 0x1C | pad_bit(1);
    case 0x4210: v = snes.nmi_flag << 7 | (bus.open & 0x70) | 2; snes.nmi_flag = 0; return v;
    case 0x4211: v = snes.irq_flag << 7 | (bus.open & 0x7F); snes.irq_flag = cpu.irq = 0; return v;
    case 0x4212: {
        uint32_t h = line_clock(), first = ppu_height() + 1;
        v = (bus.open & 0x3E) | (vblank() ? 0x80 : 0) | (h < 4 || h >= 1096 ? 0x40 : 0);
        if ((snes.nmitimen & 1) && snes.line >= first && snes.line < first + 3) v |= 1;
        return v;
    }
    case 0x4213: return snes.wrio;
    case 0x4214: return snes.div_q;   case 0x4215: return snes.div_q >> 8;
    case 0x4216: return snes.mul_r;   case 0x4217: return snes.mul_r >> 8;
    case 0x4218: return snes.auto_joy[0]; case 0x4219: return snes.auto_joy[0] >> 8;
    case 0x421A: return snes.auto_joy[1]; case 0x421B: return snes.auto_joy[1] >> 8;
    case 0x421C: case 0x421D: case 0x421E: case 0x421F: return 0;
    }
    return bus.open;
}

static void map_speed(void) {
    int fast = snes.memsel & 1 ? 6 : 8;
    for (int b = 0x80; b < 0x100; b++) for (int p = b < 0xC0 ? 8 : 0; p < 16; p++) bus.speed[b << 4 | p] = fast;
}

static void io_write(uint16_t o, uint8_t v) {
    if (o >= 0x4300 && o < 0x4380) { dma_reg_write(o, v); return; }
    switch (o) {
    case 0x4016:
        if ((snes.strobe & 1) && !(v & 1)) for (int i = 0; i < 2; i++) snes.shift[i] = (uint32_t)snes.pad[i] << 16 | 0xFFFF;
        snes.strobe = v; snes.lag = 0;
        break;
    case 0x4200:
        if (!(snes.nmitimen & 0x80) && (v & 0x80) && snes.nmi_flag) cpu.nmi = 1;
        snes.nmitimen = v;
        if (!(v & 0x30)) snes.irq_flag = cpu.irq = 0;
        if (irq_at() <= line_clock()) snes.irq_done = 1;           /* that moment has passed on this line */
        plan();
        break;
    case 0x4201:
        if ((snes.wrio & 0x80) && !(v & 0x80)) ppu_latch();
        snes.wrio = v;
        break;
    case 0x4202: snes.mul_a = v; break;
    case 0x4203: snes.mul_r = snes.mul_a * v; snes.div_q = v; break;
    case 0x4204: snes.div_a = (snes.div_a & 0xFF00) | v; break;
    case 0x4205: snes.div_a = (snes.div_a & 0x00FF) | v << 8; break;
    case 0x4206:
        snes.div_q = v ? snes.div_a / v : 0xFFFF;
        snes.mul_r = v ? snes.div_a % v : snes.div_a;
        break;
    case 0x4207: case 0x4208: case 0x4209: case 0x420A: {
        uint16_t *t = o < 0x4209 ? &snes.htime : &snes.vtime, old = *t;
        *t = o & 1 ? (*t & 0x100) | v : (*t & 0xFF) | (v & 1) << 8;
        if (*t != old) { snes.irq_done = 0; if (irq_at() <= line_clock()) snes.irq_done = 1; }
        plan();
        break;
    }
    case 0x420B: if (v) dma_run(v); break;
    case 0x420C: snes.hdmaen = v; break;
    case 0x420D: snes.memsel = v; map_speed(); break;
    }
}

/* memory too small for a 4 KB page */
static uint8_t *small_sram(uint32_t a) {
    uint8_t b = a >> 16; uint16_t o = a;
    if (!sram_size || sram_size >= 0x1000) return 0;
    if (hirom ? (b & 0x60) == 0x20 && o >= 0x6000 && o < 0x8000 : (b & 0x7F) >= 0x70 && b != 0x7E && b != 0x7F && o < 0x8000)
        return &snes.sram[o & (sram_size - 1)];
    return 0;
}

uint8_t bus_read_slow(uint32_t a) {
    uint16_t o = a;
    if (!(a & 0x400000) && o < 0x6000) {
        bus.clock += (o & 0xFE00) == 0x4000 ? 12 : 6;
        if (o >= 0x2100 && o < 0x2200) return bus.open = bbus_read(o);
        if (o >= 0x4000) return bus.open = io_read(o);
        return bus.open;
    }
    bus.clock += bus.speed[a >> 12];
    uint8_t *m = small_sram(a);
    return m ? bus.open = *m : bus.open;
}

void bus_write_slow(uint32_t a, uint8_t v) {
    uint16_t o = a;
    bus.open = v;
    if (!(a & 0x400000) && o < 0x6000) {
        bus.clock += (o & 0xFE00) == 0x4000 ? 12 : 6;
        if (o >= 0x2100 && o < 0x2200) bbus_write(o, v);
        else if (o >= 0x4000) io_write(o, v);
        return;
    }
    bus.clock += bus.speed[a >> 12];
    uint8_t *m = small_sram(a);
    if (m) *m = v;
}

/* ---------------------------------------------------------------- cartridge */

/* ROM of an odd size: the last part repeats */
static uint32_t rom_at(uint32_t a) {
    uint32_t size = rom_size, base = 0, bit = 1u << 23;
    if (!size) return 0;
    while (a >= size) {
        while (!(a & bit)) bit >>= 1;
        a -= bit;
        if (size > bit) { size -= bit; base += bit; }
        bit >>= 1;
    }
    return base + a;
}

static void map_memory(void) {
    memset(&bus, 0, sizeof bus);
    for (int b = 0; b < 256; b++) for (int p = 0; p < 16; p++) {
        int page = b << 4 | p, low = b & 0x7F, system = !(b & 0x40);
        uint32_t o = p << 12;
        bus.speed[page] = system && p >= 2 && p < 6 ? 6 : 8;
        if (b == 0x7E || b == 0x7F) { bus.rd[page] = bus.wr[page] = &snes.wram[(b & 1) << 16 | o]; continue; }
        if (system && p < 2) { bus.rd[page] = bus.wr[page] = &snes.wram[o]; continue; }
        if (system && p < 6) continue;
        if (p >= 6 && p < 8 && ext_free_bank && low >= ext_free_bank && low < 0x7E) {   /* added-bank memory, only for added code
                                                   (also in banks $40-$7D, where a game of 2 MB or more has its added banks) */
            bus.rd[page] = bus.wr[page] = &snes.pram[(p - 6) << 12]; continue;
        }
        if (hirom) {
            if (p >= 8 || !system) bus.rd[page] = rom + rom_at((low & 0x3F) << 16 | o);
            else if ((low & 0x20) && sram_size >= 0x1000)
                bus.rd[page] = bus.wr[page] = &snes.sram[((low & 0x1F) << 13 | (o - 0x6000)) & (sram_size - 1)];
        } else if (low >= 0x70 && p < 8 && sram_size) {
            if (sram_size >= 0x1000) bus.rd[page] = bus.wr[page] = &snes.sram[((low & 15) << 15 | o) & (sram_size - 1)];
        } else if (p >= 8 || !system) bus.rd[page] = rom + rom_at(low << 15 | (o & 0x7FFF));
    }
}

/* the game's own description of itself, at $FFC0 as the console sees it */
static int header_score(size_t at) {
    if (at + 0x40 > rom_size) return -1;
    const uint8_t *h = rom + at;
    int score = 0, map = h[0x15] & 0x2F, start = h[0x3C] | h[0x3D] << 8;
    if ((h[0x1C] | h[0x1D] << 8) + (h[0x1E] | h[0x1F] << 8) == 0xFFFF) score += 4;
    if (map == (at > 0x8000 ? 0x21 : 0x20)) score += 3;
    if (start < 0x8000) return -1;
    uint8_t op = rom[(at & ~0x7FFFu) + (start & 0x7FFF)];
    if (op == 0x78 || op == 0x18 || op == 0x38 || op == 0x9C || op == 0x4C || op == 0x5C || op == 0xC2 || op == 0xE2) score += 2;
    for (int i = 0; i < 21; i++) if (h[i] < 32) return score - 2;
    return score + 1;
}

void snes_unload(void) { free(rom); rom = 0; rom_size = sram_size = 0; }

int snes_load(const uint8_t *data, size_t size) {
    snes_unload();
    if (size % 1024 == 512) { data += 512; size -= 512; }           /* header of an old copying device */
    if (size < 0x8000 || size > 0x800000) { error = "The file has the wrong size for a Super NES game."; return 0; }
    rom_size = (size + 0xFFF) & ~(size_t)0xFFF;
    if (!(rom = calloc(1, rom_size))) { error = "Not enough memory."; return 0; }
    memcpy(rom, data, size);
    ext_free_bank = 0;
    if (size >= FOOTER_LEN && !memcmp(data + size - FOOTER_LEN, "VERTSNES", 8)) ext_free_bank = data[size - FOOTER_LEN + 8] & 0x7F;
    int lo = header_score(0x7FC0), hi = header_score(0xFFC0);
    if (lo < 0 && hi < 0) { error = "This doesn't look like a Super NES game."; snes_unload(); return 0; }
    hirom = hi > lo;
    const uint8_t *h = rom + (hirom ? 0xFFC0 : 0x7FC0);
    if ((h[0x16] & 15) >= 3) { error = "This game has an extra chip in its cartridge, which this core doesn't have."; snes_unload(); return 0; }
    sram_size = h[0x18] && h[0x18] < 8 ? (size_t)1024 << h[0x18] : 0;
    memset(snes.sram, 0xFF, sizeof snes.sram);
    snes_reset();
    return 1;
}

void snes_reset(void) {
    memset(&snes, 0, offsetof(snes_t, wram));
    memset(snes.wram, 0x55, sizeof snes.wram);
    memset(snes.pram, 0, sizeof snes.pram);
    snes.wrio = 0xFF;
    snes.htime = snes.vtime = 0x1FF;
    for (int i = 0; i < 8; i++) memset(&snes.dma[i], 0xFF, offsetof(dma_t, dead));
    map_memory();
    ppu_reset();
    ext_reset();
    apu_reset();
    cpu_reset();
    plan();
}

/* ---------------------------------------------------------------- save states */

#define STATE_MAGIC 0x31535356u        /* "VSS1" */

size_t snes_state_size(void) { return 8 + sizeof snes + sizeof ppu + sizeof ext + sizeof cpu + 12 + apu_state_size(); }

void snes_state_save(uint8_t *to) {
    uint32_t head[2] = { STATE_MAGIC, (uint32_t)snes_state_size() }, b[3] = { bus.clock, bus.free_time, bus.open };
#define PUT(x) (memcpy(to, &x, sizeof x), to += sizeof x)
    PUT(head); PUT(snes); PUT(ppu); PUT(ext); PUT(cpu); PUT(b);
#undef PUT
    apu_state_save(to);
}

int snes_state_load(const uint8_t *from, size_t size) {
    uint32_t head[2], b[3];
#define GET(x) (memcpy(&x, from, sizeof x), from += sizeof x)
    if (size < snes_state_size()) return 0;
    GET(head);
    if (head[0] != STATE_MAGIC || head[1] != snes_state_size()) return 0;
    GET(snes); GET(ppu); GET(ext); GET(cpu); GET(b);
#undef GET
    bus.clock = b[0]; bus.free_time = b[1]; bus.open = b[2];
    apu_state_load(from);
    map_speed();
    plan();
    return 1;
}
