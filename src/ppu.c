/* ppu.c: every layer of a line becomes 256 words, order in the top byte. The front pixel is then simply the
 * largest word, which the compiler turns into vector code. */
#include <string.h>
#include "ppu.h"
#include "ext.h"
#include "bus.h"
#include "snes.h"

ppu_t ppu;

/* pixel word: order 31-24, layer 23-16 (0-3 backgrounds, 4 sprites, 5 backdrop, 6 sprites without color math), color 14-0 */
enum { L_OBJ = 4, L_BACK = 5, L_OBJ_NOMATH = 6 };
#define W 256

static uint64_t spread[256], spread_flip[256];   /* 8 bits of a bit plane as 8 bytes */
static uint32_t shade[3][32];
static int      shade_for = -1;

void ppu_reset(void) {
    memset(&ppu, 0, sizeof ppu);
    ppu.inidisp = 0x80;
    for (int i = 0; i < 256; i++) {
        uint64_t a = 0, b = 0;
        for (int k = 0; k < 8; k++) if (i & (0x80 >> k)) { a |= 1ull << (8 * k); b |= 1ull << (8 * (7 - k)); }
        spread[i] = a; spread_flip[i] = b;
    }
    shade_for = -1;
}

/* ---------------------------------------------------------------- registers */

static const uint8_t vm_step[4] = { 1, 32, 128, 128 };

static uint32_t vm_address(void) {
    uint16_t a = ppu.vmadd;
    switch ((ppu.vmain >> 2) & 3) {
    case 1: a = (a & 0xFF00) | ((a & 0x001F) << 3) | ((a >> 5) & 7); break;
    case 2: a = (a & 0xFE00) | ((a & 0x003F) << 3) | ((a >> 6) & 7); break;
    case 3: a = (a & 0xFC00) | ((a & 0x007F) << 3) | ((a >> 7) & 7); break;
    }
    return (a & 0x7FFF) | (uint32_t)ext.vmbank << 15;
}

static void vm_write(int high, uint8_t v) {
    if (snes_can_touch_vram()) {
        uint16_t *w = &ppu.vram[vm_address()];
        *w = high ? (*w & 0x00FF) | v << 8 : (*w & 0xFF00) | v;
    }
    if ((ppu.vmain >> 7) == high) ppu.vmadd += vm_step[ppu.vmain & 3];
}

static uint8_t vm_read(int high) {
    uint8_t v = high ? ppu.vmbuf >> 8 : ppu.vmbuf & 0xFF;
    if ((ppu.vmain >> 7) == high) { ppu.vmbuf = ppu.vram[vm_address()]; ppu.vmadd += vm_step[ppu.vmain & 3]; }
    return v;
}

static void oam_write(uint8_t v) {
    uint16_t a = ppu.oamadd;
    if (a >= 512) ppu.oam[512 | (a & 31)] = v;
    else if (a & 1) { ppu.oam[a - 1] = ppu.oambuf; ppu.oam[a] = v; }
    if (!(a & 1)) ppu.oambuf = v;
    ppu.oamadd = (a + 1) & 1023;
}

static void bg_ofs(int i, uint8_t v, int vertical) {
    if (vertical) ppu.vofs[i] = ((v << 8) | ppu.ofs_latch) & 0x3FF;
    else {
        ppu.hofs[i] = ((v << 8) | (ppu.ofs_latch & ~7) | (ppu.ofs_latch2 & 7)) & 0x3FF;
        ppu.ofs_latch2 = v;
    }
    ppu.ofs_latch = v;
}

static int16_t m7_word(uint8_t v) {
    int16_t w = (int16_t)(v << 8 | ppu.m7_latch);
    ppu.m7_latch = v;
    return w;
}

void ppu_write(uint8_t reg, uint8_t v) {
    switch (reg) {
    case 0x00: ppu.inidisp = v; break;
    case 0x01: ppu.obsel = v; break;
    case 0x02: ppu.oamreload = (ppu.oamreload & 0x600) | v << 1; ppu.oamadd = ppu.oamreload & 0x3FF; break;
    case 0x03: ppu.oamreload = (ppu.oamreload & 0x1FE) | (v & 1) << 9 | (v & 0x80) << 3; ppu.oamadd = ppu.oamreload & 0x3FF; break;
    case 0x04: oam_write(v); break;
    case 0x05: ppu.bgmode = v; break;
    case 0x06: ppu.mosaic = v; break;
    case 0x07: case 0x08: case 0x09: case 0x0A: ppu.bgsc[reg - 7] = v; break;
    case 0x0B: case 0x0C: ppu.nba[reg - 0x0B] = v; break;
    case 0x0D: bg_ofs(0, v, 0); ppu.m7hofs = (int16_t)(m7_word(v) << 3) >> 3; break;
    case 0x0E: bg_ofs(0, v, 1); ppu.m7vofs = (int16_t)(m7_word(v) << 3) >> 3; break;
    case 0x0F: case 0x11: case 0x13: bg_ofs((reg - 0x0D) >> 1, v, 0); break;
    case 0x10: case 0x12: case 0x14: bg_ofs((reg - 0x0D) >> 1, v, 1); break;
    case 0x15: ppu.vmain = v; break;
    case 0x16: ppu.vmadd = (ppu.vmadd & 0xFF00) | v; ppu.vmbuf = ppu.vram[vm_address()]; break;
    case 0x17: ppu.vmadd = (ppu.vmadd & 0x00FF) | v << 8; ppu.vmbuf = ppu.vram[vm_address()]; break;
    case 0x18: vm_write(0, v); break;
    case 0x19: vm_write(1, v); break;
    case 0x1A: ppu.m7sel = v; break;
    case 0x1B: case 0x1C: case 0x1D: case 0x1E: ppu.m7[reg - 0x1B] = m7_word(v); break;
    case 0x1F: ppu.m7x = (int16_t)(m7_word(v) << 3) >> 3; break;
    case 0x20: ppu.m7y = (int16_t)(m7_word(v) << 3) >> 3; break;
    case 0x21: ppu.cgadd = v; ppu.cgflip = 0; break;
    case 0x22:
        if (ppu.cgflip) ppu.cg[ppu.cgadd++] = (v & 0x7F) << 8 | ppu.cgbuf;
        else ppu.cgbuf = v;
        ppu.cgflip ^= 1;
        break;
    case 0x23: case 0x24: case 0x25: ppu.wsel[reg - 0x23] = v; break;
    case 0x26: case 0x27: case 0x28: case 0x29: ppu.wh[reg - 0x26] = v; break;
    case 0x2A: case 0x2B: ppu.wlog[reg - 0x2A] = v; break;
    case 0x2C: ppu.tm = v; break;
    case 0x2D: ppu.ts = v; break;
    case 0x2E: ppu.tmw = v; break;
    case 0x2F: ppu.tsw = v; break;
    case 0x30: ppu.cgwsel = v; break;
    case 0x31: ppu.cgadsub = v; break;
    case 0x32:
        if (v & 0x20) ppu.fixed = (ppu.fixed & ~0x001F) | (v & 31);
        if (v & 0x40) ppu.fixed = (ppu.fixed & ~0x03E0) | (v & 31) << 5;
        if (v & 0x80) ppu.fixed = (ppu.fixed & ~0x7C00) | (v & 31) << 10;
        break;
    case 0x33: ppu.setini = v; break;
    }
}

void ppu_latch(void) {
    ppu.hcount = snes_hcount();
    ppu.vcount = snes_vcount();
    ppu.latched = 0x40;
}

uint8_t ppu_read(uint8_t reg) {
    switch (reg) {
    case 0x34: case 0x35: case 0x36: {
        int32_t r = ppu.m7[0] * (int8_t)(ppu.m7[1] >> 8);
        return ppu.open1 = r >> (8 * (reg - 0x34));
    }
    case 0x37: ppu_latch(); return bus.open;
    case 0x38: {
        uint16_t a = ppu.oamadd;
        ppu.oamadd = (a + 1) & 1023;
        return ppu.open1 = ppu.oam[a >= 512 ? 512 | (a & 31) : a];
    }
    case 0x39: return ppu.open1 = vm_read(0);
    case 0x3A: return ppu.open1 = vm_read(1);
    case 0x3B:
        if (ppu.cgflip) ppu.open2 = (ppu.open2 & 0x80) | ppu.cg[ppu.cgadd++] >> 8;
        else ppu.open2 = ppu.cg[ppu.cgadd] & 0xFF;
        ppu.cgflip ^= 1;
        return ppu.open2;
    case 0x3C:
        ppu.open2 = ppu.hflip ? (ppu.open2 & 0xFE) | ppu.hcount >> 8 : ppu.hcount & 0xFF;
        ppu.hflip ^= 1;
        return ppu.open2;
    case 0x3D:
        ppu.open2 = ppu.vflip ? (ppu.open2 & 0xFE) | ppu.vcount >> 8 : ppu.vcount & 0xFF;
        ppu.vflip ^= 1;
        return ppu.open2;
    case 0x3E: return ppu.open1 = ppu.stat77 | (ppu.open1 & 0x10) | 1;
    case 0x3F: {
        uint8_t v = snes_field() << 7 | ppu.latched | (ppu.open2 & 0x20) | 3;
        ppu.latched = ppu.hflip = ppu.vflip = 0;
        return ppu.open2 = v;
    }
    case 0x04: case 0x05: case 0x06: case 0x08: case 0x09: case 0x0A:
    case 0x14: case 0x15: case 0x16: case 0x18: case 0x19: case 0x1A:
    case 0x24: case 0x25: case 0x26: case 0x28: case 0x29: case 0x2A: return ppu.open1;
    }
    return bus.open;
}

void ppu_vblank(void) {
    if (!(ppu.inidisp & 0x80)) ppu.oamadd = ppu.oamreload & 0x3FF;
}

/* ---------------------------------------------------------------- backgrounds */

static uint32_t layer[2][W + 16];     /* [1] only for the 512 pixel modes: the half that goes to the sub screen */

/* eight color numbers of one tile row, as bytes */
static inline uint64_t tile_row(const uint16_t *vram, uint32_t at, int planes, int flip) {
    const uint64_t *s = flip ? spread_flip : spread;
    uint16_t w = vram[at & 0x7FFF];
    uint64_t p = s[w & 255] | s[w >> 8] << 1;
    if (planes >= 4) { w = vram[(at + 8) & 0x7FFF]; p |= s[w & 255] << 2 | s[w >> 8] << 3; }
    if (planes == 8) {
        w = vram[(at + 16) & 0x7FFF]; p |= s[w & 255] << 4 | s[w >> 8] << 5;
        w = vram[(at + 24) & 0x7FFF]; p |= s[w & 255] << 6 | s[w >> 8] << 7;
    }
    return p;
}

static inline uint16_t direct_color(int c, int pal) {
    return (c & 7) << 2 | (pal & 1) << 1 | (c & 0x38) << 4 | (pal & 2) << 5 | (c & 0xC0) << 7 | (pal & 4) << 10;
}

typedef struct { const uint16_t *map, *tiles; uint32_t base, chars; int wide, high; } bgmap_t;

static uint16_t map_entry(const bgmap_t *m, int col, int row) {
    uint32_t a = m->base + ((row & 31) << 5) + (col & 31);
    if (m->wide && (col & 32)) a += 0x400;
    if (m->high && (row & 32)) a += m->wide ? 0x800 : 0x400;
    return m->map[a & 0x7FFF];
}

/* returns 0 if this background shows nothing on this line */
static int bg_line(int n, int planes, int palbase, int v, int added, const uint32_t order[2]) {
    int mode = ppu.bgmode & 7, hires = mode == 5 || mode == 6;
    int big = (ppu.bgmode >> (4 + n)) & 1;
    uint8_t band = ext.band[n];
    bgmap_t m = { ppu.vram, ppu.vram, 0, ((ppu.nba[n >> 1] >> (n & 1 ? 4 : 0)) & 7) << 12, 0, 0 };
    uint8_t sc = ppu.bgsc[n];

    if (added && (band & B_MODE) == B_BLANK) return 0;
    if ((band & B_MODE) == B_MAP && (added || (band & B_ALL))) {
        m.map = ppu.vram + 0x8000;
        sc = ext.bsc[n];
        if (band & B_TILES) m.tiles = ppu.vram + 0x8000;
    }
    m.base = (sc & 0x7C) << 8; m.wide = sc & 1; m.high = sc & 2;

    int size = ppu.mosaic >> 4, mosaic = (ppu.mosaic >> n) & 1 && size;
    if (mosaic) { int off = (v - 1) % (size + 1); v -= off < 0 ? off + size + 1 : off; }

    if (hires && (ppu.setini & 1)) v = v * 2 + snes_field();       /* 448 lines: every frame shows half of them */

    int tw = big || hires ? 16 : 8, th = big ? 16 : 8;
    int hofs = ppu.hofs[n], vofs = ppu.vofs[n];
    if (added && (band & B_SCROLL)) { hofs = ext.bhofs[n]; vofs = ext.bvofs[n]; }
    int opt = (mode == 2 || mode == 4 || mode == 6);
    uint32_t *out[2] = { layer[0], layer[1] };
    memset(layer[0], 0, sizeof layer[0]);
    if (hires) memset(layer[1], 0, sizeof layer[1]);

    bgmap_t om = { ppu.vram, 0, (ppu.bgsc[2] & 0x7C) << 8, 0, ppu.bgsc[2] & 1, ppu.bgsc[2] & 2 };
    int columns = hires ? 66 : 33;                       /* of 8 pixels each */
    int fine = hires ? (hofs * 2) & 7 : hofs & 7;
    static uint32_t line[8 * 67];
    uint32_t *to = line;
    memset(line, 0, sizeof line);

    for (int c = 0; c < columns; c++, to += 8) {
        int x = hires ? (hofs * 2 & ~7) + c * 8 : (hofs & ~7) + c * 8, y = vofs + v;
        int oc = hires ? c >> 1 : c;
        if (opt && oc > 0) {                             /* the first column can't be moved */
            int ox = ((ppu.hofs[2] & ~7) + (oc - 1) * 8) >> 3, oy = ppu.vofs[2] >> 3;
            uint16_t h = map_entry(&om, ox, oy), e = 0x2000 << n;
            if (mode == 4) {
                if (h & e) { if (h & 0x8000) y = (h & 0x3FF) + v; else x = (h & 0x3F8) + c * 8; }
            } else {
                uint16_t w = map_entry(&om, ox, oy + 1);
                if (h & e) x = hires ? (h & 0x3F8) * 2 + c * 8 : (h & 0x3F8) + c * 8;
                if (w & e) y = (w & 0x3FF) + v;
            }
        }
        uint16_t t = map_entry(&m, tw == 16 ? x >> 4 : x >> 3, th == 16 ? y >> 4 : y >> 3);
        int ch = t & 0x3FF, fy = y & 7;
        if (t & 0x8000) fy = 7 - fy;
        if (th == 16 && ((y >> 3) & 1) != (t >> 15)) ch += 16;
        if (tw == 16 && ((x >> 3) & 1) != ((t >> 14) & 1)) ch += 1;
        uint64_t p = tile_row(m.tiles, m.chars + (ch & 0x3FF) * planes * 4 + fy, planes, t & 0x4000);
        if (!p) continue;
        uint32_t head = order[(t >> 13) & 1] | n << 16;
        int pal = (t >> 10) & 7;
        if (planes == 8 && (ppu.cgwsel & 1)) {
            for (int i = 0; i < 8; i++, p >>= 8) if (p & 255) to[i] = head | direct_color(p & 255, pal);
        } else {
            const uint16_t *cg = ppu.cg + (planes == 8 ? 0 : palbase + (pal << planes));
            for (int i = 0; i < 8; i++, p >>= 8) if (p & 255) to[i] = head | cg[p & 255];
        }
    }
    if (hires) for (int i = 0; i < W; i++) { out[1][i] = line[fine + i * 2]; out[0][i] = line[fine + i * 2 + 1]; }
    else memcpy(out[0], line + fine, W * 4);
    if (mosaic) for (int k = 0; k <= hires; k++) for (int i = 0; i < W; i++) out[k][i] = out[k][i - i % (size + 1)];
    return 1;
}

static int mode7_line(int n, int v, int added, const uint32_t order[2]) {
    if (added && (ext.band[n] & B_MODE) == B_BLANK) return 0;
    int size = ppu.mosaic >> 4, mosaic = (ppu.mosaic >> n) & 1 && size;
    if (mosaic) { int off = (v - 1) % (size + 1); v -= off < 0 ? off + size + 1 : off; }
    int sy = ppu.m7sel & 2 ? 255 - v : v;
    int a = ppu.m7[0], b = ppu.m7[1], c = ppu.m7[2], d = ppu.m7[3], cx = ppu.m7x, cy = ppu.m7y;
    int dx = ppu.m7hofs - cx, dy = ppu.m7vofs - cy;
    dx = dx & 0x2000 ? dx | ~1023 : dx & 1023;           /* the console keeps only 11 bits of these */
    dy = dy & 0x2000 ? dy | ~1023 : dy & 1023;
    int32_t px = ((a * dx) & ~63) + ((b * dy) & ~63) + ((b * sy) & ~63) + (cx << 8);
    int32_t py = ((c * dx) & ~63) + ((d * dy) & ~63) + ((d * sy) & ~63) + (cy << 8);
    if (ppu.m7sel & 1) { px += a * 255; py += c * 255; a = -a; c = -c; }
    int over = ppu.m7sel >> 6, direct = (ppu.cgwsel & 1) && n == 0;
    const uint16_t *vram = ppu.vram;
    uint32_t *o = layer[0];
    for (int x = 0; x < W; x++, px += a, py += c) {
        int tx = px >> 8, ty = py >> 8, tile;
        o[x] = 0;
        if ((tx | ty) & ~1023) {
            if (over == 2) continue;
            if (over == 3) tile = 0;
            else tile = vram[((ty & 1023) >> 3) << 7 | (tx & 1023) >> 3] & 255;
        } else tile = vram[(ty >> 3) << 7 | tx >> 3] & 255;
        int p = vram[tile << 6 | (ty & 7) << 3 | (tx & 7)] >> 8, hi = 0;
        if (n == 1) { hi = p >> 7; p &= 127; }
        if (p) o[x] = order[hi] | n << 16 | (direct ? direct_color(p, 0) : ppu.cg[p]);
    }
    if (mosaic) for (int i = 0; i < W; i++) o[i] = o[i - i % (size + 1)];
    return 1;
}

/* ---------------------------------------------------------------- sprites */

static const uint8_t obj_w[8][2] = { {8,16}, {8,32}, {8,64}, {16,32}, {16,64}, {32,64}, {16,32}, {16,32} };
static const uint8_t obj_h[8][2] = { {8,16}, {8,32}, {8,64}, {16,32}, {16,64}, {32,64}, {32,64}, {32,32} };

/* Which row of a sprite is on this picture row, or -1. The console only has 8 bits of Y. Without the high bytes of
 * ext.h an added line shows just the rest of sprites that are partly in the console's picture, because games park
 * unused sprites right below it. */
static inline int obj_row(int i, int y, int h, int row, int height) {
    if (ext.ctrl & T_OAMY) { int r = row - ((int8_t)ext.oamy[i] * 256 + y); return r >= 0 && r < h ? r : -1; }
    if (row >= 0 && row < height) { int r = (row - y) & 255; return r < h ? r : -1; }
    int r = row < 0 ? (y + h > 256 ? row - y + 256 : -1) : (y < height ? row - y : -1);
    return r >= 0 && r < h ? r : -1;
}

static int obj_line(int row, const uint32_t order[4]) {
    int height = ppu_height(), size = ppu.obsel >> 5, limit = !(ext.ctrl & T_NOLIMIT);
    int first = ppu.oamreload & 0x400 ? (ppu.oamadd >> 2) & 127 : 0;
    struct { int16_t x; uint8_t i, r, w, h; } hit[128];
    int hits = 0, tiles = 0;

    for (int k = 0; k < 128; k++) {
        int i = (first + k) & 127;
        uint8_t hi = ppu.oam[512 + (i >> 2)] >> ((i & 3) * 2);
        int w = obj_w[size][(hi >> 1) & 1], h = obj_h[size][(hi >> 1) & 1];
        int r = obj_row(i, ppu.oam[i * 4 + 1], h, row, height);
        if (r < 0) continue;
        int x = ppu.oam[i * 4] | (hi & 1) << 8;
        if (x > 256) x -= 512;
        if (x + w <= 0 || x > 256) continue;
        if (limit && hits == 32) { ppu.stat77 |= 0x40; break; }
        hit[hits].x = x; hit[hits].i = i; hit[hits].r = r; hit[hits].w = w; hit[hits++].h = h;
    }
    if (!hits) return 0;

    memset(layer[0], 0, sizeof layer[0]);
    uint32_t base = (ppu.obsel & 7) << 13, gap = (((ppu.obsel >> 3) & 3) + 1) << 12;
    for (int k = hits - 1; k >= 0; k--) {                /* back to front; over the limit the front ones go missing */
        const uint8_t *s = &ppu.oam[hit[k].i * 4];
        int at = s[3], w = hit[k].w, r = hit[k].r;
        if (at & 0x80) r = hit[k].h - 1 - r;
        int ch = s[2], pal = (at >> 1) & 7;
        uint32_t chars = base + (at & 1 ? gap : 0);
        uint32_t head = order[(at >> 4) & 3] | (pal & 4 ? L_OBJ : L_OBJ_NOMATH) << 16;
        const uint16_t *cg = ppu.cg + 128 + pal * 16;
        for (int c = 0; c < w; c += 8) {
            int x = hit[k].x + c;
            if (x <= -8 || x >= W) continue;
            if (limit && ++tiles > 34) { ppu.stat77 |= 0x80; return 1; }
            int tc = (at & 0x40 ? w - 8 - c : c) >> 3;
            int t = ((ch + (r >> 3) * 16) & 0xF0) | ((ch + tc) & 15);
            uint64_t p = tile_row(ppu.vram, chars + t * 16 + (r & 7), 4, at & 0x40);
            for (int i = 0; i < 8 && p; i++, p >>= 8) if ((p & 255) && x + i >= 0) layer[0][x + i] = head | cg[p & 255];
        }
    }
    return 1;
}

/* ---------------------------------------------------------------- windows, color math, output */

/* 1 where layer n (0-3 backgrounds, 4 sprites, 5 color window) is inside its window */
static int window(int n, uint8_t *in) {
    int sel = (ppu.wsel[n >> 1] >> (n & 1 ? 4 : 0)) & 15;
    int logic = n < 4 ? (ppu.wlog[0] >> (n * 2)) & 3 : (ppu.wlog[1] >> ((n - 4) * 2)) & 3;
    if (!(sel & 10)) return 0;
    uint8_t a[W], b[W];
    int l1 = ppu.wh[0], r1 = ppu.wh[1], l2 = ppu.wh[2], r2 = ppu.wh[3];
    if (sel & 2) { memset(a, sel & 1, W); if (l1 <= r1) memset(a + l1, !(sel & 1), r1 - l1 + 1); }
    if (sel & 8) { memset(b, (sel >> 2) & 1, W); if (l2 <= r2) memset(b + l2, !(sel & 4), r2 - l2 + 1); }
    if (!(sel & 8)) memcpy(in, a, W);
    else if (!(sel & 2)) memcpy(in, b, W);
    else switch (logic) {
    case 0: for (int i = 0; i < W; i++) in[i] = a[i] | b[i]; break;
    case 1: for (int i = 0; i < W; i++) in[i] = a[i] & b[i]; break;
    case 2: for (int i = 0; i < W; i++) in[i] = a[i] ^ b[i]; break;
    case 3: for (int i = 0; i < W; i++) in[i] = a[i] ^ b[i] ^ 1; break;
    }
    return 1;
}

static void put(uint32_t *restrict screen, const uint32_t *restrict l, const uint8_t *restrict in) {
    if (in) for (int i = 0; i < W; i++) { uint32_t p = l[i] & (in[i] - 1u); screen[i] = p > screen[i] ? p : screen[i]; }
    else    for (int i = 0; i < W; i++) screen[i] = l[i] > screen[i] ? l[i] : screen[i];
}

static uint16_t color_math(uint32_t a, uint32_t b, int sub, int half) {
    int r, g, bl;
    if (sub) {
        r = (int)(a & 31) - (int)(b & 31); g = (int)((a >> 5) & 31) - (int)((b >> 5) & 31); bl = (int)((a >> 10) & 31) - (int)((b >> 10) & 31);
        if (r < 0) r = 0;
        if (g < 0) g = 0;
        if (bl < 0) bl = 0;
        if (half) { r >>= 1; g >>= 1; bl >>= 1; }
    } else {
        r = (a & 31) + (b & 31); g = ((a >> 5) & 31) + ((b >> 5) & 31); bl = ((a >> 10) & 31) + ((b >> 10) & 31);
        if (half) { r >>= 1; g >>= 1; bl >>= 1; }
        if (r > 31) r = 31;
        if (g > 31) g = 31;
        if (bl > 31) bl = 31;
    }
    return r | g << 5 | bl << 10;
}

/* order of the layers, back to front from 1 up: [mode][BG1 low, BG1 high, BG2 low ... BG4 high], sprites 0-3 */
static const uint8_t bg_order[9][8] = {
    { 8, 11, 7, 10, 2, 5, 1, 4 },  { 6, 9, 5, 8, 1, 3 },  { 3, 7, 1, 5 },  { 3, 7, 1, 5 },
    { 3, 7, 1, 5 },  { 3, 7, 1, 5 },  { 3, 7 },  { 3, 3, 1, 5 },  { 6, 9, 5, 8, 1, 11 }       /* 8: mode 1, BG3 in front */
};
static const uint8_t obj_order[9][4] = {
    { 3, 6, 9, 12 }, { 2, 4, 7, 10 }, { 2, 4, 6, 8 }, { 2, 4, 6, 8 }, { 2, 4, 6, 8 }, { 2, 4, 6, 8 }, { 2, 4, 6, 8 }, { 2, 4, 6, 8 }, { 2, 4, 7, 10 }
};
static const uint8_t bg_planes[8][4] = { {2,2,2,2}, {4,4,2,0}, {4,4,0,0}, {8,4,0,0}, {8,2,0,0}, {4,2,0,0}, {4,0,0,0}, {8,0,0,0} };

int ppu_view_top, ppu_lift;

void ppu_line(int row, uint32_t *out) {
    if (ppu.inidisp & 0x80) { memset(out, 0, W * 4); return; }
    static uint32_t main_[W], sub_[W];
    int mode = ppu.bgmode & 7, table = mode == 1 && (ppu.bgmode & 8) ? 8 : mode;
    int added = row < 0 || row >= ppu_height(), v = row + 1;
    /* X_LIFT: the first lines of the layers marked B_LIFT (a HUD) are drawn on the top lines of the tall picture (snes.c
     * draws each of those rows together with the console's line it shows, so with that line's setup), and on the
     * console's own first lines these layers are drawn as on the added lines (band mode and band scroll). Only while at
     * least that many added lines show above. */
    int lift = ppu_lift;
    int lift_new = lift && row >= -ppu_view_top && row < lift - ppu_view_top, lift_old = lift && row >= 0 && row < lift;
    int blend = (mode == 5 || mode == 6 || (ppu.setini & 8));     /* 512 pixels: shown as the mix of both screens */
    int math = ppu.cgadsub & 0x3F, use_sub = (ppu.cgwsel & 2) != 0, need_sub = (math && use_sub) || blend;
    uint8_t in[W], clip[W];

    for (int i = 0; i < W; i++) main_[i] = L_BACK << 16 | ppu.cg[0];
    if (need_sub) for (int i = 0; i < W; i++) sub_[i] = L_BACK << 16 | ppu.fixed;

    for (int n = 0; n <= 4; n++) {
        int on_main = (ppu.tm >> n) & 1, on_sub = need_sub && ((ppu.ts >> n) & 1), shown;
        if (!on_main && !on_sub) continue;
        if (n == 4) {
            uint32_t o[4];
            for (int k = 0; k < 4; k++) o[k] = (uint32_t)obj_order[table][k] << 24;
            shown = obj_line(row, o);
        } else {
            uint32_t o[2] = { (uint32_t)bg_order[table][n * 2] << 24, (uint32_t)bg_order[table][n * 2 + 1] << 24 };
            int a = added, lv = v;
            if (ext.band[n] & B_LIFT) {
                if (lift_new) { a = 0; lv = row + ppu_view_top + 1; }
                else if (lift_old) a = 1;
            }
            if (mode == 7) shown = (n == 0 || (n == 1 && (ppu.setini & 0x40))) && mode7_line(n, lv, a, o);
            else shown = bg_planes[mode][n] && bg_line(n, bg_planes[mode][n], mode == 0 ? n * 32 : 0, lv, a, o);
        }
        if (!shown) continue;
        int win = ((ppu.tmw | ppu.tsw) >> n) & 1 && window(n, in);
        if (on_main) put(main_, layer[0], win && ((ppu.tmw >> n) & 1) ? in : 0);
        if (on_sub)  put(sub_, layer[n < 4 && (mode == 5 || mode == 6)], win && ((ppu.tsw >> n) & 1) ? in : 0);
    }

    int bright = ppu.inidisp & 15;
    if (bright != shade_for) {
        shade_for = bright;
        for (int i = 0; i < 32; i++) {
            uint32_t c = (i << 3 | i >> 2) * bright / 15;
            shade[0][i] = c << 16; shade[1][i] = c << 8; shade[2][i] = c;
        }
    }

    int black = ppu.cgwsel >> 6, off = (ppu.cgwsel >> 4) & 3;       /* 0 never, 1 outside the window, 2 inside, 3 always */
    if (math || black) {
        if (!window(5, clip)) memset(clip, 0, W);
        int half = ppu.cgadsub & 0x40, minus = ppu.cgadsub & 0x80;
        for (int i = 0; i < W; i++) {
            uint32_t p = main_[i];
            int cut = black == 3 || (black == 2 && clip[i]) || (black == 1 && !clip[i]);
            int no = off == 3 || (off == 2 && clip[i]) || (off == 1 && !clip[i]);
            uint32_t c = cut ? 0 : p & 0x7FFF;
            if (!no && ((math >> ((p >> 16) & 7)) & 1)) {
                uint32_t s = use_sub ? sub_[i] : (uint32_t)(L_BACK << 16 | ppu.fixed);
                int plain = use_sub && ((s >> 16) & 7) == L_BACK;   /* nothing on the sub screen: fixed color, never halved */
                c = color_math(c, s & 0x7FFF, minus, half && !cut && !plain);
            }
            main_[i] = (p & 0xFFFF0000) | c;
        }
    }
    if (blend) for (int i = 0; i < W; i++) {
        uint32_t a = main_[i] & 0x7FFF, b = ((sub_[i] >> 16) & 7) == L_BACK ? ppu.cg[0] : sub_[i] & 0x7FFF;
        main_[i] = (a & b) + (((a ^ b) & 0x7BDE) >> 1);
    }
    for (int i = 0; i < W; i++) {
        uint32_t c = main_[i];
        out[i] = shade[0][c & 31] | shade[1][(c >> 5) & 31] | shade[2][(c >> 10) & 31];
    }
}
