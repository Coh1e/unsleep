#include "unsleep/text.h"

#include <stddef.h>
#include <wchar.h>

#include "unsleep/strings.h"

/* Widest line assembled here before it is handed back. The adapter keeps the
 * same size for its tooltip buffer. */
#define U_TEXT 512

/* Every user-visible string the model owns lives here: the status line, the
 * tray tooltip and the name tables. Keeping them out of the Windows adapter is
 * what makes them testable without a tray. */

/* --- names --------------------------------------------------------------- */

static const wchar_t *target_name(unsleep_request_target target)
{
    return target == UNSLEEP_TARGET_DISPLAY ? L"屏幕" : L"系统";
}

const wchar_t *unsleep_duration_name(unsleep_duration duration)
{
    switch (duration) {
    case UNSLEEP_DURATION_UNLIMITED: return L"不限时";
    case UNSLEEP_DURATION_MINUTES_30: return L"30 分钟";
    case UNSLEEP_DURATION_HOURS_1: return L"1 小时";
    case UNSLEEP_DURATION_HOURS_2: return L"2 小时";
    }
    return L"不限时";
}

const wchar_t *unsleep_stop_reason_name(unsleep_stop_reason reason)
{
    switch (reason) {
    case UNSLEEP_STOP_NONE: return L"none";
    case UNSLEEP_STOP_MANUAL: return L"manual";
    case UNSLEEP_STOP_EXPIRED: return L"expired";
    case UNSLEEP_STOP_REQUEST_FAILED: return L"request_failed";
    case UNSLEEP_STOP_BATTERY_UNKNOWN: return L"battery_unknown";
    case UNSLEEP_STOP_LOW_BATTERY: return L"low_battery";
    case UNSLEEP_STOP_SLEEP: return L"sleep";
    }
    return L"none";
}

/* --- public: text -------------------------------------------------------- */

static void remaining_text(const unsleep_model *model, wchar_t *out, size_t capacity)
{
    unsigned long seconds;

    if (!unsleep_model_remaining_time(model, &seconds)) {
        (void)unsleep_copy_w(out, capacity, L"不限时");
        return;
    }
    if (seconds >= 60UL) {
        (void)unsleep_fmt_w(out, capacity, L"剩余 %lu 分 %lu 秒", seconds / 60UL, seconds % 60UL);
    } else {
        (void)unsleep_fmt_w(out, capacity, L"剩余 %lu 秒", seconds);
    }
}

int unsleep_model_status_text(const unsleep_model *model, wchar_t *out, size_t capacity)
{
    wchar_t text[UNSLEEP_STATUS_CAPACITY];
    wchar_t remaining[64];
    int result;

    if (out == NULL || capacity == 0) return 0;

    if (model->running) {
        remaining_text(model, remaining, sizeof remaining / sizeof remaining[0]);
        if (!model->confirmed) {
            result = unsleep_copy_w(text, UNSLEEP_STATUS_CAPACITY,
                                    model->display_selected ? L"正在请求防休眠与屏幕常亮…"
                                                            : L"正在请求防休眠…");
        } else if (!model->display_selected) {
            result = unsleep_fmt_w(text, UNSLEEP_STATUS_CAPACITY,
                                      L"防休眠运行中（系统已接受请求，允许息屏，%ls）", remaining);
        } else if (model->session_state == UNSLEEP_SESSION_UNKNOWN) {
            result = unsleep_fmt_w(
                text, UNSLEEP_STATUS_CAPACITY,
                L"防休眠运行中（系统已接受请求，锁定状态未知，屏幕常亮已暂缓，%ls）", remaining);
        } else if (model->session_state == UNSLEEP_SESSION_LOCKED) {
            result = unsleep_fmt_w(
                text, UNSLEEP_STATUS_CAPACITY,
                L"防休眠运行中（系统已接受请求，锁屏期间已释放屏幕请求，解锁后恢复，%ls）", remaining);
        } else if (model->display_confirmed) {
            result = unsleep_fmt_w(text, UNSLEEP_STATUS_CAPACITY,
                                      L"防休眠运行中（系统及屏幕请求已接受，%ls）", remaining);
        } else {
            result = unsleep_fmt_w(
                text, UNSLEEP_STATUS_CAPACITY,
                L"防休眠运行中（系统已接受请求，正在请求屏幕常亮…，%ls）", remaining);
        }
    } else {
        switch (model->reason) {
        case UNSLEEP_STOP_MANUAL:
            result = unsleep_copy_w(text, UNSLEEP_STATUS_CAPACITY, L"已停止（手动停止）");
            break;
        case UNSLEEP_STOP_EXPIRED:
            result = unsleep_copy_w(text, UNSLEEP_STATUS_CAPACITY, L"已停止（持续时间到期）");
            break;
        case UNSLEEP_STOP_LOW_BATTERY:
            result = unsleep_fmt_w(text, UNSLEEP_STATUS_CAPACITY, L"已停止（电量不高于 %d%%）",
                                      model->threshold);
            break;
        case UNSLEEP_STOP_BATTERY_UNKNOWN:
            result = unsleep_copy_w(text, UNSLEEP_STATUS_CAPACITY, L"已停止（电池状态未知）");
            break;
        case UNSLEEP_STOP_REQUEST_FAILED:
            if (model->last_error != 0) {
                result = unsleep_fmt_w(text, UNSLEEP_STATUS_CAPACITY, L"已停止（%ls请求失败，错误 %d）",
                                          target_name(model->failed_request), model->last_error);
            } else {
                result = unsleep_fmt_w(text, UNSLEEP_STATUS_CAPACITY, L"已停止（%ls请求失败）",
                                          target_name(model->failed_request));
            }
            break;
        case UNSLEEP_STOP_SLEEP:
            result = unsleep_copy_w(text, UNSLEEP_STATUS_CAPACITY, L"已停止（系统睡眠）");
            break;
        case UNSLEEP_STOP_NONE:
        default:
            result = unsleep_copy_w(text, UNSLEEP_STATUS_CAPACITY, L"已停止");
            break;
        }
    }

    /* Suffixes are appended in the product order: system, display, settings. */
    if (model->release_unconfirmed) {
        result = unsleep_append_w(text, UNSLEEP_STATUS_CAPACITY, L"；系统请求释放未确认");
    }
    if (model->display_release_unconfirmed) {
        result = unsleep_append_w(text, UNSLEEP_STATUS_CAPACITY, L"；屏幕请求释放未确认");
    }
    if (!model->threshold_persisted) {
        result = unsleep_append_w(text, UNSLEEP_STATUS_CAPACITY, L"；电池阈值设置未保存");
    }

    if (wcslen(text) + 1 > capacity) {
        (void)unsleep_copy_w(out, capacity, text);
        return 0;
    }
    /* text is sized for the longest product message, so only the caller's
     * buffer can be too small; the final copy is the one that can truncate. */
    result = unsleep_copy_w(out, capacity, text);
    return !(result) ? 0 : 1;
}

/* --- tooltip ------------------------------------------------------------- */


/* --- tooltip ------------------------------------------------------------- */

static const wchar_t *short_duration_name(unsleep_duration duration)
{
    switch (duration) {
    case UNSLEEP_DURATION_UNLIMITED: return L"不限时";
    case UNSLEEP_DURATION_MINUTES_30: return L"30分";
    case UNSLEEP_DURATION_HOURS_1: return L"1小时";
    case UNSLEEP_DURATION_HOURS_2: return L"2小时";
    }
    return L"不限时";
}

/* "时长 2小时 剩余 1 小时 59 分". Remaining time is coalesced to minutes: a
 * per-second tooltip refreshed every 500 ms is noise, and the exact instant is
 * not part of the product's promise. */
static void duration_field(const unsleep_model *model, wchar_t *out, size_t capacity)
{
    const wchar_t *name = short_duration_name(unsleep_model_duration(model));
    unsigned long total;

    if (!unsleep_model_remaining_time(model, &total)) {
        (void)unsleep_fmt_w(out, capacity, L"时长 %ls", name);
        return;
    }
    if (total >= 3600UL) {
        (void)unsleep_fmt_w(out, capacity, L"时长 %ls 剩余 %lu 小时 %lu 分", name, total / 3600UL,
                               (total % 3600UL) / 60UL);
        return;
    }
    if (total >= 60UL) {
        (void)unsleep_fmt_w(out, capacity, L"时长 %ls 剩余 %lu 分", name, total / 60UL);
        return;
    }
    (void)unsleep_fmt_w(out, capacity, L"时长 %ls 剩余 %lu 秒", name, total);
}

/* "屏幕常亮:开" / "屏幕常亮:锁屏暂缓" / "屏幕常亮:请求中" / "屏幕常亮:关".
 * The deferred wording is used whenever the selection exists but the display
 * request is not in force, so the tooltip never claims a request the system is
 * not actually receiving. */
static void screen_field(const unsleep_model *model, wchar_t *out, size_t capacity)
{
    if (!unsleep_model_running(model) || !unsleep_model_display_selected(model)) {
        (void)unsleep_copy_w(out, capacity, L"屏幕常亮:关");
        return;
    }
    if (unsleep_model_display_confirmed(model)) {
        (void)unsleep_copy_w(out, capacity, L"屏幕常亮:开");
        return;
    }
    if (unsleep_model_session_state(model) == UNSLEEP_SESSION_UNLOCKED) {
        (void)unsleep_copy_w(out, capacity, L"屏幕常亮:请求中");
        return;
    }
    (void)unsleep_copy_w(out, capacity, L"屏幕常亮:锁屏暂缓");
}

/* Appends " · field" when the result still fits the budget. Fields are never
 * truncated in the middle: a field that does not fit is dropped whole. */
static void append_field(wchar_t *text, size_t capacity, size_t limit, const wchar_t *field)
{
    wchar_t candidate[U_TEXT];

    if (field[0] == L'\0') return;
    if (!(unsleep_fmt_w(candidate, sizeof candidate / sizeof candidate[0], L"%ls · %ls", text,
                                field))) {
        return;
    }
    if (wcslen(candidate) <= limit) (void)unsleep_copy_w(text, capacity, candidate);
}

/* `limit` is the maximum number of wide characters the caller can store,
 * excluding the terminator; it is a parameter so the real 127-character budget
 * can be exercised without a tray. */
int unsleep_model_tooltip_text(const unsleep_model *model, size_t limit, int suspend_subscribed,
                            wchar_t *out, size_t capacity)
{
    wchar_t text[U_TEXT];
    wchar_t field[U_TEXT];
    wchar_t status[UNSLEEP_STATUS_CAPACITY];

    (void)unsleep_model_status_text(model, status, sizeof status / sizeof status[0]);
    (void)unsleep_fmt_w(text, sizeof text / sizeof text[0], L"Unsleep · %ls", status);

    /* Selected options: battery threshold always, because it stays editable
     * while stopped, then the two per-session selections. */
    (void)unsleep_fmt_w(field, sizeof field / sizeof field[0], L"电池 %d%%", unsleep_model_threshold(model));
    append_field(text, sizeof text / sizeof text[0], limit, field);
    duration_field(model, field, sizeof field / sizeof field[0]);
    append_field(text, sizeof text / sizeof text[0], limit, field);
    screen_field(model, field, sizeof field / sizeof field[0]);
    append_field(text, sizeof text / sizeof text[0], limit, field);

    /* Secondary flags, in the order the model reports them. */
    if (!unsleep_model_threshold_persisted(model)) {
        append_field(text, sizeof text / sizeof text[0], limit, L"设置未保存");
    }
    if (unsleep_model_release_unconfirmed(model)) {
        append_field(text, sizeof text / sizeof text[0], limit, L"释放未确认");
    }
    if (unsleep_model_display_release_unconfirmed(model)) {
        append_field(text, sizeof text / sizeof text[0], limit, L"屏幕释放未确认");
    }
    /* The device limit, stated as a limit: without the subscription this build
     * cannot observe a Modern Standby transition, so a running session may
     * survive sleep. */
    if (unsleep_model_running(model) && !suspend_subscribed) {
        append_field(text, sizeof text / sizeof text[0], limit, L"睡眠通知未订阅");
    }
    return unsleep_copy_w(out, capacity, text);
}

/* Which configuration badges the icon carries. Only selections that belong to
 * the current running session are marked; a stop clears them all. */
int unsleep_model_icon_badges(const unsleep_model *model)
{
    unsigned badges = 0;

    if (!unsleep_model_running(model)) return 0;
    if (unsleep_model_display_selected(model)) {
        badges |= unsleep_model_display_confirmed(model) ? 1U : 2U;
    }
    if (unsleep_model_duration(model) != UNSLEEP_DURATION_UNLIMITED) badges |= 4U;
    return (int)badges;
}

/* Maps the badge combination onto the running-icon tables. A combination with
 * both the deferred and the accepted screen mark collapses onto the paused
 * entry: a request that is merely remembered must never look accepted. */
int unsleep_model_icon_slot(const unsleep_model *model)
{
    switch (unsleep_model_icon_badges(model)) {
    case 0: return 0;
    case 1: return 1;
    case 2: return 2;
    case 4: return 3;
    case 5: return 4;
    default: return 5;
    }
}