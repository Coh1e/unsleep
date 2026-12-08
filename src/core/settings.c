#include "unsleep/settings.h"

#include <string.h>
#include <wchar.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define UNSLEEP_KEY_PREFIX "threshold="
/* Matches the old reader: a file of more than 64 bytes is malformed, not big. */
#define UNSLEEP_MAX_FILE_BYTES 64

const wchar_t unsleep_settings_file_name[] = L"unsleep.settings";

static const int u_thresholds[UNSLEEP_THRESHOLD_COUNT] = {10, 20, 30};
static const char *const u_threshold_digits[UNSLEEP_THRESHOLD_COUNT] = {"10", "20", "30"};

const int *unsleep_battery_thresholds(void) { return u_thresholds; }

int unsleep_battery_threshold_count(void) { return UNSLEEP_THRESHOLD_COUNT; }

int unsleep_is_valid_threshold(int percent)
{
    int i;
    for (i = 0; i < UNSLEEP_THRESHOLD_COUNT; i++) {
        if (u_thresholds[i] == percent) return 1;
    }
    return 0;
}

int unsleep_parse_threshold(const char *text, size_t length, int *percent)
{
    size_t consumed;
    size_t remaining;
    size_t prefix_length;
    int i;

    if (text == NULL || percent == NULL) return 0;

    /* The minimal format is one line with an optional LF or CRLF terminator. */
    consumed = length;
    if (consumed > 0 && text[consumed - 1] == '\n') consumed--;
    if (consumed > 0 && text[consumed - 1] == '\r') consumed--;

    prefix_length = sizeof(UNSLEEP_KEY_PREFIX) - 1;
    if (consumed < prefix_length) return 0;
    if (memcmp(text, UNSLEEP_KEY_PREFIX, prefix_length) != 0) return 0;

    remaining = consumed - prefix_length;
    for (i = 0; i < UNSLEEP_THRESHOLD_COUNT; i++) {
        /* Compare the digits byte for byte: strtol would accept "030" and
           leading spaces, which the format deliberately rejects. */
        if (remaining == strlen(u_threshold_digits[i]) &&
            memcmp(text + prefix_length, u_threshold_digits[i], remaining) == 0) {
            *percent = u_thresholds[i];
            return 1;
        }
    }
    return 0;
}

int unsleep_format_threshold(int percent, char *buffer, size_t size)
{
    size_t prefix_length;
    size_t digits_length;
    size_t needed;
    int i;

    if (buffer == NULL) return 0;
    prefix_length = sizeof(UNSLEEP_KEY_PREFIX) - 1;
    for (i = 0; i < UNSLEEP_THRESHOLD_COUNT; i++) {
        if (u_thresholds[i] != percent) continue;
        digits_length = strlen(u_threshold_digits[i]);
        /* prefix + digits + newline + terminating NUL. */
        needed = prefix_length + digits_length + 2;
        if (size < needed) return 0;
        memcpy(buffer, UNSLEEP_KEY_PREFIX, prefix_length);
        memcpy(buffer + prefix_length, u_threshold_digits[i], digits_length);
        buffer[prefix_length + digits_length] = '\n';
        buffer[prefix_length + digits_length + 1] = '\0';
        return 1;
    }
    return 0;
}

unsleep_threshold_load unsleep_load_threshold(const wchar_t *file)
{
    unsleep_threshold_load result;
    DWORD attributes;
    HANDLE handle;
    DWORD total;
    char text[UNSLEEP_MAX_FILE_BYTES + 1];

    result.threshold = UNSLEEP_DEFAULT_THRESHOLD;
    result.status = UNSLEEP_THRESHOLD_READ_FAILED;

    if (file == NULL || file[0] == L'\0') return result;

    attributes = GetFileAttributesW(file);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD error = GetLastError();
        /* An absent file is the normal first run; anything else is a failure. */
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            result.status = UNSLEEP_THRESHOLD_MISSING;
        }
        return result;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return result;

    handle = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) return result;

    /* One read is enough: the file is either shorter than the cap or malformed. */
    total = 0;
    if (!ReadFile(handle, text, (DWORD)sizeof text, &total, NULL)) {
        CloseHandle(handle);
        return result;
    }
    CloseHandle(handle);

    if (total > UNSLEEP_MAX_FILE_BYTES) {
        result.status = UNSLEEP_THRESHOLD_INVALID;
        return result;
    }
    if (unsleep_parse_threshold(text, (size_t)total, &result.threshold)) {
        result.status = UNSLEEP_THRESHOLD_LOADED;
    } else {
        result.status = UNSLEEP_THRESHOLD_INVALID;
    }
    return result;
}

unsleep_threshold_save_status unsleep_save_threshold(const wchar_t *file, int percent)
{
    char text[32];
    size_t length;
    HANDLE handle;
    DWORD written;
    DWORD expected;

    if (!unsleep_is_valid_threshold(percent)) return UNSLEEP_THRESHOLD_INVALID_VALUE;
    if (file == NULL || file[0] == L'\0') return UNSLEEP_THRESHOLD_WRITE_FAILED;
    if (!unsleep_format_threshold(percent, text, sizeof text)) return UNSLEEP_THRESHOLD_WRITE_FAILED;

    length = strlen(text);
    expected = (DWORD)length;

    /* CREATE_ALWAYS fails on a read-only file and on a directory, which is how
       both write failures surface; the previous value survives either way. */
    handle = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) return UNSLEEP_THRESHOLD_WRITE_FAILED;

    written = 0;
    if (!WriteFile(handle, text, expected, &written, NULL) || written != expected) {
        CloseHandle(handle);
        return UNSLEEP_THRESHOLD_WRITE_FAILED;
    }
    if (!FlushFileBuffers(handle)) {
        CloseHandle(handle);
        return UNSLEEP_THRESHOLD_WRITE_FAILED;
    }
    CloseHandle(handle);
    return UNSLEEP_THRESHOLD_SAVED;
}

int unsleep_settings_path_for(const wchar_t *executable, wchar_t *buffer, size_t capacity)
{
    size_t length;
    size_t cut;
    size_t name_length;
    size_t i;

    if (executable == NULL || buffer == NULL || capacity == 0) return 0;

    length = wcslen(executable);
    /* cut is the index just after the last separator, or 0 when there is none. */
    cut = 0;
    for (i = length; i > 0; i--) {
        if (executable[i - 1] == L'\\' || executable[i - 1] == L'/') {
            cut = i;
            break;
        }
    }
    name_length = wcslen(unsleep_settings_file_name);
    if (cut + name_length + 1 > capacity) return 0;

    if (cut > 0) memcpy(buffer, executable, cut * sizeof(wchar_t));
    memcpy(buffer + cut, unsleep_settings_file_name, (name_length + 1) * sizeof(wchar_t));
    return 1;
}
