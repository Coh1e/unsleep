#ifndef UNSLEEP_SETTINGS_H
#define UNSLEEP_SETTINGS_H

/* Battery-protection threshold persistence for Unsleep.
 *
 * Only the threshold is persisted, in a minimal file next to the executable.
 * The parser accepts exactly one "threshold=<10|20|30>" line, so a corrupted
 * or hand-edited file falls back to the product default instead of inventing
 * behaviour. File access lives here rather than in the core model.
 *
 * C89 only: no stdint.h, no stdbool.h, no long long, no designated
 * initializers, declarations at the top of a block, and block comments only:
 * GCC 15 rejects // outright under -std=c90.
 */

#include <stddef.h>

#define UNSLEEP_DEFAULT_THRESHOLD 20
#define UNSLEEP_THRESHOLD_COUNT 3

typedef enum unsleep_threshold_load_status {
    UNSLEEP_THRESHOLD_LOADED,
    UNSLEEP_THRESHOLD_MISSING,
    UNSLEEP_THRESHOLD_INVALID,
    UNSLEEP_THRESHOLD_READ_FAILED
} unsleep_threshold_load_status;

typedef enum unsleep_threshold_save_status {
    UNSLEEP_THRESHOLD_SAVED,
    UNSLEEP_THRESHOLD_INVALID_VALUE,
    UNSLEEP_THRESHOLD_WRITE_FAILED
} unsleep_threshold_save_status;

typedef struct unsleep_threshold_load {
    int threshold;
    unsleep_threshold_load_status status;
} unsleep_threshold_load;

/* The settings file name, without a directory. */
extern const wchar_t unsleep_settings_file_name[];

/* Returns 1 when percent is one of the three product thresholds. */
int unsleep_is_valid_threshold(int percent);

/* The supported thresholds, in ascending order, and their count. */
const int *unsleep_battery_thresholds(void);
int unsleep_battery_threshold_count(void);

/* Parses a whole file's text. Returns 1 and writes *percent when the text is
 * exactly one well-formed line; returns 0 for anything else. length is the
 * number of bytes read, so embedded NUL bytes stay invalid. */
int unsleep_parse_threshold(const char *text, size_t length, int *percent);

/* Writes "threshold=<value>\n" into buffer. Returns 1 on success, 0 when the
 * value is not a product threshold or the buffer is too small. */
int unsleep_format_threshold(int percent, char *buffer, size_t size);

/* Reads the stored threshold. A missing, unreadable, oversized or malformed
 * file is reported through status; threshold falls back to the default. */
unsleep_threshold_load unsleep_load_threshold(const wchar_t *file);

/* Writes the threshold. A rejected or failed write leaves the file untouched. */
unsleep_threshold_save_status unsleep_save_threshold(const wchar_t *file, int percent);

/* Builds the settings path next to executable into buffer. Returns 1 on
 * success, 0 when buffer is too small or an argument is missing. */
int unsleep_settings_path_for(const wchar_t *executable, wchar_t *buffer, size_t capacity);

#endif /* UNSLEEP_SETTINGS_H */
