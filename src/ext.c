#include <string.h>
#include "ext.h"
#include "bus.h"

ext_t ext;
uint8_t ext_free_bank;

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
    case X_KEY:    return X_VERSION;
    }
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
    case X_CHARGE:     ext.charge_lo = v; break;
    case X_CHARGE + 1: ext.charge += ext.charge_lo | v << 8; break;
    default:
        if (reg >= X_BGBAND && reg < X_BGBAND + 4) ext.band[reg - X_BGBAND] = v;
        else if (reg >= X_BGBSC && reg < X_BGBSC + 4) ext.bsc[reg - X_BGBSC] = v;
    }
}
