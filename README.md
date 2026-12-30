# VertSNES
A Super NES core for [RetroArch](https://www.retroarch.com) and [RetroPie](https://retropie.org.uk) that shows a **taller picture than the console could**: 256 x 344 instead of 256 x 224. It fills an upright 3:4 arcade screen, and you really see more of the world above and below.

It is made for games prepared for it. First one, in the works: [Final Fantasy II](https://github.com/michaeljdietz/vertsnes-final-fantasy-ii).

## What it does
- Plays ordinary Super NES games as they are, in the middle of the upright screen.
- Gives prepared games 120 more lines, a second 64 KB of picture memory for bigger maps, sprites anywhere in the tall picture, and time to fill all that without slowing the game down.
- Option **Picture**: *tall for every game* tries the tall picture with any game. Many show nonsense in the added part, some look surprisingly right.
- Option **Select + Up** switches between tall and original. Off unless you turn it on.
- Saved games and save states.

Not in it: games with an extra chip in the cartridge (Star Fox, Super Mario RPG, Super Mario Kart ...), PAL timing.

## How to use it
You don't have to build anything. Take the file for your system from [`releases`](releases):

| System | Folder |
|---|---|
| RetroPie on a Raspberry Pi 4 (32 bit) | [`retropie`](releases/retropie) |
| Windows (64 bit) | [`windows`](releases/windows) |
| Mac (Apple and Intel) | [`mac`](releases/mac) |
| Linux on a PC | [`linux-64bit`](releases/linux-64bit) |
| Linux on 64-bit ARM | [`linux-arm64`](releases/linux-arm64) |

**Windows, Mac, Linux:** in RetroArch choose *Load Core > Install or Restore a Core* and pick the file. Then *Load Content* and your game. If a Mac refuses the file because it was downloaded, run `xattr -d com.apple.quarantine vertsnes_libretro.dylib` once in the Terminal.

**RetroPie**
1. Copy `vertsnes_libretro.so` to `/opt/retropie/libretrocores/lr-vertsnes/`.
2. Add this line to `/opt/retropie/configs/snes/emulators.cfg`:
   ```
   lr-vertsnes = "/opt/retropie/emulators/retroarch/bin/retroarch -L /opt/retropie/libretrocores/lr-vertsnes/vertsnes_libretro.so --config /opt/retropie/configs/snes/retroarch.cfg %ROM%"
   ```
3. Start the game, press a button while it loads, and choose `lr-vertsnes` for it.

No games are included.

## Making a game tall
[docs/tall-games.md](docs/tall-games.md) describes the added registers.

## Building and testing
`make` for this computer, `./release.sh` for everything in `releases`. `make test` checks the tall picture and the sound chip.

The main processor passes the [65816](https://github.com/SingleStepTests/65816) test cases and the sound processor the [SPC700](https://github.com/SingleStepTests/spc700) ones (`tests/cpu_test.c`, `tests/spc_test.c`, 1,000 of each instruction). `tests/pictures.py` compares with the pictures of [PeterLemon's test programs](https://github.com/PeterLemon/SNES); those that still differ are moving pictures caught at another moment, and interlaced ones.

It is young: tested so far with Final Fantasy II and those programs. Everything was written for this core; the sound chip's interpolation table comes from [LakeSnes](https://github.com/angelo-wf/LakeSnes) (MIT).
