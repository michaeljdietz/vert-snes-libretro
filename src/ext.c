#include <string.h>
#include "ext.h"
#include "bus.h"
#include "snes.h"

ext_t ext;
uint8_t ext_free_bank;
uint8_t ext_setting[4] = { 0xFF, 0xFF, 0xFF, 0xFF };

void ext_reset(void) {
    memset(&ext, 0, sizeof ext);
    ext.padtop = ext.padbot = TALL_PAD;
    bus.free_time = 0;
}

uint8_t ext_read(uint8_t reg) {
    if (!ext.open) return bus.open;
    switch (reg) {
    case X_CTRL:   return ext.ctrl;
    case X_PADTOP: return ext.padtop;
    case X_PADBOT: return ext.padbot;
    case X_VMBANK: return ext.vmbank;
    case X_LIFT:   return ext.lift;
    case X_KEY:    return X_VERSION;
    case X_SPEED:  return snes.memsel & 1;
    }
    if (reg >= X_SETTING && reg < X_SETTING + 4) return ext_setting[reg - X_SETTING];
    if (reg >= X_RAM) return ext.ram[reg - X_RAM];
    return bus.open;
}

void ext_write(uint8_t reg, uint8_t v) {
    if (reg == X_KEY) {
        if (ext.open && v == 0) ext_reset();
        else if (ext.key == 'V' && v == 'S') ext.open = 1;
        ext.key = v;
        return;
    }
    if (!ext.open) return;
    switch (reg) {
    case X_CTRL:   ext.ctrl = v; break;
    case X_PADTOP: ext.padtop = v > TALL_PAD_MAX ? TALL_PAD_MAX : v; break;
    case X_PADBOT: ext.padbot = v > TALL_PAD_MAX ? TALL_PAD_MAX : v; break;
    case X_FREE:   bus.free_time = v & 1; break;
    case X_VMBANK: ext.vmbank = v & 1; break;
    case X_OAMIDX: ext.oamidx = v & 127; break;
    case X_OAMY:   ext.oamy[ext.oamidx] = v; ext.oamidx = (ext.oamidx + 1) & 127; break;
    case X_BSIDX:  ext.bsidx = v & 15; break;
    case X_LIFT:   ext.lift = v > TALL_PAD_MAX ? TALL_PAD_MAX : v; break;
    case X_BSCROLL: {
        int n = ext.bsidx >> 2, k = ext.bsidx & 3;
        uint16_t *w = k < 2 ? &ext.bhofs[n] : &ext.bvofs[n];
        *w = (k & 1) ? (uint16_t)((*w & 0x00FF) | (v & 3) << 8) : (uint16_t)((*w & 0x0300) | v);
        ext.bsidx = (ext.bsidx + 1) & 15;
        break;
    }
    case X_CHARGE:     ext.charge_lo = v; break;
    case X_CHARGE + 1: ext.charge += ext.charge_lo | v << 8; break;
    case X_PRESET:     ext.preset[0] = (ext.preset[0] & 0xFF00) | v; break;
    case X_PRESET + 1: ext.preset[0] = (ext.preset[0] & 0x00FF) | v << 8; break;
    case X_PRESET + 2: ext.preset[1] = (ext.preset[1] & 0xFF00) | v; break;
    case X_PRESET + 3: ext.preset[1] = (ext.preset[1] & 0x00FF) | v << 8; break;
    case X_TAKE:       ext.charge += ext.preset[0]; break;
    case X_TAKE + 2:   ext.charge += ext.preset[1]; break;
    default:
        if (reg >= X_RAM) ext.ram[reg - X_RAM] = v;
        else if (reg >= X_BGBAND && reg < X_BGBAND + 4) ext.band[reg - X_BGBAND] = v;
        else if (reg >= X_BGBSC && reg < X_BGBSC + 4) ext.bsc[reg - X_BGBSC] = v;
    }
}
