CC      ?= cc
CFLAGS  ?= -O3
CORE     = vertsnes_libretro.so
SRC      = src/libretro_core.c src/snes.c src/cpu.c src/ppu.c src/ext.c src/apu.c src/spc700.c src/dsp.c
FLAGS    = -std=gnu99 -Wall -Wextra -Iinclude -Isrc

$(CORE): $(SRC) $(wildcard src/*.h) Makefile
	$(CC) $(CFLAGS) $(FLAGS) -fPIC -shared -o $@ $(SRC)

clean:
	rm -f $(CORE)
.PHONY: clean
