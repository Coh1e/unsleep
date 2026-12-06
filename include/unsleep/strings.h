#ifndef UNSLEEP_STRINGS_H
#define UNSLEEP_STRINGS_H

/* Bounded text helpers.
 *
 * Everything that formats or copies into a fixed buffer goes through this
 * module, so the strsafe worker functions are compiled exactly once (MinGW's
 * strsafe.h does not make them static, and two translation units that include
 * it fail to link). Each helper always terminates the destination and never
 * writes past it; the return value is 1 on success and 0 when the text did not
 * fit.
 *
 * C89 only: the variadic functions are C89, only the macros would be C99.
 */

#include <stddef.h>

int unsleep_fmt_w(wchar_t *destination, size_t capacity, const wchar_t *format, ...);
int unsleep_fmt_a(char *destination, size_t capacity, const char *format, ...);
int unsleep_copy_w(wchar_t *destination, size_t capacity, const wchar_t *source);
int unsleep_copy_a(char *destination, size_t capacity, const char *source);
int unsleep_append_w(wchar_t *destination, size_t capacity, const wchar_t *source);

#endif /* UNSLEEP_STRINGS_H */
