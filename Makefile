CC      ?= cc
CFLAGS  ?= -O3
CORE     = vertsnes_libretro.so
SRC      = src/libretro_core.c src/snes.c src/cpu.c src/ppu.c src/ext.c src/apu.c src/spc700.c src/dsp.c
FLAGS    = -std=gnu99 -Wall -Wextra -Iinclude -Isrc

$(CORE): $(SRC) $(wildcard src/*.h) Makefile
	$(CC) $(CFLAGS) $(FLAGS) -fPIC -shared -o $@ $(SRC)

test:
	$(CC) -O1 -Isrc tests/tall_test.c $(filter-out src/libretro_core.c,$(SRC)) -o tall_test && ./tall_test
	$(CC) -O1 -Isrc tests/dsp_test.c src/apu.c src/spc700.c src/dsp.c -lm -o dsp_test && ./dsp_test | tail -1
	rm -f tall_test dsp_test

clean:
	rm -f $(CORE) tall_test dsp_test
.PHONY: clean test
