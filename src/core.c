#include "unsleep/core.h"

#include <string.h>
#include <wchar.h>

#include "unsleep/strings.h"

/* Text formatting goes through strsafe (SPEC.md section 7, item 11): it always
 * terminates the buffer and never writes past it. It is a CRT wrapper, not a
 * Windows API, so the model stays free of OS calls. */

static const unsigned long u_minute_ms = 60UL * 1000UL;

/* Wrap-safe ordering on a 32-bit millisecond counter: the longest session is
 * 120 minutes, so the signed difference never approaches half the range. */
static int time_before(unsigned long left, unsigned long right)
{
    return (long)(left - right) < 0;
}

/* Saturating deadline arithmetic is unnecessary: a wrapped sum still compares
 * correctly with time_before, and every duration is far below 2^31 ms. */
static unsigned long time_add(unsigned long base, unsigned long delta)
{
    return base + delta;
}

static int percent_known(const unsleep_battery_sample *sample)
{
    return sample->percent_known && sample->percent >= 0 && sample->percent <= 100;
}

static int normalized_threshold(int percent)
{
    return unsleep_is_valid_threshold(percent) ? percent : UNSLEEP_DEFAULT_THRESHOLD;
}

static const wchar_t *target_name(unsleep_request_target target)
{
    return target == UNSLEEP_TARGET_DISPLAY ? L"屏幕" : L"系统";
}

/* Which stop reason wins when several conditions are observed in the same
 * handling cycle, per the product order: sleep/resume, low battery or unknown
 * battery, request failure, expiry, ordinary actions. */
static int reason_rank(unsleep_stop_reason reason)
{
    switch (reason) {
    case UNSLEEP_STOP_SLEEP: return 0;
    case UNSLEEP_STOP_LOW_BATTERY: return 1;
    case UNSLEEP_STOP_BATTERY_UNKNOWN: return 2;
    case UNSLEEP_STOP_REQUEST_FAILED: return 3;
    case UNSLEEP_STOP_EXPIRED: return 4;
    case UNSLEEP_STOP_MANUAL: return 5;
    case UNSLEEP_STOP_NONE: return 6;
    }
    return 6;
}

/* Ordinary actions are the least urgent stop requests; everything else outranks
 * an already-reached deadline and keeps its own reason. */
static int is_urgent(unsleep_stop_reason reason)
{
    return reason != UNSLEEP_STOP_MANUAL && reason != UNSLEEP_STOP_NONE;
}

static void push_action(unsleep_model *model, unsleep_action action)
{
    if (model->action_count >= UNSLEEP_ACTION_QUEUE_CAPACITY) return;
    model->actions[model->action_count] = action;
    model->action_count++;
}

static void push_notification(unsleep_model *model, const wchar_t *text)
{
    if (model->notification_count >= UNSLEEP_NOTIFICATION_COUNT) return;
    (void)unsleep_copy_w(model->notifications[model->notification_count], UNSLEEP_NOTIFICATION_CAPACITY,
                         text);
    model->notification_count++;
}

static void clear_actions(unsleep_model *model)
{
    model->action_count = 0;
}

/* --- public: duration helpers -------------------------------------------- */

int unsleep_is_valid_duration(unsleep_duration duration)
{
    switch (duration) {
    case UNSLEEP_DURATION_UNLIMITED:
    case UNSLEEP_DURATION_MINUTES_30:
    case UNSLEEP_DURATION_HOURS_1:
    case UNSLEEP_DURATION_HOURS_2:
        return 1;
    }
    return 0;
}

unsigned long unsleep_duration_length(unsleep_duration duration)
{
    switch (duration) {
    case UNSLEEP_DURATION_UNLIMITED: return 0;
    case UNSLEEP_DURATION_MINUTES_30: return 30UL * u_minute_ms;
    case UNSLEEP_DURATION_HOURS_1: return 60UL * u_minute_ms;
    case UNSLEEP_DURATION_HOURS_2: return 120UL * u_minute_ms;
    }
    return 0;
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

/* --- internal ------------------------------------------------------------ */

/* Conservative gate: run only with clear evidence that battery protection is
 * satisfied. A successful read that confirms AC power is sufficient on its
 * own; battery presence and charge do not need to be known while plugged in.
 * An absent battery is allowed, and an unplugged battery must report a known
 * charge above the threshold. Unknown data never fabricates a charge value. */
static int gate(const unsleep_model *model, const unsleep_battery_sample *sample,
                unsleep_stop_reason *reason)
{
    if (sample->read_failed) {
        *reason = UNSLEEP_STOP_BATTERY_UNKNOWN;
        return 1;
    }
    if (sample->ac == UNSLEEP_AC_PLUGGED) return 0;
    if (sample->presence == UNSLEEP_BATTERY_ABSENT) return 0;
    if (sample->ac == UNSLEEP_AC_UNKNOWN) {
        *reason = UNSLEEP_STOP_BATTERY_UNKNOWN;
        return 1;
    }
    if (!percent_known(sample)) {
        *reason = UNSLEEP_STOP_BATTERY_UNKNOWN;
        return 1;
    }
    if (sample->percent <= model->threshold) {
        *reason = UNSLEEP_STOP_LOW_BATTERY;
        return 1;
    }
    return 0;
}

/* Monotonic and order-insensitive: an out-of-order or stale reading can never
 * move the clock backwards. */
static void advance_time(unsleep_model *model)
{
    unsigned long reading;

    reading = model->clock(model->clock_context);
    if (time_before(model->now, reading)) model->now = reading;
}

static void clear_display_state(unsleep_model *model)
{
    model->display_selected = 0;
    model->display_confirmed = 0;
    model->display_pending = 0;
}

static void reset_notifications(unsleep_model *model)
{
    model->low_battery_notified = 0;
    model->unknown_notified = 0;
    model->fault_notified = 0;
}

static void notify_fault(unsleep_model *model, const wchar_t *message)
{
    if (model->fault_notified) return;
    model->fault_notified = 1;
    push_notification(model, message);
}

static void enter_stop(unsleep_model *model, unsleep_stop_reason reason, int was_running)
{
    model->running = 0;
    model->confirmed = 0;
    model->reason = reason;
    /* The deadline belongs to this session only; the selected duration stays
     * as the (disabled) menu state until the next start resets it. */
    model->has_deadline = 0;
    model->deadline = 0;
    clear_display_state(model);
    model->display_release_unconfirmed = 0;
    if (was_running) {
        /* Dropping a not-yet-applied request is safe: the release call also
         * clears any request the system may already hold. */
        clear_actions(model);
        push_action(model, UNSLEEP_ACTION_RELEASE);
    }
    switch (reason) {
    case UNSLEEP_STOP_LOW_BATTERY:
        if (!model->low_battery_notified) {
            model->low_battery_notified = 1;
            push_notification(model, was_running ? L"电量低，防休眠已停止" : L"电量低，防休眠未开启");
        }
        break;
    case UNSLEEP_STOP_BATTERY_UNKNOWN:
        if (!model->unknown_notified) {
            model->unknown_notified = 1;
            push_notification(model, L"电池状态未知，防休眠已停止");
        }
        break;
    default:
        /* Manual stops, sleep and request failures stay silent here; request
         * failures add their own one-time message. */
        break;
    }
}

static int expire_if_due(unsleep_model *model)
{
    if (!model->running || !model->has_deadline) return 0;
    if (time_before(model->now, model->deadline)) return 0;
    /* Expiry speaks for itself in the tooltip and is never announced. */
    enter_stop(model, UNSLEEP_STOP_EXPIRED, 1);
    return 1;
}

static void refresh_time(unsleep_model *model)
{
    advance_time(model);
    (void)expire_if_due(model);
}

/* --- public: lifecycle --------------------------------------------------- */

int unsleep_model_init(unsleep_model *model, int low_battery_threshold, unsleep_clock_fn clock,
                       void *clock_context)
{
    if (model == NULL || clock == NULL) return 0;

    memset(model, 0, sizeof *model);
    model->threshold = normalized_threshold(low_battery_threshold);
    model->threshold_persisted = 1;
    model->clock = clock;
    model->clock_context = clock_context;
    model->duration = UNSLEEP_DURATION_UNLIMITED;
    model->sample.presence = UNSLEEP_BATTERY_UNKNOWN;
    model->sample.ac = UNSLEEP_AC_UNKNOWN;
    model->sample.percent_known = 0;
    model->sample.percent = 0;
    model->sample.read_failed = 0;
    model->session_state = UNSLEEP_SESSION_UNKNOWN;
    model->reason = UNSLEEP_STOP_NONE;
    model->failed_request = UNSLEEP_TARGET_SYSTEM;
    model->now = clock(clock_context);
    return 1;
}

int unsleep_model_start(unsleep_model *model)
{
    unsleep_stop_reason reason;

    if (model->running) return 1;
    reset_notifications(model);
    if (gate(model, &model->sample, &reason)) {
        enter_stop(model, reason, 0);
        return 0;
    }
    advance_time(model);
    model->running = 1;
    model->confirmed = 0;
    model->release_unconfirmed = 0;
    /* Every start uses the product defaults: display may turn off, no limit. */
    clear_display_state(model);
    model->display_release_unconfirmed = 0;
    model->duration = UNSLEEP_DURATION_UNLIMITED;
    model->has_deadline = 0;
    model->deadline = 0;
    model->reason = UNSLEEP_STOP_NONE;
    model->failed_request = UNSLEEP_TARGET_SYSTEM;
    model->last_error = 0;
    clear_actions(model);
    push_action(model, UNSLEEP_ACTION_APPLY_SYSTEM);
    return 1;
}

void unsleep_model_stop(unsleep_model *model, unsleep_stop_reason reason)
{
    if (model->running && model->has_deadline && !is_urgent(reason)) {
        /* An ordinary stop (manual) is the least urgent event, so a deadline
         * already reached is applied first and keeps its own reason. The intent
         * is still stop: this branch can only end a session, never start one.
         *
         * The clock is read only when a deadline exists: an unlimited session
         * reaches enter_stop(manual) without touching the clock at all, so its
         * outcome cannot depend on when the stop happens to be handled. */
        advance_time(model);
        if (expire_if_due(model)) return;
    }

    if (!model->running) {
        /* While stopped only a more urgent reason may replace the recorded one,
         * so a concurrent low-battery/sleep observation still wins over an
         * earlier expiry and a later ordinary action never rewrites it. */
        if (model->reason == UNSLEEP_STOP_NONE ||
            (reason != UNSLEEP_STOP_NONE && reason_rank(reason) < reason_rank(model->reason))) {
            model->reason = reason;
        }
        return;
    }
    enter_stop(model, reason, 1);
}

int unsleep_model_toggle(unsleep_model *model)
{
    /* The user's intent is fixed before any clock or battery handling: a
     * running session here means "stop", a stopped one means "start". The stop
     * decides the reason itself, so reaching the deadline in this cycle can
     * never turn the stop intent into a fresh start. */
    if (!model->running) return unsleep_model_start(model);
    unsleep_model_stop(model, UNSLEEP_STOP_MANUAL);
    return 0;
}

unsleep_duration_change unsleep_model_set_duration(unsleep_model *model, unsleep_duration duration)
{
    /* Ordinary action: apply an already-reached deadline first so selecting a
     * duration can never extend a finished session. */
    refresh_time(model);
    if (!unsleep_is_valid_duration(duration)) return UNSLEEP_DURATION_REJECTED;
    if (!model->running) return UNSLEEP_DURATION_REJECTED_STOPPED;
    if (duration == model->duration) return UNSLEEP_DURATION_UNCHANGED;
    model->duration = duration;
    if (duration == UNSLEEP_DURATION_UNLIMITED) {
        model->has_deadline = 0;
        model->deadline = 0;
        return UNSLEEP_DURATION_UPDATED;
    }
    /* Anchor the deadline to the current reading, never to an accumulated tick
     * count: a late or dropped timer callback cannot shorten the run. */
    model->deadline = time_add(model->now, unsleep_duration_length(duration));
    model->has_deadline = 1;
    return UNSLEEP_DURATION_UPDATED;
}

unsleep_display_toggle unsleep_model_toggle_display(unsleep_model *model)
{
    /* Ordinary action: a reached deadline stops the session before the
     * selection can be applied, so time advancing never restores anything. */
    refresh_time(model);
    if (!model->running) return UNSLEEP_DISPLAY_REJECTED_STOPPED;

    if (model->display_selected) {
        model->display_selected = 0;
        model->display_pending = 0;
        /* Dropping the display request keeps the system request in place. */
        if (model->display_confirmed) {
            model->display_confirmed = 0;
            push_action(model, UNSLEEP_ACTION_RELEASE_DISPLAY);
        }
        return UNSLEEP_DISPLAY_DISABLED;
    }

    model->display_selected = 1;
    /* The initial session state is queried by the adapter. When it is locked or
     * could not be read reliably, the selection is remembered but the display
     * request waits for an explicit unlock notification. */
    if (unsleep_model_display_suppressed(model)) return UNSLEEP_DISPLAY_DEFERRED_LOCKED;
    model->display_pending = 1;
    push_action(model, UNSLEEP_ACTION_APPLY_DISPLAY);
    return UNSLEEP_DISPLAY_ENABLED;
}

unsleep_threshold_change unsleep_model_set_threshold(unsleep_model *model, int percent)
{
    unsleep_stop_reason reason;

    if (!unsleep_is_valid_threshold(percent)) return UNSLEEP_THRESHOLD_CHANGE_REJECTED;
    if (percent == model->threshold) return UNSLEEP_THRESHOLD_CHANGE_UNCHANGED;
    model->threshold = percent;
    /* Ordinary action: apply an already-reached deadline first, then the new
     * threshold. A stopped session (including an expired one) never restarts. */
    refresh_time(model);
    if (!model->running) return UNSLEEP_THRESHOLD_CHANGE_UPDATED;
    if (gate(model, &model->sample, &reason)) {
        enter_stop(model, reason, 1);
        return UNSLEEP_THRESHOLD_CHANGE_STOPPED;
    }
    return UNSLEEP_THRESHOLD_CHANGE_UPDATED;
}

/* --- public: platform inputs --------------------------------------------- */

void unsleep_model_observe(unsleep_model *model, const unsleep_battery_sample *sample)
{
    unsleep_stop_reason reason;

    model->sample = *sample;
    advance_time(model);
    if (!model->running) return;
    /* The battery gate is checked before the deadline so that a cycle which
     * observes both keeps the product priority (low battery over expiry). */
    if (gate(model, &model->sample, &reason)) {
        enter_stop(model, reason, 1);
        return;
    }
    (void)expire_if_due(model);
}

void unsleep_model_observe_session(unsleep_model *model, unsleep_session_state state)
{
    /* Ordinary action: a reached deadline stops the session first, so an unlock
     * after the deadline never restores screen keep-awake. */
    refresh_time(model);
    if (state == model->session_state) return;
    model->session_state = state;
    if (!model->running) return;

    if (state == UNSLEEP_SESSION_UNLOCKED) {
        /* Restore only for this run and only while the display option is still
         * selected. A pending request must not be queued twice. */
        if (model->display_selected && !model->display_confirmed && !model->display_pending) {
            model->display_pending = 1;
            push_action(model, UNSLEEP_ACTION_APPLY_DISPLAY);
        }
        return;
    }

    /* A lock releases the display request but keeps the system request. If an
     * apply is still in flight, its late result is handled there. */
    if (model->display_confirmed) {
        model->display_confirmed = 0;
        push_action(model, UNSLEEP_ACTION_RELEASE_DISPLAY);
    }
}

void unsleep_model_on_request_result(unsleep_model *model, int accepted, int error_code)
{
    if (!model->running) {
        /* A late success after stop must not revive the session; make sure the
         * request is released again instead. */
        if (accepted) push_action(model, UNSLEEP_ACTION_RELEASE);
        return;
    }
    if (accepted) {
        model->confirmed = 1;
        model->last_error = 0;
        return;
    }
    model->last_error = error_code;
    model->failed_request = UNSLEEP_TARGET_SYSTEM;
    enter_stop(model, UNSLEEP_STOP_REQUEST_FAILED, 1);
    if (error_code != 0) {
        wchar_t message[UNSLEEP_NOTIFICATION_CAPACITY];
        (void)unsleep_fmt_w(message, UNSLEEP_NOTIFICATION_CAPACITY, L"系统请求失败（错误 %d），防休眠已停止",
                               error_code);
        notify_fault(model, message);
    } else {
        notify_fault(model, L"系统请求失败，防休眠已停止");
    }
}

void unsleep_model_on_display_result(unsleep_model *model, int accepted, int error_code)
{
    model->display_pending = 0;
    if (!accepted) {
        model->display_confirmed = 0;
        if (!model->running) return;
        model->last_error = error_code;
        model->failed_request = UNSLEEP_TARGET_DISPLAY;
        enter_stop(model, UNSLEEP_STOP_REQUEST_FAILED, 1);
        if (error_code != 0) {
            wchar_t message[UNSLEEP_NOTIFICATION_CAPACITY];
            (void)unsleep_fmt_w(message, UNSLEEP_NOTIFICATION_CAPACITY,
                                   L"屏幕请求失败（错误 %d），防休眠已停止", error_code);
            notify_fault(model, message);
        } else {
            notify_fault(model, L"屏幕请求失败，防休眠已停止");
        }
        return;
    }

    if (!model->running) {
        /* A late success after a stop must not keep anything awake. A full
         * release is safe and, unlike the display-only release, cannot
         * re-request the system while the session is stopped. */
        push_action(model, UNSLEEP_ACTION_RELEASE);
        return;
    }
    if (!model->display_selected || unsleep_model_display_suppressed(model)) {
        /* A late success after a toggle-off or a lock must not keep the display
         * awake; the running system request stays in place. */
        push_action(model, UNSLEEP_ACTION_RELEASE_DISPLAY);
        return;
    }
    model->display_confirmed = 1;
    model->display_release_unconfirmed = 0;
}

void unsleep_model_on_release_result(unsleep_model *model, int released)
{
    model->release_unconfirmed = !released;
    /* Releasing both requests is all-or-nothing per the adapter contract; a
     * failed full release leaves the display state unconfirmed as well. */
    model->display_release_unconfirmed = !released;
}

void unsleep_model_on_display_release_result(unsleep_model *model, int released, int error_code)
{
    if (released) {
        model->display_release_unconfirmed = 0;
        return;
    }
    /* A late failure after stop is already covered by the full release and must
     * not revive or re-notify anything. */
    if (!model->running) return;
    model->last_error = error_code;
    model->failed_request = UNSLEEP_TARGET_DISPLAY;
    enter_stop(model, UNSLEEP_STOP_REQUEST_FAILED, 1);
    if (error_code != 0) {
        wchar_t message[UNSLEEP_NOTIFICATION_CAPACITY];
        (void)unsleep_fmt_w(message, UNSLEEP_NOTIFICATION_CAPACITY,
                               L"屏幕请求释放失败（错误 %d），防休眠已停止", error_code);
        notify_fault(model, message);
    } else {
        notify_fault(model, L"屏幕请求释放失败，防休眠已停止");
    }
}

int unsleep_model_requires_full_release(const unsleep_model *model, unsleep_action action)
{
    return action == UNSLEEP_ACTION_RELEASE ||
           (action == UNSLEEP_ACTION_RELEASE_DISPLAY && !model->running);
}

/* --- public: observable state -------------------------------------------- */

int unsleep_model_running(const unsleep_model *model) { return model->running; }

int unsleep_model_request_confirmed(const unsleep_model *model) { return model->confirmed; }

int unsleep_model_release_unconfirmed(const unsleep_model *model) { return model->release_unconfirmed; }

int unsleep_model_display_selected(const unsleep_model *model) { return model->display_selected; }

int unsleep_model_display_confirmed(const unsleep_model *model) { return model->display_confirmed; }

int unsleep_model_display_release_unconfirmed(const unsleep_model *model)
{
    return model->display_release_unconfirmed;
}

int unsleep_model_display_suppressed(const unsleep_model *model)
{
    return model->session_state != UNSLEEP_SESSION_UNLOCKED;
}

unsleep_session_state unsleep_model_session_state(const unsleep_model *model)
{
    return model->session_state;
}

unsleep_stop_reason unsleep_model_stop_reason(const unsleep_model *model) { return model->reason; }

unsleep_request_target unsleep_model_failed_request(const unsleep_model *model)
{
    return model->failed_request;
}

int unsleep_model_last_error(const unsleep_model *model) { return model->last_error; }

int unsleep_model_threshold(const unsleep_model *model) { return model->threshold; }

unsleep_duration unsleep_model_duration(const unsleep_model *model) { return model->duration; }

void unsleep_model_set_threshold_persisted(unsleep_model *model, int persisted)
{
    model->threshold_persisted = persisted ? 1 : 0;
}

int unsleep_model_threshold_persisted(const unsleep_model *model)
{
    return model->threshold_persisted;
}

int unsleep_model_remaining_time(const unsleep_model *model, unsigned long *seconds)
{
    unsigned long remaining;

    if (seconds == NULL) return 0;
    if (!model->running || !model->has_deadline) return 0;
    if (!time_before(model->now, model->deadline)) {
        *seconds = 0;
        return 1;
    }
    remaining = model->deadline - model->now;
    *seconds = (remaining + 999UL) / 1000UL;
    return 1;
}

int unsleep_model_take_actions(unsleep_model *model, unsleep_action *out, int capacity)
{
    int count;

    count = model->action_count;
    if (count > capacity) count = capacity;
    if (count > 0 && out != NULL) memcpy(out, model->actions, (size_t)count * sizeof *out);
    model->action_count = 0;
    return count;
}

int unsleep_model_take_notifications(unsleep_model *model,
                                     wchar_t (*out)[UNSLEEP_NOTIFICATION_CAPACITY], int capacity)
{
    int count;
    int i;

    count = model->notification_count;
    if (count > capacity) count = capacity;
    for (i = 0; i < count; i++) {
        (void)unsleep_copy_w(out[i], UNSLEEP_NOTIFICATION_CAPACITY, model->notifications[i]);
    }
    model->notification_count = 0;
    return count;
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
