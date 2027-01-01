#include <stdlib.h>
/* libretro_core.c: what RetroArch talks to */
#include <string.h>
#include "libretro.h"
#include "snes.h"
#include "ext.h"
#include "ppu.h"
#include "apu.h"

#define VERSION     "0.1.0"
#define SAMPLE_RATE 32040.0                 /* what real consoles measure, a little over the nominal 32000 */
#define FPS         (21477272.0 / 357366.0)

static retro_environment_t        env;
static retro_video_refresh_t      video;
static retro_audio_sample_batch_t audio;
static retro_input_poll_t         poll;
static retro_input_state_t        input;
static int  flip_allowed, flipped, flip_held, view_option;

static const struct retro_variable options[] = {
    { "vertsnes_view", "Picture; tall when the game is made for it|tall for every game|original" },
    { "vertsnes_view_flip", "Select + Up switches between tall and original; disabled|enabled" },
    { "vertsnes_setting_1", "Setting 1 for the game (see the game's guide); default|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15" },
    { "vertsnes_setting_2", "Setting 2 for the game; default|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15" },
    { "vertsnes_setting_3", "Setting 3 for the game; default|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15" },
    { "vertsnes_setting_4", "Setting 4 for the game; default|0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15" },
    { 0, 0 }
};

static const char *option(const char *key) {
    struct retro_variable v = { key, 0 };
    return env && env(RETRO_ENVIRONMENT_GET_VARIABLE, &v) && v.value ? v.value : "";
}

static void read_options(void) {
    const char *v = option("vertsnes_view");
    view_option = !strcmp(v, "original") ? VIEW_ORIGINAL : !strcmp(v, "tall for every game") ? VIEW_TALL : VIEW_AUTO;
    flip_allowed = !strcmp(option("vertsnes_view_flip"), "enabled");
    for (int i = 0; i < 4; i++) {
        char key[] = "vertsnes_setting_0"; key[17] = (char)('1' + i);
        const char *s = option(key);
        ext_setting[i] = *s >= '0' && *s <= '9' ? (uint8_t)atoi(s) : 0xFF;
    }
    if (!flip_allowed) flipped = 0;
}

void retro_set_environment(retro_environment_t cb) { env = cb; env(RETRO_ENVIRONMENT_SET_VARIABLES, (void *)options); }
void retro_set_video_refresh(retro_video_refresh_t cb) { video = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void)cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { poll = cb; }
void retro_set_input_state(retro_input_state_t cb) { input = cb; }
void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port; (void)device; }
unsigned retro_api_version(void) { return RETRO_API_VERSION; }
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
void retro_init(void) {}
void retro_deinit(void) {}

void retro_get_system_info(struct retro_system_info *info) {
    memset(info, 0, sizeof *info);
    info->library_name = "VertSNES";
    info->library_version = VERSION;
    info->valid_extensions = "sfc|smc";
}

void retro_get_system_av_info(struct retro_system_av_info *info) {
    memset(info, 0, sizeof *info);
    info->geometry.base_width = info->geometry.max_width = 256;
    info->geometry.base_height = info->geometry.max_height = TALL_H;
    info->geometry.aspect_ratio = 256.0f / TALL_H;
    info->timing.fps = FPS;
    info->timing.sample_rate = SAMPLE_RATE;
}

static uint16_t read_pad(int port) {        /* BYsS UDLR AXlr, as the console sends it */
    static const uint8_t id[12] = {
        RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_Y, RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_START,
        RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT,
        RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_X, RETRO_DEVICE_ID_JOYPAD_L, RETRO_DEVICE_ID_JOYPAD_R
    };
    uint16_t v = 0;
    for (int i = 0; i < 12; i++) if (input(port, RETRO_DEVICE_JOYPAD, 0, id[i])) v |= 0x8000 >> i;
    return v;
}

void retro_run(void) {
    bool changed = false;
    if (env(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed) && changed) read_options();
    poll();
    for (int i = 0; i < 2; i++) snes.pad[i] = read_pad(i);
    int chord = (snes.pad[0] & 0x2800) == 0x2800;
    if (flip_allowed && chord && !flip_held) flipped ^= 1;
    flip_held = chord;
    snes_view = !flipped ? view_option : view_option == VIEW_ORIGINAL ? VIEW_TALL : VIEW_ORIGINAL;

    snes_frame();
    video(snes_picture, 256, TALL_H, 256 * sizeof(uint32_t));
    static int16_t sound[2 * 1024];
    int n;
    while ((n = apu_samples(sound, 1024)) > 0) audio(sound, n);
}

bool retro_load_game(const struct retro_game_info *game) {
    enum retro_pixel_format f = RETRO_PIXEL_FORMAT_XRGB8888;
    if (!game || !game->data || !env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &f)) return false;
    if (!snes_load(game->data, game->size)) {
        struct retro_message m = { snes_error(), 300 };
        env(RETRO_ENVIRONMENT_SET_MESSAGE, &m);
        return false;
    }
    flipped = 0;
    read_options();
    return true;
}
bool retro_load_game_special(unsigned t, const struct retro_game_info *g, size_t n) { (void)t; (void)g; (void)n; return false; }
void retro_unload_game(void) { snes_unload(); }
void retro_reset(void) { snes_reset(); }

#define MEMORY_ADDED_BANK 0x102u   /* the added banks' 8 KB of memory ($6000-$7FFF), for tests and tools */
void *retro_get_memory_data(unsigned id) {
    return id == RETRO_MEMORY_SAVE_RAM ? (void *)snes.sram : id == RETRO_MEMORY_SYSTEM_RAM ? (void *)snes.wram
         : id == RETRO_MEMORY_VIDEO_RAM ? (void *)ppu.vram : id == MEMORY_ADDED_BANK ? (void *)snes.pram : 0;
}
size_t retro_get_memory_size(unsigned id) {
    return id == RETRO_MEMORY_SAVE_RAM ? snes_sram_size() : id == RETRO_MEMORY_SYSTEM_RAM ? sizeof snes.wram
         : id == RETRO_MEMORY_VIDEO_RAM ? 0x10000 : id == MEMORY_ADDED_BANK ? sizeof snes.pram : 0;
}

size_t retro_serialize_size(void) { return snes_state_size(); }
bool retro_serialize(void *to, size_t size) { if (size < snes_state_size()) return false; snes_state_save(to); return true; }
bool retro_unserialize(const void *from, size_t size) { return snes_state_load(from, size); }
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned i, bool on, const char *code) { (void)i; (void)on; (void)code; }
