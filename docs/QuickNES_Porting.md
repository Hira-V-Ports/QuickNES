# Porting QuickNES to Hira-V: what we learned

QuickNES (blargg's Nes_Emu, as libretro maintains it) runs on Hira-V as
`QuickNES.app`. It is HW-validated, and in the emulator it is pixel-exact and
sample-exact against the same core built for the host. Commits: `592baa7` (the
port) and `8073745` (palette regions, `rv32emu --profile`). The code and its
README are in `software/ports/QuickNES/`; the test is `emu/tests/quicknes.sh`.

**Status (2026-10-26).** Built for both machines, and tested working on both
(2026-10-26). On the Tang (A25, RV32) it is HW-validated, and the figures in
this doc are the Tang's. On the Blackhole
(X280, RV64) it plays Super Mario Bros. at 60 fps with its music (2026-10-23,
`hw_platform/blackhole/docs/Porting.md` §14); the X280 traps the core's
unaligned reads, which the kernel now emulates (`software/system/arch/misaligned.hpp`).
Scaling is done (the window manager's, `software/apps/common/picture.hpp`: any size, Ctrl+F11 / Ctrl+F12 steps, `--size`; 2× by
default); open items in §10.

This is the record of what we found along the way: what the platform needed,
what went wrong and why, and the rules worth keeping for the next port.

---

## 1. Bringing a third-party C++ core into a Hira-V app

**It has to be a dynamic program.** The core has vtables, which are absolute
addresses. A static Hira-V program must be position-independent (the build
links it at two bases and refuses any difference), so it cannot have them. A
dynamic program (`DYN_APPS`, linked through `software/lib/libu/dyn.ld` and `tools/hvlink`)
is relocated by the loader, so vtables, jump tables and pointer tables are
fine. The loader also runs `.init_array`, which the core needs (one
constructor: its mapper registry).

**Hosted headers, no hosted library.** The core is ordinary hosted C++. Under
`-ffreestanding`, GCC's `<cstdlib>` declares no `malloc`/`free`/`realloc` and
`<cmath>` refuses to compile. So the core is compiled *without*
`-ffreestanding`, against newlib's headers, with no newlib linked:

- libu supplies the heap, `mem*`, `operator new/delete` and
  `__cxa_pure_virtual`;
- `QuickNES/hirav/compat.cpp` supplies the rest: `strlen`, `strchr`,
  `toupper`, a silent `fprintf` (the core prints one line on an unknown
  mapper), `_impure_ptr` (what newlib's `stderr` expands to, read before the
  call, so it must point at something), and 64-bit division.

The frontend stays freestanding, like every other app: utxt's headers need the
freestanding `<cstdlib>`. The core's headers compile fine in a freestanding
unit.

**Find what a library needs by compiling it, not by reading it.** Compile every
file with the app's flags, then `nm -u` the objects minus what they define. For
QuickNES that left exactly: the heap, `mem*`, `new/delete`, `strlen`, `strchr`,
`toupper`, `fprintf`/`_impure_ptr`, `__cxa_pure_virtual` and `__divdi3`.

**libgcc's 64-bit division cannot go in a relocatable image.** `__udivdi3` reads
`__clz_tab` through an absolute `lui`, and hvlink refuses it (zar.lib hit the
same wall). The fix is a shift-and-subtract `__udivdi3`/`__divdi3` in the app,
the same as zar.lib's. It is fine here: only setup code (Blip_Buffer's rate and
volume factors) divides 64-bit numbers. (Since replaced by libu's
`software/lib/libu/div64.cpp`, shared by every program.)

**No libm was needed.** libretro's fork already bakes Blip_Buffer's synthesis
kernels (`blip_kernels.h`, generated offline by libretro's `tools/gen_blip_kernels.cpp`, which is
not taken)
and the YM2413 tables, so nothing calls `sin`, `cos`, `pow` or `log10`. The
kernels are baked per output rate. 48 kHz is included for all six EQ presets,
but an off-menu rate or EQ silently falls back to the 44.1 kHz kernel: stay on
the menu.

**Upstream code is compiled `-w`.** It's not ours to clean, and the frontend
sees its headers through `-isystem`.

**Watch for `char` signedness in byte-trick code.** RISC-V `char` is unsigned;
x86 and Apple arm64 make it signed. We suspected it and ruled it out: a host
build with signed and with unsigned `char` gave identical pictures.
Inexpensive to check whenever a core does byte arithmetic.

---

## 2. An upstream bug: NES 2.0 headers

`smb.nes` (the *Super Mario Bros./Duck Hunt* cart, mapper 66) rendered Duck
Hunt's tiles over Mario's levels, on the host build too. The cause was in
`Nes_Cart::load_ines`. Its "defaced header" heuristic clears the upper mapper
nibble whenever header byte 15 is non-zero, meant for old dumps tagged
"DiskDude!". In an **NES 2.0** header (`flags7 & 0x0C == 0x08`), bytes 8–15
are real fields, and byte 15 is the default expansion device: 0x2A, the
Zapper. Mapper 66 became mapper 2.

Fix: apply the heuristic only to iNES 1.0 headers. This is the one local change
to the core, marked `Hira-V:`.

How it was found: a trace showed no mapper 66 writes at all, not even the
forced one in `apply_mapping`, so the cartridge wasn't being run as mapper 66.
Ruled out on the way: signed `char` and bus conflicts (GNROM has them, and
QuickNES doesn't model them anywhere, but they made no difference).

---

## 3. Exactly 60 frames a second, exactly 800 samples

**The numbers.** The NES makes 60.0988 frames a second. Hira-V's display runs
at 60.000 Hz, and the Audio Service takes **exactly 800 samples (48 kHz) every
display frame**, because the DAC clock is slaved to the display. One NES frame
per display frame is the only drift-free arrangement, and games run 0.16% slow,
which nobody notices.

**No fixed rate gives 800 samples a frame,** for two independent reasons:

1. **The frame length depends on the game.** It is 29780.5 CPU cycles with
   rendering on (the odd frame's skipped dot) and 29780.667 with rendering off
   (no dot skipped). Measured on the host, not assumed.
2. **Blip_Buffer's rate is 16-bit fixed point.** The factor is
   `round(48000 · 2^16 / clock)`, so the nearest factors are 1760 (799.77
   samples a 29780.5-cycle frame) and 1761 (800.24). Our first "exact" clock,
   1786830 Hz, gave 800.223 a frame, which matched exactly a tone measured
   0.027% flat. Left alone, the sound ring gains a frame of audio every ~60 s,
   and an emulator paced by the sound would quietly skip a frame once a minute.

**FrameClock** (`hirav/frame_clock.hpp`) keeps a running balance of samples
made minus 800 per frame. Each frame it picks the factor that pulls the balance
back toward zero, via clock 1786830 (factor 1761) or 1787345 (factor 1760). The
balance stays in [−1, 0]: over ten emulated minutes, SMB, SMB3 and a
rendering-off tone ROM all average exactly 800.000. The pitch moves by 0.057%
(about a cent). The CPU, APU and picture never see this; only where the sound
buffer samples them moves.

`set_sample_rate` is the only caller of `set_frame_rate`, so FrameClock owns the
buffer's clock from the moment the ROM is loaded.

**The mixer's gain.** A mono stream at `AUDIO_UNITY`, panned centre, plays at
**−3 dB** (0.70703 measured). The DAC matches the core's samples ×0.70703 to
within 1 LSB (the multiply's rounding).

---

## 4. Pacing: two designs that failed, and the one that works

All measured in the emulator, by matching every LCD frame against the host
reference (§8).

**Failure 1: emulate whenever the sound ring runs low, and wake on
`audio_wait`.** Every fourth display frame, one picture repeated and the next
was skipped. A trace showed two things:

- `AudioRing.frame` reads **about two ahead of the LCD counter**. Frame D is
  mixed while D−1 is on screen, and the header is set to D+1.
- The audio pass runs at display priority **before** the window manager builds
  the frame and sends its `WM_EV_SHOWN`. So waking on the audio, the app always
  saw its buffers one frame stale. With the WM's two-frame present pipeline,
  three buffers then *look* exhausted when one is actually free, and a picture
  is dropped.

Waiting up to 12 ms for a buffer did not help: sleeps go by the scheduler tick,
and the wait itself shifted the loop into making two frames at once.

**Failure 2: wake on the window manager, but still emulate by ring level.** Far
worse (190 repeats in 1500 frames). In the emulator the Audio Service is often
serviced every other frame and takes 1600 samples at once (its skipped-frame
catch-up). Emulation paced by the ring inherits that cadence: two pictures in
one display frame, none in the next.

**What works: the display is the clock, as in the Media Player's video.**

- The window asks for `WM_EV_FRAME`, one per display frame, sent after the WM
  has built it, together with that frame's `WM_EV_SHOWN`. Its `x` is the WM's
  frame counter, so a coalesced event still says how many frames passed.
- **One NES frame per display frame due.** The picture is presented into a
  buffer the WM has handed back, either right away or at the next
  `WM_EV_SHOWN`.
- The ring starts 3 frames ahead (silence) and stays there by construction,
  since FrameClock makes exactly what the DAC takes. Its level is **only a
  guard**: an extra frame below 1 frame of lead, one let go above 5. Reported at
  close; it never acted, in the emulator or on the board.

Result: every NES frame shown exactly once, in order, with 0 drops and 0
underruns. The frame check catches failure 1 when that build is put back
(tested: it reports the 499, 499, 501, 501… pattern).

**General rule:** picture pacing belongs to the window manager's events. The
audio ring's level is a slow integral of drift, not a frame clock.

---

## 5. The picture

**The window's palette is live.** `WM_INDEXED8` gives one 256-entry palette for
all the buffers (four since 2026-10-27), and a write shows at once, on the picture already on screen
too. Writing each frame's palette there would recolour pictures still showing
or queued: a one-frame error during fades. So an entry a queued or on-screen
picture uses must never change.

**First design: fixed NES colours, with emphasis banks.** Every pixel was
translated through a per-frame lookup table while copying. That was correct,
but the profiler showed it was **44% of the app's instructions**: four table
lookups, shifts and ORs per word.

**Current design: palette regions.**

- Entries 0–191 are three regions of 64 entries, each holding one frame's exact
  colours (emphasis included).
- Entries 192–255 are the 64 base NES colours, fixed.

A frame's pixel values are indices into its own palette, in blocks of 64. The
core adds a block only when the game changes the palette *mid-frame* (raster
effects). Measured over a minute of play each of SMB, SMB2 and SMB3: every
frame had one block and pixel values ≤ 63. Such a frame:

- reuses the region already holding identical colours (a still palette means no
  palette writes at all), or takes a region no queued or on-screen picture uses
  (at most two buffers are busy, so one region is always free);
- is copied with the region's start **added**, four pixels per 32-bit add. No
  byte can carry, since 63 + 128 < 256.

Frames with several blocks go through the per-pixel table into the fixed
colours. That's exact unless such a frame also uses emphasis; the close report
counts both cases. The copy got 3.8× cheaper (§9).

**Misaligned word stores are fine on the A25.** The PPU writes pixels as words
at the fine-scroll offset, so they're misaligned on any scrolling game.
`mmisc_ctl` bit 6 (`MSA_UNA`) reads set on the board, and with no
misaligned-trap handler in the kernel a trap would have killed the app. So the
hardware handles them (splitting them, per `runtime.cpp`'s note). The emulator
accepts them at no cost, so it can't tell you their price.

**Any window can be resized.** The WM gives a new canvas, in the same format,
on `WM_EV_RESIZED`, even for indexed multi-buffer windows. Ignoring that event
leaves the app drawing into a canvas no longer shown and presenting a blank one.
QuickNES adopts the new canvas, forgets the old queue, and keeps the picture at its
size (centred on black, or cropped). Scaling came later, as the window
manager's magnify (2026-10-20, `a136aad`): the canvas stays 256×240.

---

## 6. Input

- **Key releases carry no character.** The kernel decodes `b` (the character)
  only on press. A pad mapped by character never sees letter keys released.
  Map by **Set-2 scan code** from the raw word, `e.a & 0x1FF` (`hid_input.hpp`
  `KeyEvent`). That is also layout-independent, which is right for a game pad.
  Named keys (arrows, Enter, F-keys) come in `x` on both press and release.
- **Latch taps.** A press and its release can both arrive between two frames, so
  a button pressed since the last frame counts as held for it. This first showed
  in the emulator, whose `--ps2-key-at` presses and releases at once, but a fast
  real tap can do the same.
- Left+right and up+down are dropped while held together; some games misbehave
  on them. Losing focus or events (`WM_EV_LOST`) releases everything.

---

## 7. Files, settings and saves

- **A process has no current directory.** A relative path typed in the terminal
  meant nothing to the app. The shell (`software/apps/Navigator/shell.hpp`, `launch`) now passes
  any argument naming an existing file or folder relative to its directory as
  the absolute path. That helps every program, not just this one.
- **Settings** follow the system's pattern: `/config/QuickNES/app.cfg` over
  `app.base.cfg` (`ucfg::load_cfg`), with `rom=` (repeatable), `saves=` and
  `default-rom=LAST|file`. `LAST` is kept in `state.cfg` along with the window
  place. With no `rom` line at all (a card the base hasn't reached yet) the app
  uses the base's own defaults, so a fresh card still works.
- **ROMs live in a folder per system.** Now (2026-10-24, `1e5df5f`,
  `635c7d8`): NES games are cartridges, so assets, in `/net/data/assets/nes/`
  then `/sd/data/assets/nes/`, saves in `/sd/data/saves/nes/`; `make disk` <!-- sd-compat: history -->
  stages `software/disk/data/` (links to `~/Hira-V_assets`) as `/sd/data/`. <!-- sd-compat: history -->
  The first move (2026-10-18) was to `/sd/roms/nes/` then <!-- sd-compat: history -->
  `/net/roms/nes/`, beside the C64 apps' `roms/c64/`. The base settings and
  the built-in fallback moved together. Moving them has two costs worth
  knowing. A user's own `app.cfg` with `rom=` lines still wins, so it keeps
  the old folders until edited. And `LAST` is a full path, so the first start
  with no ROM after a move reports "no such ROM" until a game is started by
  name once. On the card the move goes through sys-update: the ROMs staged
  under `sys-update/sd/roms/nes/`, a `NAME.nes._delete` for each old path (a
  delete whose target is already gone counts as done), and the new
  `app.base.cfg`.
- **The folders from the system's directory call** (2026-12-30, Hira-V ABI 0.29,
  docs/Directories.md §9). The old name of the system volume is gone, so the
  app names no folder of its own: with no `rom` line it looks in `assets/nes/`
  in each of `SYS_DIR`'s data folders (`ucfg::each_folder`, `/net` first), with
  no `saves` line it saves in `nes/` in the saves folder (`DIR_SAVES`;
  `saves/nes/` kept by machine type, the owner's decision, so another NES
  emulator could share the `.sav` files), and `controls.cfg` is in the app's
  config folder (`DIR_CONFIG | DIR_APP`). The base dropped its `rom` and
  `saves` lines, which said the same: `dirs.cfg` decides.
- **The title** is "QuickNES - smb" for `smb.nes`: the app's name, then the
  ROM's file name without folder or `.nes`.
- **Installed as the bundle only.** `make install-apps` used to copy the bare
  `quicknes.bin` beside `QuickNES.app`. `launch` tries `NAME.app` first, so it
  was never run, but a bare `.bin` named apart from its bundle would run
  without the bundle's `info.cfg` (stack and heap), strings and icons. Bundled
  programs now go only as bundles.
- **Saves must not be written on the emulation thread.** A periodic battery
  save (open, create, 8 KiB, close on the card) missed display frames: 3
  pictures dropped, an underrun, and a measurably wrong pitch in that window.
  Now the emulation hands a snapshot to a writer thread and never waits for it.
  On the board an SD write is milliseconds to tens of milliseconds, so this
  matters beyond the emulator.
- **Close the sound before the shutdown work.** Underruns appeared *after* the
  game had stopped, while the final save and `state.cfg` were written with the
  stream still open. Close the stream first and take the count at loop exit.
- **QuickNES fills fresh battery RAM with `0xFF`, and NROM has none at $6000.**
  Both were test-cartridge mistakes, not app bugs. Take the "last saved"
  baseline from the RAM as loaded, so untouched RAM isn't written out as a
  change. And a mapper-0 test cartridge cannot test saves: QuickNES maps $6000
  only for boards that have RAM there (UNROM/mapper 2 does).

---

## 8. Testing

**A host reference is the strongest test available.** `QuickNES/host/qnhost.cpp`
builds the same core sources for the host, set up exactly as the app sets them
up, FrameClock included. It writes every frame (RGB through `nes_colors`) and
every sample. `emu/tests/qn_check.py` then:

- **frames**: anchors on the first LCD frame whose picture appears once in the
  host run, then requires each following LCD frame to be the *next* host frame.
  That catches drops, repeats and any wrong pixel.
- **sound**: finds the offset and gain, then requires every DAC sample within
  1 LSB of host × 0.707.
- **tone**: measures pitch from interpolated zero crossings, to 0.02 Hz.

**A generated cartridge makes the test independent of games.**
`emu/tests/qn_rom.py` assembles a 16 KiB UNROM that:

- holds pulse 1 at timer $0FD: **439.675 Hz** at 60.000 fps with rendering off
  (440.40 on a NES);
- goes an octave up while A is held;
- counts boots in battery RAM.

That one cartridge checks pitch (and so FrameClock), pad input, battery save and
reload, and `default-rom=LAST`. A third part types `cd games` /
`quicknes qtest.nes` into Navigator's terminal. Your ROMs in
`software/ports/QuickNES/roms/` (make it yourself; git-ignored, never
committed) are compared frame for
frame and sample for sample.

**Prove the test can fail.** The frame check was run against the broken pacing
build and went red, as intended.

**Emulator gotchas that cost time:**

- **PS/2 mouse moves are stepped.** A big `--ps2-mouse-at` move sweeps the
  pointer across the window, and the pointer is drawn into the captured LCD.
  That looked like an emulation divergence until the diff turned out to be 48
  pixels at the client's edge. Park the pointer away at the start and stop
  checking frames when it heads for the close box.
- **`--ps2-script-from TEXT` splices its own note** (`[ps2] … printed at`) into
  the middle of the app's console line. Match only the line's prefix. It bit
  again when the ROM folder became `/sd/roms/nes/`: the note moved to just <!-- sd-compat: history -->
  before `" (16"`, and the two checks that included the size failed.
- **A ROM that sits in an animated menu** repeats its pictures (SMB/Duck Hunt's
  menu cycles every ~30 frames), so no frame is unique to anchor on. Check
  ordering with a ROM whose frames don't repeat.
- **`--ps2-key-at` presses and releases instantly.** Use `--ps2-key-down-at` /
  `--ps2-key-up-at` to hold a key.
- **No timing truth.** Emulated time is instructions, with no caches and no
  memory latency. Speed must be measured on the board.

**Never share a working tree with a concurrent build.** A second session's
regression ran in the same tree with debug flags. The build-id rule wipes every
object when flags change, so the two builds deleted each other's objects
mid-link (empty `firstlight.elf`, `undefined reference to main`, a
half-written `dyn_navigator.o`). Run in a private copy instead: rsync the tree
without `.git`, `sd-img`, or `build/` (except its generated headers), then
`make clean`. (Since 2026-10-24 the products go to
`software/build_out/<config>[_<id>]/`; a second build gets its own tree with
`BUILD_ID=<id>`, which is the simpler fix.)

---

## 9. Performance, and why there's no DSP

**Profiling.** `rv32emu --profile FILE` records the PC after every quantum (1024
instructions), which gives a uniform sample of retired instructions at no cost
inside the interpreter loop. `emu/tools/emu-profile` maps the samples to symbols,
using the kernel ELF and each program's ELF at its load address. The app prints
`quicknes: image at 0x…` for exactly this, and for faults.

**SMB gameplay, 1000 frames, before the palette-region change:** the app used
5.64% of the 800 MHz A25 (in instructions). Within the app:

| Where | Share | P-ext? |
|---|---|---|
| copy: per-pixel palette lookup | 44% | no gather instruction |
| `Nes_Cpu::run` (6502 interpreter) | 31% | branchy, one opcode at a time |
| `draw_background_` | 14% | already 4 pixels per word (shift/mask/add) |
| `memset` (libu) | 3% | not a DSP question |
| `read_samples` | 2% | `sclip32` saturation, about 1% of the app |

**The Andes DSP/P-ext instructions don't fit these hot spots.** The win came
from removing the table lookup (§5): the copy fell from 326.6k to 86.4k samples
(3.8×), and the app from 5.64% to 3.80%. Lessons:

- **Profile before choosing the tool.** The biggest cost was our own frontend,
  not the emulated hardware.
- P-ext pays for arithmetic on packed lanes (blends, filters, codecs; CELT and
  the soft-2D-GPU use it). It does not pay for table lookups, interpreters, or
  code that is already SWAR.
- `-mext-dsp` only *enables* the instructions; GCC won't auto-vectorise into
  them. It only pays if you write the intrinsics.

**libu's `memset`/`memcpy` were byte loops, for history rather than need.** libu
dates from the first compiled user program (2026-09-28, `3e7d006`), when mem*
only served small compiler-emitted copies. The kernel's `runtime.cpp` went word
at a time on 2026-10-11 (`0451758`): 32-byte unrolled copies, a shifted copy for
a misaligned source, and the Andes `nds.ffb`/`ffmism` byte searches, with a boot
self-test. libu was never revisited, while bulk users arrived (Media Player,
zar/zstd, QuickNES).

**Done afterwards:** the kernel's `memcpy`, `memmove`, `memset`, `memcmp` and
`memchr` (the last two with the Andes byte searches, `nds.ffmism` and `nds.ffb`)
moved into one header, `software/include/memword.hpp`, which both
`software/system/boot/runtime.cpp` and `software/lib/libu/libu.cpp` now use
(on RV64, the Blackhole, the fills go 64 bits wide since 2026-10-25,
`06f95cf`). libu is built with `-fno-tree-loop-distribute-patterns` too, so GCC
can't turn the loops back into calls to themselves. Why it's safe in user mode:

- same ISA, and no lookup tables, so position independence is kept;
- every read is an aligned word holding at least one source byte, so it can't
  cross a 4-byte PMP granule. `emu/hosttests/memword_test.cpp` *checks* this:
  sources end and begin against no-access guard pages, across every alignment
  0–7 and length 0–300 (154,432 cases, `memcmp` with a high byte at every
  place, `memchr` at every place). It fails on deliberately broken headers: a
  read one word past the end (SIGBUS), a dropped tail byte, `memcmp` reporting
  the wrong byte, `memchr` ignoring a match. Built for the host, the searches
  are plain C++; the Andes instructions are checked by the kernel's boot test
  (`PAYLOAD_RTTEST=1`), which runs the same header code.

In QuickNES `memset` went from 20,402 to 2,282 samples (8.9× fewer), and
`memcpy` and `memmove` all but vanished; the app went from 3.80% to 3.64% of the
A25.

---

## 10. Open items

- Player 2, save states.
- Speed on the Tang board is not measured (it works there; the figures are the emulator's).
- If the board shows instruction-fetch stalls in the interpreter: run
  `Nes_Cpu::run` from the ILM.
- Core accuracy is QuickNES's own: blargg's `apu_test` fails test 4 (frame IRQ
  timing).
