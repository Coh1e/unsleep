#include "test_harness.h"
#include "unsleep/settings.h"

#include <string.h>
#include <wchar.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#ifndef UNSLEEP_TEST_TMP_DIR
#error "UNSLEEP_TEST_TMP_DIR must be defined"
#endif

#define U_PATH_CAPACITY 512

/* --- fixtures ------------------------------------------------------------ */

static int wide_equal(const wchar_t *left, const wchar_t *right)
{
    return wcscmp(left, right) == 0;
}

static int path_join(const wchar_t *directory, const wchar_t *name, wchar_t *out, size_t capacity)
{
    size_t directory_length;
    size_t name_length;

    directory_length = wcslen(directory);
    name_length = wcslen(name);
    if (directory_length + 1 + name_length + 1 > capacity) return 0;
    memcpy(out, directory, directory_length * sizeof(wchar_t));
    out[directory_length] = L'/';
    memcpy(out + directory_length + 1, name, (name_length + 1) * sizeof(wchar_t));
    return 1;
}

/* Creates every missing ancestor of path, so the test needs no pre-made tree. */
static int make_directory(const wchar_t *path)
{
    wchar_t partial[U_PATH_CAPACITY];
    size_t length;
    size_t i;

    length = wcslen(path);
    if (length + 1 > U_PATH_CAPACITY) return 0;
    memcpy(partial, path, (length + 1) * sizeof(wchar_t));

    for (i = 0; i <= length; i++) {
        int separator = partial[i] == L'/' || partial[i] == L'\\' || partial[i] == L'\0';
        if (!separator) continue;
        if (i == 0) continue;
        if (partial[i - 1] == L':') continue; /* drive root: nothing to create */
        {
            wchar_t saved = partial[i];
            partial[i] = L'\0';
            if (!CreateDirectoryW(partial, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return 0;
            partial[i] = saved;
        }
    }
    return 1;
}

static int write_bytes(const wchar_t *path, const char *data, size_t length)
{
    HANDLE handle;
    DWORD written;

    handle = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) return 0;
    written = 0;
    if (length > 0 &&
        (!WriteFile(handle, data, (DWORD)length, &written, NULL) || written != (DWORD)length)) {
        CloseHandle(handle);
        return 0;
    }
    CloseHandle(handle);
    return 1;
}

/* Returns the byte count, or (size_t)-1 when the file cannot be read. */
static size_t read_bytes(const wchar_t *path, char *buffer, size_t capacity)
{
    HANDLE handle;
    DWORD total;

    handle = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) return (size_t)-1;
    total = 0;
    if (!ReadFile(handle, buffer, (DWORD)capacity, &total, NULL)) {
        CloseHandle(handle);
        return (size_t)-1;
    }
    CloseHandle(handle);
    if ((size_t)total >= capacity) return (size_t)-1;
    buffer[total] = '\0';
    return (size_t)total;
}

static void delete_file(const wchar_t *path)
{
    (void)DeleteFileW(path);
}

static void delete_directory(const wchar_t *path)
{
    (void)RemoveDirectoryW(path);
}

static int parse(const char *text, int *percent)
{
    return unsleep_parse_threshold(text, strlen(text), percent);
}

/* --- C1: parsing and formatting ------------------------------------------ */

static void settings_parsing(void)
{
    int percent;

    percent = 0;
    CHECK(parse("threshold=10\n", &percent) == 1 && percent == 10);
    percent = 0;
    CHECK(parse("threshold=20", &percent) == 1 && percent == 20);
    percent = 0;
    CHECK(parse("threshold=30\r\n", &percent) == 1 && percent == 30);

    percent = 0;
    CHECK(parse("threshold=25\n", &percent) == 0 && percent == 0);
    CHECK(parse("threshold=0\n", &percent) == 0);
    CHECK(parse("threshold=100\n", &percent) == 0);
    CHECK(parse("threshold=\n", &percent) == 0);
    CHECK(parse("threshold=10\nextra\n", &percent) == 0);
    CHECK(parse("threshold=030\n", &percent) == 0);
    CHECK(parse("Threshold=30\n", &percent) == 0);
    CHECK(parse("30", &percent) == 0);
    CHECK(parse("", &percent) == 0);
    CHECK(parse("{\"threshold\":30}", &percent) == 0);

    /* An embedded NUL is text the format never produces. */
    CHECK(unsleep_parse_threshold("threshold=20\0x", 15, &percent) == 0);

    {
        char buffer[32];
        CHECK(unsleep_format_threshold(20, buffer, sizeof buffer) == 1);
        CHECK_MSG(strcmp(buffer, "threshold=20\n") == 0, "Format is the minimal line");
        CHECK(unsleep_format_threshold(25, buffer, sizeof buffer) == 0);
        CHECK(unsleep_format_threshold(20, buffer, 5) == 0);
    }

    CHECK(unsleep_is_valid_threshold(10));
    CHECK(unsleep_is_valid_threshold(20));
    CHECK(unsleep_is_valid_threshold(30));
    CHECK(!unsleep_is_valid_threshold(15));
    CHECK(!unsleep_is_valid_threshold(-1));
    CHECK(!unsleep_is_valid_threshold(31));
    CHECK(unsleep_battery_threshold_count() == 3);
    CHECK(unsleep_battery_thresholds()[0] == 10);
    CHECK(unsleep_battery_thresholds()[2] == 30);
}

/* --- C5/C1: file round trip, failure paths and the settings path ---------- */

static void settings_file_roundtrip(void)
{
    wchar_t directory[U_PATH_CAPACITY];
    wchar_t file[U_PATH_CAPACITY];
    wchar_t subdirectory[U_PATH_CAPACITY];
    char expected[32];
    char actual[64];
    unsleep_threshold_load loaded;
    size_t got;
    int index;

    CHECK(wcslen(UNSLEEP_TEST_TMP_DIR) + 1 <= U_PATH_CAPACITY);
    wcscpy(directory, UNSLEEP_TEST_TMP_DIR);
    CHECK(path_join(directory, L"unsleep.settings", file, U_PATH_CAPACITY));
    CHECK(path_join(directory, L"settings-directory", subdirectory, U_PATH_CAPACITY));

    delete_file(file);
    delete_directory(subdirectory);
    delete_directory(directory);
    CHECK_MSG(make_directory(directory), "Project-local settings test area can be created");
    CHECK_MSG(GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES,
              "Settings test area starts clean");

    loaded = unsleep_load_threshold(file);
    CHECK(loaded.status == UNSLEEP_THRESHOLD_MISSING);
    CHECK(loaded.threshold == UNSLEEP_DEFAULT_THRESHOLD);

    for (index = 0; index < unsleep_battery_threshold_count(); index++) {
        int threshold = unsleep_battery_thresholds()[index];
        CHECK(unsleep_save_threshold(file, threshold) == UNSLEEP_THRESHOLD_SAVED);
        CHECK(unsleep_format_threshold(threshold, expected, sizeof expected) == 1);
        got = read_bytes(file, actual, sizeof actual);
        CHECK_MSG(got == strlen(expected) && strcmp(actual, expected) == 0,
                  "Saved file uses the minimal format");
        loaded = unsleep_load_threshold(file);
        CHECK(loaded.status == UNSLEEP_THRESHOLD_LOADED);
        CHECK(loaded.threshold == threshold);
    }

    CHECK(unsleep_save_threshold(file, 25) == UNSLEEP_THRESHOLD_INVALID_VALUE);
    CHECK(unsleep_format_threshold(30, expected, sizeof expected) == 1);
    got = read_bytes(file, actual, sizeof actual);
    CHECK_MSG(got == strlen(expected) && strcmp(actual, expected) == 0,
              "Rejected save leaves the file untouched");

    {
        static const char *const malformed[] = {"threshold=25\n", "garbage\n", "",
                                                "threshold=20\nextra\n", "{\"threshold\":30}"};
        int count = (int)(sizeof malformed / sizeof malformed[0]);
        for (index = 0; index < count; index++) {
            CHECK(write_bytes(file, malformed[index], strlen(malformed[index])));
            loaded = unsleep_load_threshold(file);
            CHECK(loaded.status == UNSLEEP_THRESHOLD_INVALID);
            CHECK(loaded.threshold == UNSLEEP_DEFAULT_THRESHOLD);
        }
    }

    /* A directory where the file is expected is a read failure, not a miss. */
    CHECK(make_directory(subdirectory));
    loaded = unsleep_load_threshold(subdirectory);
    CHECK(loaded.status == UNSLEEP_THRESHOLD_READ_FAILED);
    CHECK(loaded.threshold == UNSLEEP_DEFAULT_THRESHOLD);
    CHECK(unsleep_save_threshold(subdirectory, 10) == UNSLEEP_THRESHOLD_WRITE_FAILED);

    /* Removing every write bit maps to FILE_ATTRIBUTE_READONLY on Windows. */
    CHECK(unsleep_save_threshold(file, 20) == UNSLEEP_THRESHOLD_SAVED);
    CHECK(SetFileAttributesW(file, FILE_ATTRIBUTE_READONLY) != 0);
    CHECK(unsleep_save_threshold(file, 30) == UNSLEEP_THRESHOLD_WRITE_FAILED);
    CHECK(unsleep_format_threshold(20, expected, sizeof expected) == 1);
    got = read_bytes(file, actual, sizeof actual);
    CHECK_MSG(got == strlen(expected) && strcmp(actual, expected) == 0,
              "Failed write leaves the previous value");
    CHECK(SetFileAttributesW(file, FILE_ATTRIBUTE_NORMAL) != 0);

    {
        wchar_t path[U_PATH_CAPACITY];
        CHECK(unsleep_settings_path_for(L"D:/Projects/unsleep/build-native/unsleep.exe", path,
                                        U_PATH_CAPACITY));
        CHECK(wide_equal(path, L"D:/Projects/unsleep/build-native/unsleep.settings"));
        CHECK(unsleep_settings_path_for(L"unsleep.exe", path, U_PATH_CAPACITY));
        CHECK(wide_equal(path, L"unsleep.settings"));
        CHECK(unsleep_settings_path_for(L"unsleep.exe", path, 5) == 0);
    }

    delete_file(file);
    delete_directory(subdirectory);
    delete_directory(directory);
}

int main(void)
{
    settings_parsing();
    settings_file_roundtrip();
    return u_report("settings");
}
