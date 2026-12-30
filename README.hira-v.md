# QuickNES on Hira-V

`QuickNES.app`: a Nintendo Entertainment System in a window. Blargg's Nes_Emu
core as libretro maintains it, with a Hira-V frontend.

```
QuickNES GAME.nes          (the terminal: a word that is a program runs it)
launch QuickNES GAME.nes
QuickNES                   (no ROM: default-rom, normally the last one played)
QuickNES --size=3:1 GAME.nes   (opens at that size: --size=WxH, --size=I:O, --size=auto)
```

A ROM argument may be a path; a relative one is made absolute by the shell
against its current folder, since a program has no current folder of its own.
It may also be a bare name (`smb`, `smb.nes`), looked up in the settings' `rom`
folders.

## Status

Built for every machine (`DYN_APPS` in `software/Makefile`), and tested working on the Tang and the Blackhole
(2026-10-26):
- **the Tang** (A25, RV32): in the emulator, pixel-exact and sample-exact against the host
  reference (below). Run on the board (2026-10-23, beside Navigator, `1d4ac01`); its speed
  there is not measured.
- **the Blackhole** (X280, RV64): Super Mario Bros. played at 60 fps with its music
  (2026-10-23, `hw_platform/blackhole/docs/Porting.md` §14). The core reads unaligned fields,
  which the X280 traps; the kernel emulates those accesses (`software/system/arch/misaligned.hpp`).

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
| `hirav/compat.cpp` | The C library bits the core calls that libu does not have (`strlen`, `strchr`, `toupper`, a silent `fprintf`). 64-bit division is libu's `software/lib/libu/div64.cpp`, as every program's. |
| `host/qnhost.cpp` | The same core on the host, set up as the app sets it up: the reference `emu/tests/quicknes.sh` holds the app to. |
| `roms/` | Your ROMs for `emu/tests/quicknes.sh` (make it yourself). Ignored by git; never commit them. |

Built by `software/Makefile` (QUICKNES): the core into
`software/build_out/<config>/ports/QuickNES/libquicknes.a`, compiled against
newlib's headers but with no newlib linked. The app is a dynamic program (the
core has vtables). The bundle's skeleton is `QuickNES.app/` here; the built
bundle is `build_out/<config>/ports/QuickNES/QuickNES.app`, and its zar form
`build_out/<config>/apps/packed/QuickNES.app`. Its base settings are
`software/disk/config/QuickNES/app.base.cfg`.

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

**The window** opens where it was last, at the size it last had (`state.cfg`'s `main.x`/`main.y`
and `main.w`/`main.h`, fitted to the screen); `--size=WxH`, `--size=I:O` or `--size=auto` (the
biggest whole size that fits, 2× at most -- also the first time) instead
(`software/apps/common/picture.hpp`, shared by the emulator ports). The canvas stays 256×240. The picture is a canvas view (a 256×240
texture drawn at the view's size, box-filtered): as the window is dragged it is
fitted inside it, centred, its proportions kept, with black bars (the window's
filler) on two sides; let go, the window shrinks round the picture exactly, its
frame moved so the picture stays where it is. Ctrl+F11 / Ctrl+F12 step to the
next whole size down / up (¼, ½, 1, 2, 3, 4 times, as the screen holds it): at
those the GPU draws it with RENDER alone.

**Sixty frames a second, exactly.** The display runs at 60.000 Hz, and the
Audio Service takes exactly 800 samples (48 kHz) per display frame, since the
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
5), reported on closing; it should never act. (Two other pacing designs were
measured and do not work: [History](#history).)

**Controls** (players 1 and 2): each NES button bound to a game controller's control and/or a
key, by key position, so any layout works. They're kept in `controls.cfg` in the app's config
folder (`/local/disks/sys/config/QuickNES/`, as SYS_DIR names it: Hira-V's docs/Directories.md)
and edited in the system's controls dialog, which **Ctrl+F2** opens (`PadMap.app`;
[docs/Gamepads.md](../../../docs/Gamepads.md) "Game controls"). The game keeps running while it's
open, and reads the file again within a second of the dialog closing. The first run writes
player 1's keys as they always were: arrows = D-pad, X = A, Z = B, Enter = Start, Right Shift =
Select. QuickNES's own keys: P or Pause = pause, F1 = reset, Ctrl+F2 = the controls. A press and its
release between two frames still counts for one frame. Left+right or up+down are dropped while
both are held. Losing focus lets go of every button.

## Settings: `/local/disks/sys/config/QuickNES/app.cfg` over `app.base.cfg`

```
rom = /local/disks/sys/data/assets/nes/   where a bare ROM name is looked for; one line a folder, in order
saves = /local/disks/sys/data/saves/nes/  where battery RAM goes, GAME.sav (made if missing)
default-rom = LAST                        no ROM given: LAST (state.cfg's `last`), or a ROM path or name
```

The base sets only `default-rom`: the folders come from the system's directory call
(`SYS_DIR`, Hira-V's docs/Directories.md), so `dirs.cfg` decides them, not this app. With no
`rom` line, a bare name is looked for in `assets/nes/` in each data folder, in the call's
order: `/net/data/assets/nes/`, then `/local/disks/sys/data/assets/nes/`. With no `saves`
line, battery RAM goes to `nes/` in the saves folder, `/local/disks/sys/data/saves/nes/`
(beside the ROM only if there is no saves folder at all). A line set in `app.cfg` still wins.

NES games are cartridges, so they are assets (`data/assets/nes/`), not
machine ROMs (`1e5df5f`, `635c7d8`, 2026-10-24). On a PC build, `make disk`
stages `software/disk/data/` (links to `~/Hira-V_assets`) as the system volume's `data/`.

## Tests

`emu/tests/quicknes.sh` checks:
- its own generated cartridge (`emu/tests/qn_rom.py`): exact pitch, pad → octave,
  battery save and reload, `default-rom = LAST`, and the terminal's relative path;
- every ROM in `roms/`: every LCD frame against the host reference, and the DAC
  against the host's samples.

In the emulator the app is pixel-exact and sample-exact (to the mixer's 1-LSB
rounding) against the host, and shows every NES frame exactly once.

## Not yet

- The Tang board: speed, and the pacing against real window-manager timing.
- Save states. (Player 2 is in: its pad is a game control like player 1's.)
- Accuracy is QuickNES's: blargg's `apu_test` fails test 4 (frame IRQ timing).

## History

**Pacing designs that do not work** (2026-10-17), both measured:
- **Emulating whenever the ring runs low.** The pictures then follow the audio
  service's passes; a pass that takes two frames at once gives two pictures in
  one display frame and none in the next.
- **Waking on the audio pass.** The window manager has not yet said what went on
  screen that frame, so three buffers look one short: every fourth picture was
  dropped and one shown twice.

**Scaling** (2026-10-20, `a136aad`): the window used to open 1:1 at 256×240,
with 2×–4× planned; the window manager's magnify now does it.

**Andes DSP: measured, and not worth it** (2026-10-17). Profiled with `rv32emu --profile`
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
