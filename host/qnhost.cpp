// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// qnhost.cpp -- QuickNES's core on the host, as QuickNES.app drives it: the
// golden reference the app's frames and sound are held to (Hira-V; not part of
// QuickNES). Same core sources, same setup -- 48 kHz, Nes_Buffer, nes_eq, the
// steered clock that makes 800 samples a frame (hirav/frame_clock.hpp) -- so the
// same ROM and the same pad, frame for frame, must give the same pictures and
// the same samples.
//
//   qnhost [-a] ROM FRAMES OUT [PAD...]
//
// PAD: FROM:TO:BITS -- the pad's bits (hex; QuickNES's JOY_*: 1 A, 2 B,
// 4 Select, 8 Start, 10 Up, 20 Down, 40 Left, 80 Right) held for frames
// [FROM, TO). Writes OUT.ppm (the last frame, through nes_colors -- the colours
// the app's window palette holds) and OUT.raw (every frame's samples, s16 mono,
// host order); with -a, also OUT.rgb: every frame's picture, 256 x 240 RGB,
// one after another.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#include "Nes_Emu.h"
#include "Nes_Buffer.h"
#include "Data_Reader.h"
#include "../hirav/frame_clock.hpp"

// The frame's picture, RGB, through nes_colors.
static void picture(const Nes_Emu& emu, FILE* to) {
    const Nes_Emu::frame_t& fr = emu.frame();
    for (int y = 0; y < Nes_Emu::image_height; ++y)
        for (int x = 0; x < Nes_Emu::image_width; ++x) {
            const Nes_Emu::rgb_t& c = Nes_Emu::nes_colors[fr.palette[fr.pixels[y * fr.pitch + x]] & 511];
            fputc(c.red, to); fputc(c.green, to); fputc(c.blue, to);
        }
}

int main(int argc, char** argv) {
    const bool all = argc > 1 && !strcmp(argv[1], "-a");
    if (all) { --argc; ++argv; }
    if (argc < 4) { fprintf(stderr, "usage: qnhost [-a] ROM FRAMES OUT [FROM:TO:BITS...]\n"); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    std::vector<unsigned char> rom;
    for (int c; (c = fgetc(f)) != EOF;) rom.push_back((unsigned char)c);
    fclose(f);
    const int frames = atoi(argv[2]);
    struct Hold { int from, to, bits; };
    std::vector<Hold> pad;
    for (int i = 4; i < argc; ++i) {
        Hold h{};
        if (sscanf(argv[i], "%d:%d:%x", &h.from, &h.to, &h.bits) != 3) { fprintf(stderr, "bad pad %s\n", argv[i]); return 2; }
        pad.push_back(h);
    }

    Nes_Emu* emu = new Nes_Emu;
    Nes_Buffer* sound = new Nes_Buffer;
    if (const char* e = emu->set_sample_rate(48000, sound)) { fprintf(stderr, "%s\n", e); return 1; }
    emu->set_equalizer(Nes_Emu::nes_eq);
    emu->set_palette_range(0);
    Mem_File_Reader r(rom.data(), long(rom.size()));
    if (const char* e = emu->load_ines(Auto_File_Reader(r))) { fprintf(stderr, "%s\n", e); return 1; }
    FrameClock<Nes_Buffer> clk(*sound);
    std::vector<unsigned char> pixels(Nes_Emu::buffer_width * emu->buffer_height());
    emu->set_pixels(pixels.data(), Nes_Emu::buffer_width);

    std::string out = argv[3];
    FILE* raw = fopen((out + ".raw").c_str(), "wb");
    FILE* rgb = all ? fopen((out + ".rgb").c_str(), "wb") : nullptr;
    short samples[2048];
    long total = 0, lo = 1 << 30, hi = 0, blo = 0, bhi = 0;
    for (int n = 0; n < frames; ++n) {
        int bits = 0;
        for (const Hold& h : pad) if (n >= h.from && n < h.to) bits |= h.bits;
        emu->emulate_frame(bits, 0);
        const long k = emu->read_samples(samples, 2048);
        fwrite(samples, sizeof(short), size_t(k), raw);
        if (rgb) picture(*emu, rgb);
        total += k; if (k < lo) lo = k; if (k > hi) hi = k;
        clk.frame(k, 800);
        if (clk.balance() < blo) blo = clk.balance();
        if (clk.balance() > bhi) bhi = clk.balance();
    }
    fclose(raw);
    if (rgb) fclose(rgb);
    FILE* ppm = fopen((out + ".ppm").c_str(), "wb");
    fprintf(ppm, "P6\n%d %d\n255\n", int(Nes_Emu::image_width), int(Nes_Emu::image_height));
    picture(*emu, ppm);
    fclose(ppm);
    printf("%d frames, %ld samples (%ld..%ld a frame, %.3f average; balance %ld..%ld)\n", frames, total, lo, hi,
           double(total) / frames, blo, bhi);
    return 0;
}
