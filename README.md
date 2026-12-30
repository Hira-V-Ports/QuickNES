# QuickNES

`QuickNES.app`: a Nintendo Entertainment System in a window, for Hira-V. It is blargg's (Shay
Green's) QuickNES emulator core, as libretro maintains it, with a Hira-V frontend.

This repository is one of the "Hira-V Ports": a program another project wrote, made to run on
Hira-V as an app bundle. Hira-V's `software/ports/README.md` describes them all.

## Upstream

| | |
|---|---|
| Project | libretro's QuickNES_Core: <https://github.com/libretro/QuickNES_Core> (blargg's QuickNES, maintained by libretro) |
| Commit | `26bb785c9deddb66a17717b21bb4e328f03ade32` (2026-07-06) |
| Taken | `nes_emu/` (all of it but `tools/`), and upstream's `LICENSE` (kept at the top level) |
| Not taken | `libretro/` (the frontend `quicknes.cpp` replaces) and the libretro-common headers |

## Licence

GPL-2.0: [LICENSE.txt](LICENSE.txt) has the full text (upstream's `LICENSE`, also kept as
[LICENSE](LICENSE)) and notes on the parts. blargg's files carry LGPL-2.1-or-later headers, the
libretro contributors' mappers GPL-2.0-or-later; linked statically into one program, `QuickNES.app`
as a whole is GPL-2.0. Hira-V's own files here (the table below) are under the Mozilla Public License 2.0 (MPL-2.0), as is the Hira-V SDK the port builds against; each of their source files carries MPL-2.0's notice, and the MPL-2.0 text is at the end of LICENSE.txt. MPL-2.0 is compatible with the GPL (it names the GPL as a Secondary License, MPL-2.0 §3.3), so these files can be part of the GPL app, which is distributed under the GPL with its full source.

## What Hira-V changed and added

One change inside `nes_emu/` (`Nes_Cart.cpp`, the iNES header; marked `Hira-V:` and described in
[README.hira-v.md](README.hira-v.md)). Hira-V added:

| File | What |
|---|---|
| `quicknes.cpp` | the frontend: the window, the pads, the sound, the pacing, the settings |
| `hirav/compat.cpp` | the C library pieces the core calls |
| `hirav/frame_clock.hpp` | the frame clock the frontend and the host reference share |
| `host/qnhost.cpp` | the same core built for a PC: the reference `emu/tests/quicknes.sh` compares the app with |
| `QuickNES.app/`, `icon.txt` | the bundle's skeleton (`info.cfg`, strings) and its icon |

## Building

Not on its own: this repository is a submodule of Hira-V, at `software/ports/QuickNES`, and is
built only as part of Hira-V. It needs Hira-V's headers (`software/include/`), its libraries
(`software/lib/NAME/`, included as `"NAME/NAME.hpp"`) and its `software/Makefile`.

- Fetch it with Hira-V: `git clone --recurse-submodules`, or `git submodule update --init
  software/ports` in a clone. A port that is not checked out is left out of the build
  (`PORTS_ABSENT`).
- Hira-V's `software/Makefile` builds it with the other apps (`make -C software apps`; also
  `all`, `disk`, `install-apps`, `install-disk`). There it is the program `quicknes`
  (`PORT_PROGS`: `quicknes:QuickNES`) and the bundle `QuickNES.app`; its rules are the section headed
  QUICKNES.
- Products: `software/build_out/<config>/ports/QuickNES/` (the objects, `quicknes.elf`, `quicknes.bin`,
  the bundle `QuickNES.app`), and the zar bundle the installs put on a card,
  `software/build_out/<config>/apps/packed/QuickNES.app`.
- Its base settings are Hira-V's `software/disk/config/QuickNES/app.base.cfg`; its emulator test
  is `emu/tests/quicknes.sh`.

## Machines

Built for every Hira-V machine (`DYN_APPS` in Hira-V's `software/Makefile`): the Tang (Andes A25, RV32), the Blackhole (X280), the Pioneer (SG2042), the VisionFive 2 (JH7110) and the SpacemiT K3. Hira-V's `software/ports/README.md` records it as tested working on the Tang and the Blackhole (2026-10-26). On the Tang it has also run on the board (2026-10-23); on the Blackhole
Super Mario Bros. played at 60 fps with its music (2026-10-23). See
[README.hira-v.md](README.hira-v.md), "Status".

## ROMs and data

NES games (`.nes` iNES files) are the user's own; none are in this repository (`.gitignore` keeps
out `roms/`, `*.nes`, `*.sav`). A bare game name is looked for in the settings' `rom` folders:
`/net/data/assets/nes/`, then `/local/disks/sys/data/assets/nes/` (the system's data folders,
in its order). Battery saves go to `/local/disks/sys/data/saves/nes/`.
No BIOS or system ROM is needed.

ROMs, disk images and game data are never committed to this repository.

## Status and limits

- In the emulator, pixel-exact and sample-exact against the host reference.
- Not yet: its speed on the Tang board and its pacing against real window-manager timing; save
  states.
- Accuracy is QuickNES's: blargg's `apu_test` fails test 4 (frame IRQ timing).

## Using it

```
QuickNES                     the last game (default-rom), or the first it finds
QuickNES GAME.nes            that game (a bare name is looked for in the rom folders)
QuickNES --3x GAME.nes       the picture 1 to 4 times as big (--1x .. --4x)
```

### Settings

`/local/disks/sys/config/QuickNES/app.cfg` over `app.base.cfg`: `rom` (folders games are looked for in),
`saves` (battery saves), `default-rom` (`LAST`: the last one played).

### The controls

Two players' NES pads — Up, Down, Left, Right, A, B, Select, Start — are game controls
(Hira-V's docs/Gamepads.md), each bound to a game controller's control and/or a key, in
`/local/disks/sys/config/QuickNES/controls.cfg` over `controls.base.cfg`. **Ctrl+F2** opens the Controls
dialog; the game keeps running and reads the file again within a second.

| Pad | Player 1's default key |
|---|---|
| D-pad | the arrows |
| A, B | X, Z |
| Select, Start | Right Shift, Enter |

Player 2 has none until one is set.

### The app's own keys

| Key | |
|---|---|
| Ctrl+F2 | the Controls dialog |
| P, Pause | pause |
| F1 | reset (the console's button) |
| Ctrl+F11 / Ctrl+F12 | the picture a whole size smaller / bigger |

## More

- [README.hira-v.md](README.hira-v.md): how it was ported, how it runs, its tests and history
- [docs/QuickNES_Porting.md](docs/QuickNES_Porting.md): what the port taught
