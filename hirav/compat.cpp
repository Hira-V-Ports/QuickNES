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

// 64-bit division, as zar.lib has it (user/lib/zar.cpp): libgcc's reads a table
// (__clz_tab) by ABSOLUTE address, which hvlink refuses in a module the loader
// moves. Only setup divides this wide -- Blip_Buffer's rate and volume factors --
// and the app's report, so shift and subtract is plenty, with the hardware's
// 32-bit divide when both halves fit.
unsigned long long __udivdi3(unsigned long long n, unsigned long long d) {
    if (!d) return ~0ull;
    if (!(n >> 32) && !(d >> 32)) return unsigned(n) / unsigned(d);
    unsigned long long q = 0, r = 0;
    for (int i = 63; i >= 0; --i) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) { r -= d; q |= 1ull << i; }
    }
    return q;
}
unsigned long long __umoddi3(unsigned long long n, unsigned long long d) { return n - __udivdi3(n, d) * d; }
long long __divdi3(long long n, long long d) {
    const bool neg = (n < 0) != (d < 0);
    const unsigned long long q = __udivdi3(n < 0 ? 0ull - (unsigned long long)n : (unsigned long long)n,
                                           d < 0 ? 0ull - (unsigned long long)d : (unsigned long long)d);
    return neg ? -(long long)q : (long long)q;
}
long long __moddi3(long long n, long long d) { return n - __divdi3(n, d) * d; }

}  // extern "C"
