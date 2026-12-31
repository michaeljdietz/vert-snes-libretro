# Making a game tall

The console draws 224 lines. This core can draw up to 120 more, split between above and below, on a 256 x 344 picture.

**Time stands still while added lines are drawn.** The game still gets 262 lines per frame, its interrupts come at the lines it expects, and its music and speed stay as they were. Everything keeps the console's coordinates: line 0 is the console's first line, added ones are -60 to -1 and 224 to 283. Scroll values, sprites and mode 7 centers don't change.

## Opening the registers
Write `V`, then `S` to `$21DF`. Before that the core is a plain Super NES, so a prepared game can ask: if `$21DF` then reads 1, the registers are there. Writing 0 closes them and forgets all settings. All are 8 bits wide and can be reached by DMA.

| Register | Name | Meaning |
|---|---|---|
| `$21C0` | control | bit 0: tall picture on. bit 1: HDMA on added lines. bit 2: sprites use their high Y bytes. bit 3: no limit of 32 sprites and 34 tiles per line |
| `$21C1` | added above | 0-120, 60 to start with. A picture lower than 344 is centered |
| `$21C2` | added below | the same |
| `$21C3` | free time | 1: from the next instruction on, code and DMA take no time, and picture memory can be written at any moment. 0: back to normal. Don't wait for the sound chip or a blank in it. Ends by itself after 400,000 instructions |
| `$21C4` | memory bank | 1: `$2116`-`$2119` and `$2139`-`$213A` reach the second 64 KB of picture memory |
| `$21C5` | sprite number | for the next one |
| `$21C6` | sprite Y, high byte | signed; the number then goes up by one |
| `$21C8`-`$21CB` | added lines of BG1-BG4 | bits 0-1: 0 the map goes round as on the console, 1 nothing, 2 the map in the second 64 KB. bit 2: use that map on all lines. bit 3: its tiles are in the second 64 KB too |
| `$21CC`-`$21CF` | second map of BG1-BG4 | place and size, like `$2107`-`$210A` |
| `$21D0`-`$21D1` | charge | low, then high: writing the high byte adds that many master clocks to the time used. For added code that must take exactly as long as the instructions it replaced |
| `$21DF` | key | see above; reads the version, 2 |

## Added code that takes no time
A game whose file ends with the 16 bytes `VERTSNES`, the number of its first added bank, then 7 zero bytes, runs every instruction fetched from that bank on (up to bank `$7D`, and its mirror from `$80`) in free time, the jump back into the game's own code included. Only the jump into it costs time. Together with the charge register, a patch can take exactly as long as the instructions it replaced, so the game keeps its timing to the master clock: same random numbers, same sound, same frames. Works from power-on, before the registers are opened.

## Good to know
- **Maps.** A layer 256 lines high repeats in the tall picture. Put a copy 512 lines high into the second 64 KB and keep it up to date with free time.
- **Sprites.** The console has 8 bits of Y, not enough for 344 lines. With bit 2 off, added lines show only the rest of sprites that are partly in the console's picture, so parked ones (Y = 224 or 240) stay hidden. With bit 2 on, every sprite counts with its high byte: for a sprite above the picture write `$FF`, and park unused ones with `$7F`.
- **HDMA.** With bit 1 off, added lines look like their neighbour, the console's first or last line. With bit 1 on, the table begins at the top of the tall picture and has to be longer by the added lines.
- **Raster interrupts** don't come on added lines. Use HDMA there.
