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
| `$21C8`-`$21CB` | added lines of BG1-BG4 | bits 0-1: 0 the map goes round as on the console, 1 nothing, 2 the map in the second 64 KB. bit 2: use that map on all lines. bit 3: its tiles are in the second 64 KB too. bit 4: on the added lines, scroll by the band scroll (`$21C7`, `$21DB`) instead of `$210D`-`$2114`. bit 5: this layer is the HUD that `$21BF` lifts |
| `$21BF` | lift | lines of a HUD moved to the top of the tall picture (0 off, up to 120). See "A HUD at the top". Just below the block: a 16-bit `STA` to the take registers also writes `$21DB` and `$21DD` |
| `$21C7` | band scroll number | for `$21DB`: 4 per background, BG1 first: HOFS low, high, VOFS low, high |
| `$21DB` | band scroll | the byte; the number then goes up by one. For a layer whose setup the game changes partway down the screen (a HUD at the top on the same layer): the lines above see the setup of line 0, and this gives them the scroll of the rest |
| `$21CC`-`$21CF` | second map of BG1-BG4 | place and size, like `$2107`-`$210A` |
| `$21D0`-`$21D1` | charge | low, then high: writing the high byte adds that many master clocks to the time used. For added code that must take exactly as long as the instructions it replaced |
| `$21D2`-`$21D5` | settings | read only: the core options "Setting 1" to "Setting 4 for the game", 0-15, or `$FF` where the player left the default. RetroPie and RetroArch keep them per game |
| `$21D6`-`$21D9` | presets | two amounts of master clocks, each low then high, for the take registers |
| `$21DA`, `$21DC` | take | writing anything adds the first (`$21DA`) or second (`$21DC`) preset amount. `STA` changes no register and no flag, so added code can charge with everything exactly as the game left it |
| `$21E0`-`$21FF` | patch memory | 32 bytes for added code, kept in save states. Reach them with long addresses (`$0021E0`), which work whatever the data bank is |
| `$21DE` | ROM speed | read only: 1 while banks `$80`-`$FF` run fast (the game's `$420D` bit 0). A game may switch it now and then; added code that charges back the time of replaced instructions in those banks reads it to charge the right amount |
| `$21DF` | key | see above; reads the version, 2 |

## Added code that takes no time
A game whose file ends with the 16 bytes `VERTSNES`, the number of its first added bank, then 7 zero bytes, runs every instruction fetched from that bank on (up to bank `$7D`, and its mirror from `$80`) in free time: the `JML` into it, the added code and the jump back all take no time. The added code then gives back, with the charge or take registers, exactly the time of the game's own instructions it replaced, one charge for each, so the game keeps its timing to the master clock: same random numbers, same sound, same frames. Works from power-on, before the registers are opened.

**Added-bank memory.** In such a game, `$6000`-`$7FFF` of every added bank (and its mirror from `$80`) is 8 KB of memory for the added code, the same 8 KB in each bank, cleared at power-on and reset and kept in save states. The game's own banks don't have it, so the game can neither see nor change it: use it for everything the added code keeps, instead of work RAM that merely looks unused. (Super Star Wars showed why: `$7FFC00`-`$7FFFFF` stayed untouched for minutes of play, then the game unpacked sprite tiles up to `$7FFE16` and DMAed them from there.) Reach it with long addresses, e.g. `$A06000` when the first added bank is `$20`, or `$C06000` when it is `$40` (a game of 2 MB: its added banks are outside the system banks, and the memory is there too). Tests and tools can read it as libretro memory id `0x102`.

Interrupts wait while added code runs, except right after a charge: an NMI or IRQ that became due during that time comes there, just as it would have come after the replaced instruction that took that time. Charge with a take register, after putting the game's registers and flags back as they were, and the interrupt also sees what it would have seen. Added code should also leave the game's stack alone and put back every flag the next game instruction doesn't set itself (carry and overflow, after an `LDA`): the game may use them later.

## Good to know
- **Maps.** A layer 256 lines high repeats in the tall picture. Put a copy 512 lines high into the second 64 KB and keep it up to date with free time.
- **Sprites.** The console has 8 bits of Y, not enough for 344 lines. With bit 2 off, added lines show only the rest of sprites that are partly in the console's picture, so parked ones (Y = 224 or 240) stay hidden. With bit 2 on, every sprite counts with its high byte: for a sprite above the picture write `$FF`, and park unused ones with `$7F`. The limits of 32 sprites and 34 tiles are per line, so a sprite that bit 2 puts wholly in added lines never counts toward a console line's limit or changes which sprites a console line shows.
- **HDMA.** With bit 1 off, added lines look like their neighbour, the console's first or last line. With bit 1 on, the table begins at the top of the tall picture and has to be longer by the added lines.
- **Raster interrupts** don't come on added lines. Use HDMA there.

## A HUD at the top
A game whose HUD sits on the console's first lines (a layer of its own above a raster split, or a layer that shows
only text there) can move it to the top of the tall picture. Mark the HUD's layer with bit 5 of its `$21C8`-`$21CB`
and write the HUD's height in lines to `$21BF`:
- the top lines of the picture show the console's lines 0 to height - 1 of the marked layers, each drawn together with
  the console line it shows, with that line's setup (so colors or scroll that HDMA changes line by line stay right);
  the other layers there are drawn as on any added line;
- on the console's own first lines the marked layers are drawn as on the added lines: their band mode and band scroll
  (blank, or a play layer from a second map), so the level shows where the HUD was;
- it needs at least that many added lines above, and applies only to the tall picture (the console's 224 lines look
  as on the console); `$21BF` is taken at the first line for the whole frame.
Sprites of the HUD move with the high Y bytes of bit 2: Y minus the added lines above, high byte `$FF`.

