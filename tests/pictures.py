"""Runs the hardware test programs of github.com/PeterLemon/SNES and compares with the pictures that come with them.
    python3 tests/pictures.py CORE FOLDER [OUTPUT-FOLDER]"""
import sys, os, glob, numpy as np
from PIL import Image
from host import Host, H
core, folder, out = sys.argv[1], sys.argv[2], (sys.argv[3:] + [None])[0]
good = bad = 0
for rom in sorted(glob.glob(folder + '/**/*.sfc', recursive=True)):
    ref = rom[:-4] + '.png'
    if not os.path.exists(ref): continue
    want = np.asarray(Image.open(ref).convert('RGB')).astype(int)
    if os.fork() == 0:
        h = Host(core, rom)
        best = 1.0
        for t in range(14):
            h.run(30)
            got = h.rgb()[(H - 224) // 2:(H + 224) // 2].astype(int)
            w = want
            if w.shape[1] == 512: w = (w[:, ::2] + w[:, 1::2]) // 2
            if w.shape[0] >= 448: w = w[:448:2]
            if w.shape[0] == 239: w = w[7:231]
            if w.shape != got.shape: break
            d = (abs(got - w) > 16).any(-1).mean()
            if d < best: best = d; pic = got
            if d == 0: break
        name = os.path.relpath(rom, folder)[:-4]
        if best > 0.002:
            print(f'{best:7.2%}  {name}  {want.shape[1]}x{want.shape[0]}')
            if out and best < 1: Image.fromarray(np.vstack([w, pic]).astype(np.uint8)).save(f'{out}/{name.replace("/", "_")}.png')
        os._exit(0 if best <= 0.002 else 1)
    ok = os.waitstatus_to_exitcode(os.wait()[1]) == 0
    good += ok; bad += not ok
print(good, 'match,', bad, 'differ')
