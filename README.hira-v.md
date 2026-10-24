# QuickNES on Hira-V

`QuickNES.app`: a Nintendo Entertainment System in a window. Blargg's Nes_Emu
core as libretro maintains it, with a Hira-V frontend.

```
QuickNES GAME.nes          (the terminal: a word that is a program runs it)
launch QuickNES GAME.nes
QuickNES                   (no ROM: default-rom, normally the last one played)
```

A ROM argument may be a path; a relative one is made absolute by the shell
against its current folder, since a program has no current folder of its own.
It may also be a bare name (`smb`, `smb.nes`), looked up in the settings' `rom`
folders.

## Where it came from

| | |
|---|---|
| Upstream | <https://github.com/libretro/QuickNES_Core> |
| Commit | `26bb785c9deddb66a17717b21bb4e328f03ade32` (2026-07-06) |
| Taken | `nes_emu/` (all of it but `tools/`), `LICENSE` |
| License | The repository is GPL-2.0 (`LICENSE`); blargg's files carry LGPL-2.1+ headers. The app links them statically, so `QuickNES.app` as a whole is GPLv2. |

`libretro/` (the frontend this replaces) and the libretro-common headers are not
taken.

### Local changes to `nes_emu/`

Each one is marked `Hira-V:` in the source.

1. **`Nes_Cart.cpp`, the iNES header.** The "defaced header" heuristic (any
   non-zero byte in 12–15 clears the upper mapper nibble, for old dumps tagged
   "DiskDude!") is applied only to iNES 1.0 headers. In an NES 2.0 header
   bytes 8–15 are real fields. Byte 15 is the default expansion device, the
   Zapper for *Super Mario Bros./Duck Hunt*, so mapper 66 became mapper 2 and
   the game drew Duck Hunt's tiles over Mario's levels.

Nothing else in the core is changed. It needs no floating point: libretro
already bakes the Blip_Buffer kernels (`blip_kernels.h`, 48 kHz included) and
the YM2413 tables.

## The files

| File | What |
|---|---|
| `quicknes.cpp` | The app: window, palette, pad, sound, pacing, settings, battery RAM. |
| `hirav/frame_clock.hpp` | Exactly 800 samples a frame (below). Shared with the host reference. |
| `hirav/compat.cpp` | The C library bits the core calls that libu does not have (`strlen`, `strchr`, `toupper`, a silent `fprintf`). 64-bit division is `user/div64.cpp`, as every program's. |
| `host/qnhost.cpp` | The same core on the host, set up as the app sets it up: the reference `emu/tests/quicknes.sh` holds the app to. |
| `roms/` | Your ROMs for testing. Ignored by git; never commit them. |

Built by `software/Makefile` (QUICKNES): the core into
`QuickNES/obj/libquicknes.a`, compiled against newlib's headers but with no
newlib linked. The app is a dynamic program (the core has vtables), and the
bundle is `user/QuickNES.app` / `user/zar/QuickNES.app`. Its base settings
are `software/disk/config/QuickNES/app.base.cfg`.

## How it runs

**The picture.** The core renders 256×240, one byte a pixel, each byte an index
into that frame's palette (NES colour codes 0–511: 64 colours × 8 emphasis
modes). The window is `WM_INDEXED8` with three buffers, so the GPU does the
colour lookup. Its palette is live for all three buffers, so an entry used by a
picture on screen or queued never changes. It is laid out as:

- entries 0–191: three regions of 64 colours, each one frame's exact palette,
  emphasis included;
- entries 192–255: the 64 NES colours without emphasis, fixed.

Almost every frame uses one palette block, pixel values 0–63; none in a minute
of play of SMB 1–3 used more. Such a frame reuses the region already holding
its colours (no palette write while a game's palette is still), or takes one
that no queued or on-screen picture uses. At most two are in use, so one is
always free. Its pixels are then copied with the region's start added, four
pixels per 32-bit add (63 + 128 cannot carry into the next byte). A frame whose
palette changes mid-frame has several blocks and is translated pixel by pixel
into the fixed colours. That is exact unless it also uses emphasis; the close
report counts such frames.

**The window** opens at 256×240, pixel for pixel, where it was last
(`state.cfg`'s `main.x`/`main.y`, fitted to the screen). The window manager lets
any window be resized; this one keeps the picture 1:1, centred on black in a
bigger window and showing its middle in a smaller one. Scaling (2×, 3×, 4×) is
planned for later.

**Sixty frames a second, exactly.** The display runs at 60.000 Hz, and the
audio service takes exactly 800 samples (48 kHz) per display frame, since the
DAC is slaved to the display. The NES makes 60.0988 frames a second. The app
runs one NES frame per display frame, so games run 0.16% slow, which nobody
notices. For that to hold for good, the sound must come out at exactly 800
samples per frame, and no fixed rate gives that:

- a frame is 29780.5 CPU cycles with rendering on and 29780.667 with it off;
- Blip_Buffer's rate factor is 16-bit fixed point, so the nearest factors give
  799.77 and 800.24 samples per frame.

`FrameClock` steers between those two factors each frame on a running balance,
which stays within a sample of zero. The pitch moves by 0.057% (a cent).

**Paced by the window manager**, as the Media Player's video is. The window asks
for `WM_EV_FRAME`, once per display frame; its `x` is the window manager's
frame counter, so a coalesced event still counts every frame. Each frame due is
one NES frame. Its picture goes into a buffer the window manager has handed
back (`WM_EV_SHOWN`). The sound ring starts 3 frames ahead (silence) and stays
there. Its level is only a guard (a frame more under 1 frame, one fewer over
5), reported on closing; it should never act.

Two pacing designs that **do not** work, both measured:
- **Emulating whenever the ring runs low.** The pictures then follow the audio
  service's passes; a pass that takes two frames at once gives two pictures in
  one display frame and none in the next.
- **Waking on the audio pass.** The window manager has not yet said what went on
  screen that frame, so three buffers look one short: every fourth picture was
  dropped and one shown twice.

**Keys** (player 1, by key position, so any layout works): arrows = D-pad,
X = A, Z = B, Enter = Start, Right Shift or Space = Select, P or Pause = pause,
F1 = reset. A press and its release between two frames still counts for one
frame. Left+right or up+down are dropped while both are held. Losing focus lets
go of every button.

## Settings: `/sd/config/QuickNES/app.cfg` over `app.base.cfg`

```
rom = /sd/roms/nes/      where a bare ROM name is looked for; one line a folder, in order
rom = /net/roms/nes/
saves = /sd/saves/       where battery RAM goes, GAME.sav (made if missing); unset: beside the ROM
default-rom = LAST       no ROM given: LAST (state.cfg's `last`), or a ROM path or name
```

With no `rom` line in either file (a card the base has not reached yet),
`/sd/roms/nes/` then `/net/roms/nes/` are used.

## Tests

`emu/tests/quicknes.sh` checks:
- its own generated cartridge (`emu/tests/qn_rom.py`): exact pitch, pad → octave,
  battery save and reload, `default-rom = LAST`, and the terminal's relative path;
- every ROM in `roms/`: every LCD frame against the host reference, and the DAC
  against the host's samples.

In the emulator the app is pixel-exact and sample-exact (to the mixer's 1-LSB
rounding) against the host, and shows every NES frame exactly once.

## Not yet

- **Andes DSP: measured, and not worth it.** Profiled with `rv32emu --profile`
  and `emu/tools/emu-profile` (SMB gameplay), the app's instructions go to the
  6502 interpreter (branchy, no SIMD), the PPU's tile loop (already four pixels
  per word) and the copy. P-ext has no gather for the old per-pixel palette
  lookup, so the region palette above replaced it instead: the copy is 3.8×
  cheaper and the app a third cheaper, from 5.6% to 3.8% of the 800 MHz A25 in
  instructions. The one P-ext fit, saturating the sound samples (`sclip32`),
  would save about 1%. libu's `memset`/`memcpy` are now word at a time
  (`software/include/memword.hpp`, shared with the kernel): `memset` 8.9× fewer
  instructions here, the app 3.64%. Left: the ILM for the interpreter loop, if
  the board shows fetch stalls.
- The board itself: speed, and the pacing against real window-manager timing.
- Player 2, save states, and scaling (2×, 3×, 4×; for now the picture is always 1:1).
- Accuracy is QuickNES's: blargg's `apu_test` fails test 4 (frame IRQ timing).
