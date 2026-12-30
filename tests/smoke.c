/* smoke CORE: loads a finished build the way RetroArch does and runs a tiny program made here, so no game is needed.
 * Every build has to print the same numbers */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "libretro.h"
#ifdef _WIN32
#include <windows.h>
#define OPEN(p) (void *)LoadLibraryA(p)
#define SYM(h, n) (void *)GetProcAddress((HMODULE)(h), n)
#else
#include <dlfcn.h>
#define OPEN(p) dlopen(p, RTLD_NOW)
#define SYM(h, n) dlsym(h, n)
#endif

static const uint8_t code[] = {
    0x78, 0x18, 0xFB, 0xE2, 0x30, 0xA9, 0x0F, 0x8D, 0x00, 0x21,           /* native mode, picture on */
    0x2C, 0x12, 0x42, 0x30, 0xFB, 0x2C, 0x12, 0x42, 0x10, 0xFB,           /* wait for the next vertical blank */
    0xE8, 0x9C, 0x21, 0x21, 0x8E, 0x22, 0x21, 0x8E, 0x22, 0x21, 0x80, 0xEA }; /* background color = counter, again */

static uint64_t hash = 14695981039346656037ull;
static unsigned long samples;
static bool env(unsigned c, void *d) { (void)d; return c == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT; }
static void vid(const void *d, unsigned w, unsigned h, size_t pitch) {
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++)
        hash = (hash ^ ((const uint32_t *)d)[y * (pitch / 4) + x]) * 1099511628211ull;
}
static void one(int16_t l, int16_t r) { (void)l; (void)r; samples++; }
static size_t many(const int16_t *d, size_t n) { (void)d; samples += n; return n; }
static void poll(void) {}
static int16_t in(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }

#define GET(n) __typeof__(n) *p_##n = (__typeof__(n) *)SYM(h, #n); if (!p_##n) { printf(#n " is missing\n"); return 1; }
int main(int argc, char **argv) {
    static uint8_t rom[0x8000];
    void *h = argc > 1 ? OPEN(argv[1]) : 0;
    if (!h) { printf("could not load the core\n"); return 1; }
    GET(retro_set_environment) GET(retro_set_video_refresh) GET(retro_set_audio_sample) GET(retro_set_audio_sample_batch)
    GET(retro_set_input_poll) GET(retro_set_input_state) GET(retro_init) GET(retro_load_game) GET(retro_run) GET(retro_get_system_info)
    memcpy(rom, code, sizeof code);
    memset(rom + 0x7FC0, ' ', 21); rom[0x7FD5] = 0x20; rom[0x7FD7] = 5; rom[0x7FDC] = rom[0x7FDD] = 0xFF; rom[0x7FFD] = 0x80;
    struct retro_system_info si;
    struct retro_game_info g = { "smoke.sfc", rom, sizeof rom, 0 };
    p_retro_get_system_info(&si);
    p_retro_set_environment(env); p_retro_set_video_refresh(vid); p_retro_set_audio_sample(one); p_retro_set_audio_sample_batch(many);
    p_retro_set_input_poll(poll); p_retro_set_input_state(in); p_retro_init();
    if (!p_retro_load_game(&g)) { printf("the test program did not load\n"); return 1; }
    for (int i = 0; i < 300; i++) p_retro_run();
    printf("%s %s: picture %016llx, %lu sound samples\n", si.library_name, si.library_version, (unsigned long long)hash, samples);
    return 0;
}
