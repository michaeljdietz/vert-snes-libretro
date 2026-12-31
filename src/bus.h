/* bus.h: how the main processor reaches memory. Fast path through 4 KB pages, everything else through snes.c */
#ifndef VS_BUS_H
#define VS_BUS_H
#include <stdint.h>

#ifdef VS_CPU_TEST            /* tests/cpu_test.c brings its own memory */
uint8_t bus_read(uint32_t addr);
void    bus_write(uint32_t addr, uint8_t v);
void    bus_idle(void);
#else

typedef struct {
    uint8_t *rd[4096];        /* page (address >> 12) for reading, or 0 */
    uint8_t *wr[4096];        /* the same for writing */
    uint8_t  speed[4096];     /* master clocks per access: 6 or 8 (12 only through the slow path) */
    uint32_t clock;           /* master clocks since the start of the frame */
    uint32_t free_time;       /* not 0: instructions cost no time, see ext.h */
    uint8_t  open;            /* last value on the data lines */
} bus_t;

extern bus_t bus;
uint8_t bus_read_slow(uint32_t addr);
void    bus_write_slow(uint32_t addr, uint8_t v);

static inline uint8_t bus_peek(uint32_t addr) {            /* no time, no side effects; 0 where not plain memory */
    uint8_t *m = bus.rd[(addr >> 12) & 0xFFF];
    return m ? m[addr & 0xFFF] : 0;
}
static inline uint8_t bus_read(uint32_t addr) {
    uint32_t page = (addr >> 12) & 0xFFF;
    uint8_t *m = bus.rd[page];
    if (!m) return bus_read_slow(addr & 0xFFFFFF);
    bus.clock += bus.speed[page];
    return bus.open = m[addr & 0xFFF];
}
static inline void bus_write(uint32_t addr, uint8_t v) {
    uint32_t page = (addr >> 12) & 0xFFF;
    uint8_t *m = bus.wr[page];
    if (!m) { bus_write_slow(addr & 0xFFFFFF, v); return; }
    bus.clock += bus.speed[page];
    m[addr & 0xFFF] = bus.open = v;
}
static inline void bus_idle(void) { bus.clock += 6; }
#endif
#endif
