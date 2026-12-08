#ifndef UNSLEEP_TEXT_H
#define UNSLEEP_TEXT_H

#include <stddef.h>
#include <wchar.h>

#include "unsleep/core.h"

/* Presentation the model owns: the status sentence, the tray tooltip and the
 * name tables. Everything here is Win32-free, so a test can exercise the real
 * 127-character tooltip budget without a tray. */

const wchar_t *unsleep_duration_name(unsleep_duration duration);
const wchar_t *unsleep_stop_reason_name(unsleep_stop_reason reason);

/* One-line state sentence, e.g. "防休眠运行中（…，剩余 3 分 12 秒）". */
int unsleep_model_status_text(const unsleep_model *model, wchar_t *out, size_t capacity);

/* Composes the tray tooltip. `limit` is the caller's wide-character budget
 * excluding the terminator; `suspend_subscribed` is zero when the build could
 * not subscribe to sleep notifications, which the tooltip then states as a
 * limitation of this run. */
int unsleep_model_tooltip_text(const unsleep_model *model, size_t limit, int suspend_subscribed,
                               wchar_t *out, size_t capacity);

/* Index into the running-icon tables: 0 none, 1 screen, 2 paused, 3 duration,
 * 4 screen+duration, 5 paused+duration. The deferred mark wins over the
 * accepted one, so a paused request never looks in force. */
int unsleep_model_icon_slot(const unsleep_model *model);

/* Badge bits behind that choice: 1 screen accepted, 2 screen deferred,
 * 4 finite duration. The adapter logs them so a verifier can compare the bits
 * with the model state. */
int unsleep_model_icon_badges(const unsleep_model *model);

#endif
