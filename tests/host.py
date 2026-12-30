"""Runs the core without RetroArch: press buttons, look at memory, save pictures.
    h = Host('vertsnes_libretro.so', 'game.sfc'); h.run(300); h.run(10, 'start'); h.shot('title.png')"""
import ctypes as C, numpy as np
from PIL import Image

NAMES = 'b y select start up down left right a x l r'.split()
W, H = 256, 344
ENV = C.CFUNCTYPE(C.c_bool, C.c_uint, C.c_void_p)
VID = C.CFUNCTYPE(None, C.c_void_p, C.c_uint, C.c_uint, C.c_size_t)
AUD = C.CFUNCTYPE(C.c_size_t, C.c_void_p, C.c_size_t)
POLL = C.CFUNCTYPE(None)
INP = C.CFUNCTYPE(C.c_int16, C.c_uint, C.c_uint, C.c_uint, C.c_uint)
class Var(C.Structure): _fields_ = [('key', C.c_char_p), ('value', C.c_char_p)]
class Info(C.Structure): _fields_ = [('path', C.c_char_p), ('data', C.c_char_p), ('size', C.c_size_t), ('meta', C.c_char_p)]

class Host:
    def __init__(self, core, rom, options=None):
        self.c = C.CDLL(core, mode=C.RTLD_LOCAL)
        self.opt = {k.encode(): v.encode() for k, v in (options or {}).items()}
        self.dirty, self.held, self.pic, self.sound, self.frame = True, 0, None, [], 0
        self.keep_sound = False
        self.cb = ENV(self._env), VID(self._vid), AUD(self._aud), POLL(lambda: None), INP(self._inp)
        for n, f in zip(('environment', 'video_refresh', 'audio_sample_batch', 'input_poll', 'input_state'), self.cb):
            getattr(self.c, 'retro_set_' + n)(f)
        self.c.retro_init()
        self.rom = open(rom, 'rb').read() if isinstance(rom, str) else rom
        self.c.retro_load_game.restype = C.c_bool
        if not self.c.retro_load_game(C.byref(Info(b'', self.rom, len(self.rom), None))): raise SystemExit('game refused')
        self.c.retro_get_memory_data.restype = C.c_void_p
        self.c.retro_get_memory_size.restype = self.c.retro_serialize_size.restype = C.c_size_t
        self.wram, self.vram, self.sram = self._mem(2), self._mem(3), self._mem(0)

    def _mem(self, i):
        n = self.c.retro_get_memory_size(i)
        return np.ctypeslib.as_array(C.cast(self.c.retro_get_memory_data(i), C.POINTER(C.c_uint8)), (n,)) if n else None
    def _env(self, cmd, data):
        if cmd == 15:
            v = C.cast(data, C.POINTER(Var)).contents
            v.value = self.opt.get(v.key)
            return v.value is not None
        if cmd == 17:
            C.cast(data, C.POINTER(C.c_bool))[0] = self.dirty; self.dirty = False
            return True
        return cmd == 10
    def set(self, key, value): self.opt[key.encode()] = value.encode(); self.dirty = True
    def _vid(self, p, w, h, pitch): self.pic = np.ctypeslib.as_array(C.cast(p, C.POINTER(C.c_uint32)), (h, pitch // 4))[:, :w].copy()
    def _aud(self, p, n):
        if self.keep_sound: self.sound.append(np.ctypeslib.as_array(C.cast(p, C.POINTER(C.c_int16)), (n * 2,)).copy())
        return n
    def _inp(self, port, dev, idx, i): return (self.held >> i) & 1 if port == 0 else 0

    def run(self, frames=1, keys=''):
        self.held = sum(1 << NAMES.index(k) for k in keys.split())
        for _ in range(frames): self.c.retro_run(); self.frame += 1
        self.held = 0
    def press(self, keys, wait=20, hold=4): self.run(hold, keys); self.run(wait)
    def rgb(self): return np.stack([(self.pic >> s) & 255 for s in (16, 8, 0)], -1).astype(np.uint8)
    def shot(self, path=None):
        im = Image.fromarray(self.rgb())
        if path: im.save(path)
        return im
    def save(self): b = C.create_string_buffer(self.c.retro_serialize_size()); self.c.retro_serialize(b, len(b)); return b.raw
    def load(self, b): self.c.retro_unserialize.restype = C.c_bool; return self.c.retro_unserialize(b, len(b))
    def global_(self, name, size): return np.ctypeslib.as_array((C.c_uint8 * size).in_dll(self.c, name))
