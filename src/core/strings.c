#include "unsleep/strings.h"

#include <stdarg.h>
#include <wchar.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <strsafe.h>

int unsleep_fmt_w(wchar_t *destination, size_t capacity, const wchar_t *format, ...)
{
    va_list arguments;
    HRESULT result;

    va_start(arguments, format);
    result = StringCchVPrintfW(destination, capacity, format, arguments);
    va_end(arguments);
    return SUCCEEDED(result) ? 1 : 0;
}

int unsleep_fmt_a(char *destination, size_t capacity, const char *format, ...)
{
    va_list arguments;
    HRESULT result;

    va_start(arguments, format);
    result = StringCchVPrintfA(destination, capacity, format, arguments);
    va_end(arguments);
    return SUCCEEDED(result) ? 1 : 0;
}

int unsleep_copy_w(wchar_t *destination, size_t capacity, const wchar_t *source)
{
    HRESULT result;

    if (capacity == 0) return 0;
    result = StringCchCopyNW(destination, capacity, source, capacity - 1);
    return SUCCEEDED(result) ? 1 : 0;
}

int unsleep_copy_a(char *destination, size_t capacity, const char *source)
{
    HRESULT result;

    if (capacity == 0) return 0;
    result = StringCchCopyNA(destination, capacity, source, capacity - 1);
    return SUCCEEDED(result) ? 1 : 0;
}

int unsleep_append_w(wchar_t *destination, size_t capacity, const wchar_t *source)
{
    size_t length;

    length = wcslen(destination);
    if (length + 1 >= capacity) return 0;
    return unsleep_copy_w(destination + length, capacity - length, source);
}
