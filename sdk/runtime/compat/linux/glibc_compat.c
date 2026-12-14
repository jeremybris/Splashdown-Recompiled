// Linux: keeps the programs running on systems with an older C library than the one they were built on. A program
// built on a new glibc asks for the newest version of each function it uses; the few below would tie it to glibc 2.35
// to 2.43. Defined here, they bind to the versions every x86-64 glibc has, so the build needs glibc 2.34 only.
// No C library header is included: those would rename the very functions this file stands in for.
#include <stdarg.h>
#include <stddef.h>

#define OLD(ret, name, args) \
    extern ret old_##name args; \
    __asm__(".symver old_" #name "," #name "@GLIBC_2.2.5")

// Hidden: the executable exports its symbols to the game's code, and an exported "acosf" here would also answer the
// lookup for glibc's own, so the wrapper would call itself for ever.
#define HIDDEN __attribute__((visibility("hidden")))

OLD(float, sqrtf, (float));
OLD(float, acosf, (float));
OLD(float, asinf, (float));
OLD(float, atan2f, (float, float));
OLD(float, log10f, (float));
OLD(float, hypotf, (float, float));
OLD(float, fmodf, (float, float));
OLD(double, fmod, (double, double));

HIDDEN float sqrtf(float x) { return old_sqrtf(x); }
HIDDEN float acosf(float x) { return old_acosf(x); }
HIDDEN float asinf(float x) { return old_asinf(x); }
HIDDEN float atan2f(float y, float x) { return old_atan2f(y, x); }
HIDDEN float log10f(float x) { return old_log10f(x); }
HIDDEN float hypotf(float x, float y) { return old_hypotf(x, y); }
HIDDEN float fmodf(float x, float y) { return old_fmodf(x, y); }
HIDDEN double fmod(double x, double y) { return old_fmod(x, y); }

// the C23 number parsers (binary literals aside, the same as the classic ones) and scanf family
extern long c_strtol(const char*, char**, int) __asm__("strtol");
extern long long c_strtoll(const char*, char**, int) __asm__("strtoll");
extern unsigned long c_strtoul(const char*, char**, int) __asm__("strtoul");
extern unsigned long long c_strtoull(const char*, char**, int) __asm__("strtoull");
extern long c_wcstol(const wchar_t*, wchar_t**, int) __asm__("wcstol");
extern int c_vsscanf(const char*, const char*, va_list) __asm__("vsscanf");
extern int c_vfscanf(void*, const char*, va_list) __asm__("vfscanf");

long __isoc23_strtol(const char* s, char** end, int base) { return c_strtol(s, end, base); }
long long __isoc23_strtoll(const char* s, char** end, int base) { return c_strtoll(s, end, base); }
unsigned long __isoc23_strtoul(const char* s, char** end, int base) { return c_strtoul(s, end, base); }
unsigned long long __isoc23_strtoull(const char* s, char** end, int base) { return c_strtoull(s, end, base); }
long __isoc23_wcstol(const wchar_t* s, wchar_t** end, int base) { return c_wcstol(s, end, base); }
int __isoc23_vsscanf(const char* s, const char* format, va_list args) { return c_vsscanf(s, format, args); }
int __isoc23_sscanf(const char* s, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int n = c_vsscanf(s, format, args);
    va_end(args);
    return n;
}
int __isoc23_fscanf(void* file, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int n = c_vfscanf(file, format, args);
    va_end(args);
    return n;
}

// glibc 2.38's bounded string copies
size_t strlcpy(char* dst, const char* src, size_t size) {
    size_t n = 0;
    for (; src[n]; n++)
        if (n + 1 < size) dst[n] = src[n];
    if (size) dst[n < size ? n : size - 1] = 0;
    return n;
}
size_t strlcat(char* dst, const char* src, size_t size) {
    size_t have = 0;
    while (have < size && dst[have]) have++;
    if (have == size) {
        size_t n = 0;
        while (src[n]) n++;
        return size + n;
    }
    return have + strlcpy(dst + have, src, size - have);
}
size_t wcslcpy(wchar_t* dst, const wchar_t* src, size_t size) {
    size_t n = 0;
    for (; src[n]; n++)
        if (n + 1 < size) dst[n] = src[n];
    if (size) dst[n < size ? n : size - 1] = 0;
    return n;
}
size_t wcslcat(wchar_t* dst, const wchar_t* src, size_t size) {
    size_t have = 0;
    while (have < size && dst[have]) have++;
    if (have == size) {
        size_t n = 0;
        while (src[n]) n++;
        return size + n;
    }
    return have + wcslcpy(dst + have, src, size - have);
}

// glibc 2.36's random number, from the kernel's
extern long getrandom(void*, size_t, unsigned);
unsigned arc4random(void) {
    unsigned value = 0;
    if (getrandom(&value, sizeof(value), 0) != (long)sizeof(value)) value = 0x9E3779B9u;
    return value;
}
