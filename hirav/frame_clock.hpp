// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
#pragma once
// frame_clock.hpp -- exactly `per` samples a frame from QuickNES's sound, on
// average and for good (Hira-V; not part of QuickNES). Shared by the app
// (quicknes.cpp) and its host reference (host/qnhost.cpp), so the two make the
// same samples.
//
// The display runs at 60.000 Hz and the Audio Service takes exactly 800 samples
// (48 kHz) every display frame; the NES makes 60.0988 frames a second. To run
// one NES frame per display frame the sound must come out at exactly 800 a
// frame -- and no fixed clock rate gives that:
//
//   - a frame is 29780.5 CPU cycles with rendering on (the odd frame's short
//     scanline), 29780.667 with it off, so the count depends on the game; and
//   - Blip_Buffer turns rate / clock into a 16-bit fixed-point factor
//     (round(48000 * 2^16 / clock)), so the nearest factors are 1760 (799.77
//     samples a 29780.5-cycle frame) and 1761 (800.24): neither is 800.
//
// So the clock is steered: a running balance of samples made minus `per` a
// frame, and each frame the factor that brings it back toward zero. The
// balance stays within about a sample of zero, so the emulation never drifts a
// frame from the display, whatever the game does; the pitch moves between the
// two factors, 0.057% apart (a cent), which nobody hears. Everything else in the
// core -- the CPU, the APU, the picture -- runs on its own cycle counts and never
// sees this: only where the sound buffer samples them moves.
template <class Buffer>
class FrameClock {
public:
    // Blip_Buffer's factor 1761 and 1760 at 48 kHz.
    static constexpr long kRate = 48000;
    static constexpr long kMore = 1786830;   // 800.24 samples a 29780.5-cycle frame
    static constexpr long kFewer = 1787345;  // 799.77

    explicit FrameClock(Buffer& b) : buf_(b) { buf_.clock_rate(kMore); }

    // After each frame: `made` samples came out of it; `per` is what one frame owes.
    void frame(long made, long per) {
        balance_ += made - per;
        const bool more = balance_ < 0;
        if (more != more_) { buf_.clock_rate(more ? kMore : kFewer); more_ = more; }
    }
    long balance() const { return balance_; }

private:
    Buffer& buf_;
    long balance_ = 0;
    bool more_ = true;
};
