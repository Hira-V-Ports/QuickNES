// quicknes -- QuickNES.app: a Nintendo Entertainment System in a window.
//
//   QuickNES GAME.nes            (the terminal: a word that is a program runs it)
//   launch QuickNES GAME.nes
//   QuickNES --3x GAME.nes       the picture 1 to 4 times as big (--1x .. --4x;
//                                2x if not given), cut to what the screen holds
//
// THE CORE is blargg's Nes_Emu as libretro keeps it (QuickNES/nes_emu/,
// QuickNES/README.hira-v.md); this file is its frontend, in the place
// libretro.cpp has upstream. The ROM is an iNES file: the path given -- the
// shell makes a relative one absolute against its own directory -- or, for a
// bare name, NAME (or NAME.nes) in each `rom` folder of the settings in turn.
//
// THE SETTINGS, /sd/config/QuickNES/app.cfg over app.base.cfg (ucfg):
//
//   rom = /sd/data/assets/nes/    where a bare name is looked for; one line a folder, in order
//   saves = /sd/data/saves/nes/   where battery RAM goes (made if missing); unset: beside the ROM
//   default-rom = LAST            started with no ROM: LAST, the last one that loaded
//                                 (state.cfg's `last`), or a ROM, looked up as an argument is
//
// THE PICTURE. The core renders 256 x 240 one byte a pixel, each byte an index
// into the frame's palette (frame().palette: up to 256 entries, each a NES
// colour code, 0..511 -- 64 colours under 8 emphasis modes). The window is
// WM_INDEXED8 with three buffers, so the GPU does the colour lookup and the
// CPU only moves bytes. It opens at 256 x 240, pixel for pixel, where it was
// last (state.cfg's main.x/.y, fitted to the screen). THE PICTURE IS A CANVAS
// VIEW (usys wm_view_canvas): a 256 x 240 texture the core's frames are copied
// into, drawn by the window manager at the view's size -- box-filtered, so at a
// whole ratio it is RENDER's magnify or minify alone, and between them sharp
// pixels with soft edges. The window may be dragged to any size: as it is, the
// picture is fitted in it, centred, its proportions kept (black bars -- the
// window's filler -- top and bottom, or left and right); let go, the window
// shrinks round the picture exactly, its frame moved so the picture stays where
// it is. Ctrl+F11 / Ctrl+F12: the next whole size down / up (1/4, 1/2, 1, 2, 3,
// 4 times), as wide as the screen holds (taller may be: shown from the top).
//
// The window's palette is ONE for all three buffers, and is live: a change
// shows at once, on the buffer already on screen as much as on the one just
// presented. So an entry a picture waiting or on screen uses never changes. It
// is three REGIONS of 64 (entries 0..191), each the colours of one frame's
// palette, emphasis and all, and the 64 NES colours without emphasis, fixed
// (192..255). A frame almost always uses one palette block -- pixel values
// 0..63 (the core adds a block only for a palette change in the middle of a
// frame; none in a minute of play of SMB 1-3) -- and then takes the region that
// already holds its colours (a game's palette is still most of the time: no
// write at all), or else a region no picture waiting or on screen uses (at
// most two are: there is always one), and its pixels are copied with the
// region's start ADDED, four a word -- 63 + 128 cannot carry into the next
// byte. A frame of several blocks is translated a pixel at a time into the
// fixed colours: exact, unless it also uses emphasis (counted in the report:
// those pixels are shown without it). (The copy was needed anyway: the core's
// buffer is 272 wide, the canvas 256.)
//
// SIXTY FRAMES A SECOND, EXACTLY. The NES makes 60.0988; the display runs at
// 60, and the audio service takes exactly 800 samples (48 kHz) every display
// frame. So the core's sound is sampled as if its CPU ran 60/60.0988 as fast
// -- steered, frame by frame, to make exactly 800 samples a frame on average
// (hirav/frame_clock.hpp says why no fixed rate does) -- and the game runs
// 0.16% slow, unnoticeably.
//
// THE DISPLAY IS THE CLOCK. The audio service takes exactly 800 samples every
// display frame -- the DAC's clock is slaved to the 60 Hz display -- so one NES
// frame per display frame makes exactly as much sound as is played, and the
// ring's level stays where it starts (kLead frames of silence, put there at
// open) for good. The window asks for WM_EV_FRAME, one a display frame, sent
// once the window manager has built it; its x is the window manager's frame
// counter, so an event that replaced an unread one still says how many frames
// went by, and each is one NES frame. The picture is presented into a buffer
// the window manager has given back (WM_EV_SHOWN, which comes with the frame
// events) -- the Media Player's video, the same way.
//
// The ring's level is only a GUARD: under kLow frames, a frame more is
// emulated; over kHigh, one is let go. Neither should ever happen on the
// board; the report counts them. (Pacing by the ring's level instead -- a frame
// whenever it is short -- makes the picture follow the audio service's passes,
// and a pass that takes two frames at once, which the emulator's does, makes
// two pictures in one display frame and none in the next.)
//
// THE PAD (player 1), from the keyboard, by key position (USB usage, so it is
// the same keys on any layout):
//
//   arrows       the D-pad          X  A          Z  B
//   Enter        Start              Right Shift, Space  Select
//   P, Pause     pause              F1  reset (the console's button)
//
// A press and its release both between two frames still counts, for one
// frame. Left with right, or up with down, is not something a NES pad can do (some
// games misbehave on it): both are dropped while both are held. Losing the
// keyboard focus lets go of every button.
//
// BATTERY RAM (a cartridge that keeps its saves): GAME.sav in the `saves`
// folder (or beside the ROM), read at start, and written when it has changed
// (looked at every 5 s) and at the end -- unless the volume will not take it,
// said once. Written by a thread of its own (sav_thread): a file written on
// the card takes long enough to miss display frames, and the emulation must
// not wait for it -- it only hands over a copy.
//
// On closing it prints what it measured: frames, frames the window manager
// was not ready for (dropped pictures), audio underruns, and the time one
// frame's emulation and copy take.
#include "libu.hpp"
#include "magnify.hpp"
#include "ucfg.hpp"
#include "Nes_Emu.h"
#include "Nes_Buffer.h"
#include "Data_Reader.h"
#include "hirav/frame_clock.hpp"
#include "ui/fit.hpp"

using namespace u;

HIRAV_STACK(32768);
// The ROM (most are under 512 KiB, a few 1 MiB), the core (~100 KiB) and its
// CHR cache (twice the CHR), the core's frame buffer: 8 MiB leaves room.
HIRAV_HEAP(8388608);
// The battery RAM's writer (sav_thread): files, nothing deep.
HIRAV_THREADS(1, 16384);

extern "C" char __image_start[];          // user/dyn.ld: where the loader put this image
namespace {

using i16 = int16_t;

constexpr u32 kW = Nes_Emu::image_width, kH = Nes_Emu::image_height;
constexpr long kRate  = FrameClock<Nes_Buffer>::kRate;
constexpr u32 kBuffers = 3;
constexpr u32 kLead = 3;                  // frames of sound ahead of the mixer, put there at open
constexpr u32 kLow = 1, kHigh = 5;        // the guard: past these, a frame more or less
constexpr u32 kCatchUpMax = 4;            // NES frames run at one wake, at most
constexpr u32 kRing = 4096;               // samples (mono): over 5 frames
constexpr u32 kSamplesMax = 2048;         // what one frame may make (800, give or take one)
constexpr u32 kSavCheck = 300;            // frames between looks at the battery RAM
constexpr u32 kPath = 256;

// The pad's bits, as Nes_Emu::emulate_frame takes them.
constexpr u32 JOY_A = 0x01, JOY_B = 0x02, JOY_SELECT = 0x04, JOY_START = 0x08,
              JOY_UP = 0x10, JOY_DOWN = 0x20, JOY_LEFT = 0x40, JOY_RIGHT = 0x80;

struct alignas(16) AudioBuf {
    usys::AudioRing h;
    i16 s[kRing];
};

Nes_Emu*   g_emu = nullptr;
Nes_Buffer* g_sound = nullptr;
FrameClock<Nes_Buffer>* g_clock = nullptr;   // 800 samples a frame (hirav/frame_clock.hpp)
AudioBuf*  g_abuf = nullptr;
i32        g_stream = -1;
u32        g_per = 0;
i16*       g_samples = nullptr;

// The window.
i32  g_win = -1;
u8*  g_canvas = nullptr;
u32  g_stride = 0;
u32  g_cw = kW, g_ch = kH;                 // the client (canvas) size
usys::uaddr_t g_canvas_id = 0;            // the canvas view's texture: what a present names
i32  g_vx = 0, g_vy = 0, g_vw = 0, g_vh = 0; // the picture's view: where it is drawn, how big
i32  g_ox = 0, g_oy = 0;                   // the picture's top-left in it (negative: cropped)
u32  g_clear = 0;                          // buffers to clear to black before drawing (bit b)
u32* g_pal = nullptr;
i32  g_shown = -1;                         // the buffer on screen
u32  g_queue[kBuffers] = {};               // presented, not yet seen, oldest first
u32  g_queued = 0;
u8*  g_pixels = nullptr;                   // the core's frame buffer

// The palette's regions (above): what each holds, and which each buffer's picture uses.
constexpr u32 kRegions = 3, kFixed = 64 * kRegions;   // the fixed colours' first entry
struct Region { i16 code[64]; bool set = false; };
Region g_region[kRegions];
i32  g_region_of[kBuffers] = { -1, -1, -1 };   // -1: the fixed colours
u32  g_frame = 0;
bool g_pending = false;                    // the core's last frame is not yet presented

// Input and state.
u32  g_keys = 0;                           // JOY_* held
u32  g_taps = 0;                           // JOY_* pressed since the last frame: held for it
bool g_paused = false;
bool g_quit = false;

// Measured.
u32 g_drops = 0, g_runs = 0, g_extra = 0, g_skipped = 0, g_late = 0;
u32 g_translated = 0, g_no_emphasis = 0;     // frames a pixel at a time; ...of them shown without emphasis
u64 g_emu_us = 0, g_blit_us = 0;
u32 g_emu_max = 0;

// ---------------------------------------------------------------------------
//  The palette and the picture
// ---------------------------------------------------------------------------
constexpr u32 rgba(const Nes_Emu::rgb_t& c) {
    return u32(c.red) | u32(c.green) << 8 | u32(c.blue) << 16 | 0xFF000000u;
}

bool busy(u32 b);

// A region no picture waiting or on screen uses.
bool region_free(u32 r) {
    for (u32 b = 0; b < kBuffers; ++b) if (g_region_of[b] == i32(r) && busy(b)) return false;
    return true;
}

// The region for a frame of one palette block: the one holding its colours, or
// a free one given them. -1 if the frame has several blocks (or, which cannot
// happen with three buffers, no region is free).
i32 region_for(const Nes_Emu::frame_t& f) {
    if (f.palette_size != 64) return -1;
    const short* pal = f.palette + f.palette_begin;
    for (u32 r = 0; r < kRegions; ++r)
        if (g_region[r].set && memcmp(g_region[r].code, pal, sizeof g_region[r].code) == 0) return i32(r);
    for (u32 r = 0; r < kRegions; ++r) {
        if (!region_free(r)) continue;
        for (u32 i = 0; i < 64; ++i) {
            g_region[r].code[i] = pal[i];
            g_pal[64 * r + i] = rgba(Nes_Emu::nes_colors[u32(pal[i]) & 511u]);
        }
        g_region[r].set = true;
        return i32(r);
    }
    return -1;
}

// The pixel-at-a-time map: into region r, or (r < 0) into the fixed colours.
void lut_for(const Nes_Emu::frame_t& f, i32 r, u8 lut[256]) {
    if (r >= 0) { for (u32 i = 0; i < 64; ++i) lut[f.palette_begin + i] = u8(64 * u32(r) + i); return; }
    bool emphasis = false;
    for (i32 i = 0; i < f.palette_size; ++i) {
        const u32 code = u32(f.palette[f.palette_begin + i]) & 511u;
        emphasis |= code >= 64;
        lut[f.palette_begin + i] = u8(kFixed + (code & 63u));
    }
    ++g_translated;
    if (emphasis) ++g_no_emphasis;
}

constexpr u8 kBlack = kFixed + 0x0F;        // the NES's black, among the fixed colours

// The picture's place in a client of g_cw x g_ch: centred, 1:1 -- its left on
// a word, so rows go a word at a time.
void layout() {
    g_ox = (i32(g_cw) - i32(kW)) / 2;
    g_oy = (i32(g_ch) - i32(kH)) / 2;
    if (g_ox > 0) g_ox &= ~3;
    g_clear = (1u << kBuffers) - 1u;
}

// The frame into buffer b: in region r, its pixels plus the region's start;
// else through lut.
void blit(const Nes_Emu::frame_t& f, i32 r, const u8 lut[256], u32 b) {
    u8* base = g_canvas + b * g_stride * g_ch;
    if (g_clear >> b & 1u) { memset(base, kBlack, g_stride * g_ch); g_clear &= ~(1u << b); }
    if (r >= 0 && g_ox >= 0 && g_oy >= 0) {           // all of it, one block: an add, four pixels a word
        const u32 add = u32(r) * 0x40404040u;
        u8* dst = base + u32(g_oy) * g_stride + u32(g_ox);
        const u8* src = f.pixels;
        for (u32 y = 0; y < kH; ++y, src += f.pitch, dst += g_stride) {
            const u32* sp = reinterpret_cast<const u32*>(src);
            u32* d = reinterpret_cast<u32*>(dst);
            for (u32 x = 0; x < kW / 4; ++x) d[x] = sp[x] + add;
        }
        return;
    }
    if (g_ox >= 0 && g_oy >= 0) {                     // all of it: four pixels a word
        u8* dst = base + u32(g_oy) * g_stride + u32(g_ox);
        const u8* src = f.pixels;
        for (u32 y = 0; y < kH; ++y, src += f.pitch, dst += g_stride) {
            const u32* sp = reinterpret_cast<const u32*>(src);
            u32* d = reinterpret_cast<u32*>(dst);
            for (u32 x = 0; x < kW / 4; ++x) {
                const u32 p = sp[x];
                d[x] = u32(lut[p & 255u]) | u32(lut[p >> 8 & 255u]) << 8 | u32(lut[p >> 16 & 255u]) << 16 |
                       u32(lut[p >> 24]) << 24;
            }
        }
        return;
    }
    // A client smaller than the picture: its middle, a pixel at a time.
    for (u32 dy = 0; dy < g_ch; ++dy) {
        u8* d = base + dy * g_stride;
        const i32 sy = i32(dy) - g_oy;
        if (sy < 0 || sy >= i32(kH)) { memset(d, kBlack, g_cw); continue; }
        const u8* sr = f.pixels + u32(sy) * u32(f.pitch);
        for (u32 dx = 0; dx < g_cw; ++dx) {
            const i32 sx = i32(dx) - g_ox;
            d[dx] = sx >= 0 && sx < i32(kW) ? lut[sr[sx]] : kBlack;
        }
    }
}

bool busy(u32 b) {
    if (i32(b) == g_shown) return true;
    for (u32 i = 0; i < g_queued; ++i) if (g_queue[i] == b) return true;
    return false;
}

// A buffer to draw into: not on screen, not waiting to be, and room in the
// queue for its present. kBuffers if none.
u32 free_buffer() {
    if (g_queued >= kBuffers - 1) return kBuffers;
    u32 b = 0;
    while (b < kBuffers && busy(b)) ++b;
    return b;
}

void on_shown(u32 b) {
    u32 k = 0;
    while (k < g_queued && g_queue[k] != b) ++k;
    if (k == g_queued) return;
    for (u32 j = k + 1; j < g_queued; ++j) g_queue[j - k - 1] = g_queue[j];
    g_queued -= k + 1;
    g_shown = i32(b);
}

void present(u32 b, i32 region) {
    if (wm_present(g_win, b, g_canvas_id) < 0) { ++g_drops; return; }
    g_region_of[b] = region;
    g_queue[g_queued++] = b;
}

// ---------------------------------------------------------------------------
//  One frame
// ---------------------------------------------------------------------------
u32 pad() {
    u32 p = g_keys | g_taps;
    g_taps = 0;
    if ((p & (JOY_LEFT | JOY_RIGHT)) == (JOY_LEFT | JOY_RIGHT)) p &= ~(JOY_LEFT | JOY_RIGHT);
    if ((p & (JOY_UP | JOY_DOWN)) == (JOY_UP | JOY_DOWN)) p &= ~(JOY_UP | JOY_DOWN);
    return p;
}

// n samples from g_samples (null: silence).
void sound_out(u32 n, const i16* from = g_samples) {
    usys::AudioRing& h = g_abuf->h;
    const u32 room = audio_space(&h, kRing);
    if (n > room) n = room;
    u32 w = h.write;
    for (u32 i = 0; i < n; ++i) g_abuf->s[(w + i) % kRing] = from ? from[i] : i16(0);
    __atomic_store_n(&h.write, w + n, __ATOMIC_RELEASE);
}

// One NES frame: its sound into the ring, its picture pending. A picture still
// pending from the frame before was never shown: dropped.
void run_frame() {
    const Clock t0 = clock();
    g_emu->emulate_frame(int(pad()), 0);
    const long n = g_emu->read_samples(g_samples, kSamplesMax);
    const Clock t1 = clock();
    sound_out(n > 0 ? u32(n) : 0u);
    g_clock->frame(n, long(g_per));
    ++g_frame;
    if (g_pending) ++g_drops;
    g_pending = true;
    const u32 e = us_between(t0, t1);
    g_emu_us += e;
    if (e > g_emu_max) g_emu_max = e;
    ++g_runs;
}

// The pending picture, into a free buffer and presented -- if there is one yet.
void show_pending() {
    if (!g_pending) return;
    const u32 b = free_buffer();
    if (b == kBuffers) return;
    const Clock t0 = clock();
    u8 lut[256] = {};
    const Nes_Emu::frame_t& f = g_emu->frame();
    const i32 r = region_for(f);
    if (r < 0 || g_ox < 0 || g_oy < 0) lut_for(f, r, lut);    // the add needs neither
    blit(f, r, lut, b);
    present(b, r);
    g_pending = false;
    g_blit_us += us_between(t0, clock());
}

// ---------------------------------------------------------------------------
//  Keys
// ---------------------------------------------------------------------------
// By position (USB usages, usys::HID_KEY_*): where the key is, whatever it types.

u32 button_of(const usys::WmEvent& e) {
    switch (e.x) {
    case usys::KEY_ARROW_UP:    return JOY_UP;
    case usys::KEY_ARROW_DOWN:  return JOY_DOWN;
    case usys::KEY_ARROW_LEFT:  return JOY_LEFT;
    case usys::KEY_ARROW_RIGHT: return JOY_RIGHT;
    case usys::KEY_ENTER:       return JOY_START;
    case usys::KEY_RSHIFT:      return JOY_SELECT;
    }
    switch (usys::key_usage(e.a)) {
    case usys::HID_KEY_X:     return JOY_A;
    case usys::HID_KEY_Z:     return JOY_B;
    case usys::HID_KEY_SPACE: return JOY_SELECT;
    }
    return 0;
}

void step(bool up);
void key(const usys::WmEvent& e) {
    const bool down = e.y & usys::KEY_PRESSED;
    if (const u32 bit = button_of(e)) {
        if (down) { g_keys |= bit; g_taps |= bit; } else g_keys &= ~bit;
        return;
    }
    if (!down || (e.y & usys::KEY_REPEAT)) return;
    if (e.x == usys::KEY_PAUSE || (e.x == 0 && usys::key_usage(e.a) == usys::HID_KEY_P)) {
        g_paused = !g_paused;
        Line().s("quicknes: ").s(g_paused ? "paused" : "running").out();
    } else if (e.x == usys::KEY_F1) {
        g_emu->reset(false);
        Line().s("quicknes: reset").out();
    } else if ((e.y & usys::MOD_CTRL) && (usys::key_usage(e.a) == usys::HID_KEY_F11 || usys::key_usage(e.a) == usys::HID_KEY_F12)) {
        step(usys::key_usage(e.a) == usys::HID_KEY_F12);
    }
}

// The picture's view at x, y, w x h (the canvas drawn that big).
void place(i32 x, i32 y, i32 w, i32 h) {
    g_vx = x; g_vy = y; g_vw = w; g_vh = h;
    const usys::WmView v{ 0, usys::VIEW_IN_CLIENT, usys::VIEW_SHOWN, 0, int16_t(x), int16_t(y), u16(w), u16(h), 0 };
    wm_views(g_win, &v, 1);
}
// The client area's top-left on the screen.
void client_at(i32& x, i32& y) {
    usys::WmGeometry g{};
    wm_geometry(g_win, &g);
    x = g.x + g.left; y = g.y + g.top;
}
// A resize: the picture as big as fits the client area, its proportions kept, centred; the rest
// is the filler (black). Let go (WM_RESIZE_DONE), the window shrinks round it, the picture staying
// where it is on the screen.
void resized(const usys::WmEvent& e) {
    const i32 cw = e.x, ch = e.y;
    i32 w, h;
    if (u32(cw) * kH <= u32(ch) * kW) { w = cw; h = i32(u32(cw) * kH / kW); }
    else                              { h = ch; w = i32(u32(ch) * kW / kH); }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    place((cw - w) / 2, (ch - h) / 2, w, h);
    if ((e.b & usys::WM_RESIZE_DONE) && (w != cw || h != ch)) {
        i32 x, y;
        client_at(x, y);
        wm_resize(g_win, u32(w), u32(h), wm_at(x + g_vx, y + g_vy));
    }
}
// Ctrl+F11 / Ctrl+F12: the next whole size down / up -- RENDER alone draws it -- as wide as the
// screen holds (taller may be: the window manager then shows what it can, from the top); the
// window round it, the picture's top-left where it was unless that puts it off the screen.
void step(bool up) {
    static constexpr u8 kNum[] = { 1, 1, 1, 2, 3, 4 }, kDen[] = { 4, 2, 1, 1, 1, 1 };
    usys::WmGeometry geo{};
    wm_geometry(-1, &geo);
    const i32 most_w = geo.screen_w - geo.left - geo.right;
    i32 pick = -1;
    for (i32 k = 0; k < 6; ++k) {
        const i32 w = i32(kW * kNum[k] / kDen[k]);
        if (w > most_w) continue;
        if (up ? w > g_vw && pick < 0 : w < g_vw) pick = k;   // up: the first bigger; down: the last smaller
    }
    if (pick < 0) return;
    const i32 w = i32(kW * kNum[pick] / kDen[pick]), h = i32(kH * kNum[pick] / kDen[pick]);
    i32 x, y;
    client_at(x, y);
    wm_resize(g_win, u32(w), u32(h), wm_at(x + g_vx, y + g_vy));
    place(0, 0, w, h);
}

// A display frame (or several, if a WM_EV_FRAME replaced an unread one): as
// many NES frames due.
u32  g_due = 0;
bool g_ticked = false;
u16  g_fc = 0;
void tick(u16 fc) {
    g_due += g_ticked ? u16(fc - g_fc) : 1u;
    g_fc = fc; g_ticked = true;
}

// Every event waiting; with `block`, sleeping first until there is one (the
// next WM_EV_FRAME at the latest).
void events(bool block) {
    usys::WmEvent ev[16];
    for (u32 flags = block ? usys::WM_WAIT_BLOCK : 0u;; flags = 0) {
        const i32 n = wm_wait(ev, 16, flags);
        if (n <= 0) return;
        for (i32 i = 0; i < n; ++i) {
            const usys::WmEvent& e = ev[i];
            switch (e.type) {
            case usys::WM_EV_KEY:   key(e); break;
            case usys::WM_EV_SHOWN: on_shown(u32(e.x)); show_pending(); break;
            case usys::WM_EV_FRAME: tick(u16(e.x)); break;
            case usys::WM_EV_RESIZED: resized(e); break;
            case usys::WM_EV_CLOSE: g_quit = true; break;
            case usys::WM_EV_FOCUS: if (!e.a) g_keys = g_taps = 0; break;
            case usys::WM_EV_LOST:  g_keys = g_taps = 0; break;
            }
        }
        if (n < 16) return;
    }
}

// ---------------------------------------------------------------------------
//  Files
// ---------------------------------------------------------------------------
// The whole of the file at `path`, into the heap: its bytes, or null.
u8* slurp(const char* path, u32* size) {
    const i32 fd = open(ustr(path), usys::OPEN_RDONLY);
    if (fd < 0) return nullptr;
    const i64 n = lseek(fd, 0, usys::WHENCE_END);
    u8* data = nullptr;
    if (n > 0 && n < (16 << 20) && lseek(fd, 0, usys::WHENCE_SET) == 0) {
        data = static_cast<u8*>(aligned_alloc(64, u32(n)));
        if (data && read(fd, data, u32(n)) != i32(n)) { free(data); data = nullptr; }
    }
    close(fd);
    *size = data ? u32(n) : 0u;
    return data;
}

bool has_slash(const char* s) { for (; *s; ++s) if (*s == '/') return true; return false; }
bool ends_with(const char* s, const char* t) {
    const u32 n = u::strlen(s), m = u::strlen(t);
    if (m > n) return false;
    for (u32 i = 0; i < m; ++i) {
        char a = s[n - m + i];
        if (a >= 'A' && a <= 'Z') a = char(a - 'A' + 'a');
        if (a != t[i]) return false;
    }
    return true;
}
void cat(char* d, u32 cap, const char* a, const char* b = "", const char* c = "") {
    u32 n = 0;
    for (const char* s : { a, b, c }) while (*s && n + 1 < cap) d[n++] = *s++;
    d[n] = 0;
}

ucfg::Cfg g_config;                         // /sd/config/QuickNES/app[.base].cfg

// `dir` and `name` as one path, one '/' between them.
void join(char* d, u32 cap, const char* dir, const char* name, const char* ext = "") {
    const u32 n = u::strlen(dir);
    cat(d, cap, dir, n && dir[n - 1] == '/' ? "" : "/", name);
    cat(d + u::strlen(d), cap - u::strlen(d), ext);
}

// The ROM `arg` names: a path as given, or a bare name (NAME or NAME.nes) in
// each `rom` folder of the settings in turn (with none -- a card the base
// settings have not reached -- /net/data/assets/nes/ then /sd/data/assets/nes/, as the base
// has them). Its path into `path`.
u8* load_rom(const char* arg, char* path, u32* size) {
    if (has_slash(arg)) { cat(path, kPath, arg); return slurp(path, size); }
    u8* found = nullptr;
    auto look = [&](const char* dir, u32) {
        if (found) return;
        join(path, kPath, dir, arg);
        found = slurp(path, size);
        if (!found && !ends_with(arg, ".nes")) { join(path, kPath, dir, arg, ".nes"); found = slurp(path, size); }
    };
    if (g_config.each("rom", look) == 0) { look("/net/data/assets/nes/", 0); look("/sd/data/assets/nes/", 0); }
    if (!found) { cat(path, kPath, arg); found = slurp(path, size); }
    return found;
}

// GAME.sav for GAME.nes: in the `saves` folder (made if it is not there), or
// beside the ROM.
char g_sav[kPath + 8];
u8   g_sav_last[Nes_Emu::high_mem_size];
bool g_sav_failed = false;

void sav_path(const char* rom) {
    u32 n = u::strlen(rom), dot = n, slash = 0;
    for (u32 i = n; i-- > 0;) if (rom[i] == '/') { slash = i + 1; break; }
    for (u32 i = n; i-- > slash;) if (rom[i] == '.') { dot = i; break; }
    char base[kPath];
    u32 k = 0;
    char saves[kPath] = {};
    const bool away = g_config.get("saves", saves, sizeof saves) && saves[0];
    for (u32 i = away ? slash : 0; i < dot && k + 1 < kPath; ++i) base[k++] = rom[i];
    base[k] = 0;
    if (!away) { cat(g_sav, sizeof g_sav, base, ".sav"); return; }
    usys::Stat st{};
    if (stat(ustr(saves), &st) < 0) mkdir(ustr(saves));
    join(g_sav, sizeof g_sav, saves, base, ".sav");
}

void sav_load() {
    memcpy(g_sav_last, g_emu->high_mem(), sizeof g_sav_last);   // a new cartridge's: nothing to save yet
    u32 n = 0;
    u8* d = slurp(g_sav, &n);
    if (!d) return;
    Mem_File_Reader r(d, long(n));
    if (const char* err = g_emu->load_battery_ram(Auto_File_Reader(r)))
        Line().s("quicknes: ").s(g_sav).s(": ").s(err).out();
    else
        Line().s("quicknes: battery RAM from ").s(g_sav).out();
    free(d);
    memcpy(g_sav_last, g_emu->high_mem(), sizeof g_sav_last);
}

// The file written from `data`. False (said once) if the volume will not take it.
bool sav_write(const u8* data) {
    const i32 fd = open(ustr(g_sav), usys::OPEN_WRONLY | usys::OPEN_CREAT | usys::OPEN_TRUNC);
    const i32 w = fd >= 0 ? write(fd, data, Nes_Emu::high_mem_size) : fd;
    if (fd >= 0) close(fd);
    if (w == i32(Nes_Emu::high_mem_size)) return true;
    Line().s("quicknes: cannot save battery RAM to ").s(g_sav).s(": ").d(w).out();
    g_sav_failed = true;
    return false;
}

// THE WRITER. The emulation hands it a copy (g_sav_copy) by setting g_sav_want,
// and touches neither again until the writer has cleared it.
u8   g_sav_copy[Nes_Emu::high_mem_size];
volatile bool g_sav_want = false, g_sav_stop = false, g_sav_running = false;

void sav_thread(u32) {
    while (!g_sav_stop) {
        if (__atomic_load_n(&g_sav_want, __ATOMIC_ACQUIRE)) {
            sav_write(g_sav_copy);
            __atomic_store_n(&g_sav_want, false, __ATOMIC_RELEASE);
        } else {
            sleep_ms(50);
        }
    }
    g_sav_running = false;
}

// Every kSavCheck frames: the battery RAM, if it changed and the writer is
// free, handed to it. (Busy: looked at again next time.)
void sav_store() {
    if (g_sav_failed || __atomic_load_n(&g_sav_want, __ATOMIC_ACQUIRE) ||
        memcmp(g_sav_last, g_emu->high_mem(), sizeof g_sav_last) == 0) return;
    memcpy(g_sav_copy, g_emu->high_mem(), sizeof g_sav_copy);
    memcpy(g_sav_last, g_sav_copy, sizeof g_sav_last);
    if (g_sav_running) __atomic_store_n(&g_sav_want, true, __ATOMIC_RELEASE);
    else sav_write(g_sav_copy);                       // no writer (no thread): here
}

// At the end: the writer finished and stopped, then the last change written here.
void sav_final() {
    g_sav_stop = true;
    for (u32 i = 0; i < 200 && g_sav_running; ++i) sleep_ms(10);
    if (g_sav_failed || memcmp(g_sav_last, g_emu->high_mem(), sizeof g_sav_last) == 0) return;
    memcpy(g_sav_last, g_emu->high_mem(), sizeof g_sav_last);
    sav_write(g_sav_last);
}

// ---------------------------------------------------------------------------
//  Setting up
// ---------------------------------------------------------------------------
bool open_window(const char* rom, const ucfg::State& state, const Args& args) {
    usys::WmCreate req{};
    usys::WmGeometry geo{};
    const bool have_geo = wm_geometry(-1, &geo) == 0;
    // 2x unless --1x .. --4x, cut to what the screen holds (apps/common/magnify.hpp)
    const u32 mag = magnify::choose(args, kW, kH, 2, have_geo ? &geo : nullptr);
    req.w = kW * mag; req.h = kH * mag;                             // the client area; the picture a view in it
    req.bg = 0xFF000000u;                                           // the filler: the bars while it is resized
    req.flags = usys::WM_NO_CANVAS | usys::WM_FRAME_EVENTS | usys::WM_LIVE_RESIZE;
    if (have_geo) {
        // Where it was (state.cfg), fitted to this screen; the first time, centred.
        // Always the picture's size (magnified), so never a saved size.
        ui::fit::Place p{-1, -1, i32(kW * mag), i32(kH * mag)};      // the window: magnified
        state.get("main.x", p.x); state.get("main.y", p.y);
        if (p.x < 0 && p.y < 0) {
            p.x = (geo.screen_w - (p.w + geo.left + geo.right)) / 2;
            p.y = (geo.screen_h - (p.h + geo.top + geo.bottom)) / 2;
        }
        p = ui::fit::window(p, ui::fit::Screen{geo.screen_w, geo.screen_h, geo.left, geo.top, geo.right, geo.bottom});
        req.x = p.x; req.y = p.y;
    } else {
        req.flags |= usys::WM_PLACE_AUTO;
    }
    g_win = wm_create(&req);
    if (g_win < 0) { Line().s("quicknes: no window: ").d(g_win).out(); return false; }
    // The picture: a canvas view filling the client area -- a 256 x 240 texture, 8-bit through the
    // window's palette, three buffers, box-filtered.
    place(0, 0, i32(req.w), i32(req.h));
    usys::WmCanvas cq{};
    cq.w = kW; cq.h = kH; cq.flags = usys::WM_INDEXED8 | usys::WM_SAMPLE_BOX; cq.buffers = kBuffers;
    if (const i32 r = wm_view_canvas(g_win, 0, &cq); r < 0) { Line().s("quicknes: no canvas: ").d(r).out(); return false; }
    g_canvas = reinterpret_cast<u8*>(uintptr_t(cq.canvas));
    g_canvas_id = cq.canvas;
    g_stride = cq.stride;
    g_cw = kW; g_ch = kH;
    layout();
    g_pal = reinterpret_cast<u32*>(uintptr_t(cq.palette));
    for (u32 i = 0; i < kFixed; ++i) g_pal[i] = 0xFF000000u;        // the regions: given as frames need them
    for (u32 i = 0; i < 64; ++i) g_pal[kFixed + i] = rgba(Nes_Emu::nes_colors[i]);
    // Its title: "QuickNES - smb" for smb.nes -- the game's file name, without
    // the folder or ".nes" -- or just "QuickNES" with no name.
    const char* name = rom;
    for (const char* s = rom; *s; ++s) if (*s == '/') name = s + 1;
    char title[usys::kTitleMax];
    u32 n = 0;
    for (const char* s = "QuickNES"; *s && n + 1 < sizeof title; ++s) title[n++] = *s;
    const u32 end = ends_with(name, ".nes") ? u::strlen(name) - 4 : u::strlen(name);
    if (end) for (const char* s = " - "; *s && n + 1 < sizeof title; ++s) title[n++] = *s;
    for (u32 i = 0; i < end && n + 1 < sizeof title; ++i) title[n++] = name[i];
    title[n] = 0;
    wm_title(g_win, ustr(title, n));
    // Black, and shown.
    memset(g_canvas, kBlack, g_stride * g_ch);
    g_clear &= ~1u;
    present(0, -1);                                                 // the canvas's first: it is shown
    wm_present(g_win);                                              // and the window
    return true;
}

bool open_sound() {
    g_samples = static_cast<i16*>(malloc(sizeof(i16) * kSamplesMax));
    g_abuf = static_cast<AudioBuf*>(aligned_alloc(16, sizeof(AudioBuf)));
    if (!g_samples || !g_abuf) return false;
    g_abuf->h = usys::AudioRing{};
    usys::AudioOpen ao{};
    ao.ring = uintptr_t(g_abuf);
    ao.samples = kRing;
    ao.channels = 1;
    ao.volume = usys::AUDIO_UNITY;
    ao.pan = 0;
    g_stream = audio_open(&ao);
    g_per = ao.per_frame;
    if (g_stream < 0) { Line().s("quicknes: no sound: ").d(g_stream).out(); return false; }
    if (g_per != 800) Line().s("quicknes: the mixer takes ").d(g_per).s(" samples a frame, not 800").out();
    return true;
}

void report(u32 underruns) {
    const u32 runs = g_runs ? g_runs : 1u;
    Line().s("quicknes: ").d(g_runs).s(" frames, ").d(g_drops).s(" pictures dropped, ")
          .d(underruns).s(" audio underruns").out();
    Line().s("quicknes: ").d(g_translated).s(" frames of several palette blocks, ").d(g_no_emphasis)
          .s(" of them shown without emphasis").out();
    Line().s("quicknes: pacing: ").d(g_extra).s(" frames added, ").d(g_skipped).s(" let go (the ring's guard), ")
          .d(g_late).s(" display frames missed").out();
    Line().s("quicknes: emulation ").d(u32(g_emu_us / runs)).s(" us a frame (max ").d(g_emu_max)
          .s("), copy ").d(u32(g_blit_us / runs)).s(" us").out();
}

}  // namespace

int umain(const Args& args) {
    g_config = ucfg::load_cfg(args);
    ucfg::State* state = new ucfg::State(args);
    char arg[kPath] = {};
    if (const u32 i = magnify::plain(args)) args[i].copy_to(arg, kPath - 1);
    if (!arg[0]) {                                    // no ROM given: default-rom
        char d[kPath] = {};
        g_config.get("default-rom", d, sizeof d);
        if (ends_with(d, "last") && u::strlen(d) == 4) state->get("last", arg, kPath);
        else cat(arg, kPath, d);
    }
    if (!arg[0]) {
        Line().s("usage: QuickNES GAME.nes   (a path, or a name in the settings' rom folders)").out();
        return 2;
    }
    static char path[kPath];
    u32 size = 0;
    u8* rom = load_rom(arg, path, &size);
    if (!rom) { Line().s("quicknes: no such ROM: ").s(arg).out(); return 1; }

    g_emu = new Nes_Emu;
    g_sound = new Nes_Buffer;
    if (const char* err = g_emu->set_sample_rate(kRate, g_sound)) {
        Line().s("quicknes: sound: ").s(err).out();
        return 1;
    }
    g_emu->set_equalizer(Nes_Emu::nes_eq);
    g_emu->set_palette_range(0);
    {
        Mem_File_Reader r(rom, long(size));
        if (const char* err = g_emu->load_ines(Auto_File_Reader(r))) {
            Line().s("quicknes: ").s(path).s(": ").s(err).out();
            return 1;
        }
    }
    g_clock = new FrameClock<Nes_Buffer>(*g_sound);   // after load: 800 samples a frame from here
    const u32 bw = Nes_Emu::buffer_width, bh = u32(g_emu->buffer_height());
    g_pixels = static_cast<u8*>(aligned_alloc(64, bw * bh));
    if (!g_pixels) { Line().s("quicknes: out of memory").out(); return 1; }
    g_emu->set_pixels(g_pixels, long(bw));
    if (g_emu->has_battery_ram()) {
        sav_path(path);
        sav_load();
        g_sav_running = thread_spawn(sav_thread, 0, 16384) >= 0;
    }
    state->set("last", path);                         // default-rom = LAST
    state->save();
    Line().s("quicknes: ").s(path).s(" (").d(size).s(" bytes)").out();
    // Where it runs: a fault's pc (uproc's "killed" line), or rv32emu --profile's,
    // minus this is an address in user/quicknes.elf (emu/tools/emu-profile).
    Line().s("quicknes: image at ").x(u32(uintptr_t(__image_start))).out();

    if (!open_window(path, *state, args)) return 1;
    if (!open_sound()) { wm_destroy(g_win); return 1; }

    // A NES frame for each display frame (WM_EV_FRAME); the newest picture
    // presented once a buffer is free (here, or at a WM_EV_SHOWN).
    u32 since_sav = 0;
    usys::AudioRing& h = g_abuf->h;
    sound_out(kLead * g_per, nullptr);                // the lead: kLead frames of silence
    while (!g_quit) {
        events(true);
        if (g_due > kCatchUpMax) { g_late += g_due - kCatchUpMax; g_due = kCatchUpMax; }
        // The guard (above): the ring's level, as the mixer has left it.
        audio_space(&h, kRing);                       // fell behind: on from where the mixer is
        const u32 ahead = h.write - __atomic_load_n(&h.read, __ATOMIC_ACQUIRE);
        if (g_due && ahead > kHigh * g_per) { --g_due; ++g_skipped; }
        else if (ahead < kLow * g_per) { ++g_due; ++g_extra; }
        for (; g_due && !g_quit; --g_due) {
            if (g_paused) { sound_out(g_per, nullptr); continue; }   // the stream fed silence, not starved
            run_frame();
            if (g_emu->has_battery_ram() && ++since_sav >= kSavCheck) { since_sav = 0; sav_store(); }
        }
        show_pending();
    }

    // Silent at once, and the count taken now: what follows (the last save,
    // state.cfg) is the card's time, not the game's.
    const u32 underruns = g_abuf->h.underruns;
    audio_close(g_stream);
    if (g_emu->has_battery_ram()) sav_final();
    usys::WmGeometry geo{};                           // where it was, for next time
    if (wm_geometry(g_win, &geo) == 0) {
        state->set("main.x", geo.x); state->set("main.y", geo.y);
        state->save();
    }
    report(underruns);
    wm_destroy(g_win);
    g_emu->close();
    return 0;
}
