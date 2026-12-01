// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// compat.cpp -- the few C library functions QuickNES's core (nes_emu/) calls
// that libu does not supply (Hira-V; not part of QuickNES).
//
// The core is ordinary hosted C++ -- it includes <stdlib.h>, <string.h> and
// <stdio.h> -- so it is compiled against newlib's HEADERS, but no newlib code is
// linked: the heap and mem* come from libu (umalloc.cpp, libu.cpp), operator
// new/delete from umalloc.cpp, __cxa_pure_virtual from libu.cpp, and the rest
// from here. Built with -fno-builtin, so these loops stay loops rather than
// becoming calls to themselves.
//
// No floating point is needed either: libretro's core bakes the Blip_Buffer
// synthesis kernels (blip_kernels.h, from tools/gen_blip_kernels.cpp) and the
// YM2413's tables (emu2413_tables.h), so nothing calls sin, cos, pow or log10.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/reent.h>

extern "C" {

size_t strlen(const char* s) {
    const char* p = s;
    while (*p) ++p;
    return size_t(p - s);
}

char* strchr(const char* s, int c) {
    for (;; ++s) {
        if (*s == char(c)) return const_cast<char*>(s);
        if (!*s) return nullptr;
    }
}

int toupper(int c) { return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c; }

// Nes_Mapper::create says "Could not find mapper..." on stderr; the app says why
// itself (load_ines's error), so this is dropped. stderr is newlib's
// _impure_ptr->_stderr, read before the call: it must point at something.
int fprintf(FILE*, const char*, ...) { return 0; }
static struct _reent s_reent;
struct _reent* _impure_ptr = &s_reent;

// 64-bit division (__udivdi3 and its kin): user/div64.cpp, linked into every program.

}  // extern "C"
