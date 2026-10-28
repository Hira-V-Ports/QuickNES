# QuickNES

`QuickNES.app`: a Nintendo Entertainment System, Blargg's QuickNES core with a Hira-V frontend.
How it was ported, and its internals: [README.hira-v.md](README.hira-v.md). Source:
`quicknes.cpp`.

```
QuickNES                     the last game (default-rom), or the first it finds
QuickNES GAME.nes            that game (a bare name is looked for in the rom folders)
QuickNES --3x GAME.nes       the picture 1 to 4 times as big (--1x .. --4x)
```

## Settings

`/sd/config/QuickNES/app.cfg` over `app.base.cfg`: `rom` (folders games are looked for in),
`saves` (battery saves), `default-rom` (`LAST`: the last one played).

## The controls

Two players' NES pads — Up, Down, Left, Right, A, B, Select, Start — are game controls
(docs/Gamepads.md), each bound to a game controller's control and/or a key, in
`/sd/config/QuickNES/controls.cfg` over `controls.base.cfg`. **Ctrl+F2** opens the Controls
dialog; the game keeps running and reads the file again within a second.

| Pad | Player 1's default key |
|---|---|
| D-pad | the arrows |
| A, B | X, Z |
| Select, Start | Right Shift, Enter |

Player 2 has none until one is set.

## The app's own keys

| Key | |
|---|---|
| Ctrl+F2 | the Controls dialog |
| P, Pause | pause |
| F1 | reset (the console's button) |
| Ctrl+F11 / Ctrl+F12 | the picture a whole size smaller / bigger |
