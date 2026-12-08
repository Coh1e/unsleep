#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <string.h>
#include <wchar.h>
#include <wtsapi32.h>

#include "unsleep/core.h"
#include "unsleep/strings.h"

/* Windows adapter for Unsleep. Owns the tray icon, the native menu, the power
 * requests and the window that receives system notifications. The core model
 * decides everything; this file only samples, applies and reports.
 *
 * C89 only: block comments, declarations at the top of each block, no
 * stdint.h, no stdbool.h, no long long. See docs/adr/0005-c89-native-win32-toolchain.md.
 */

#define U_LINE 512  /* narrow trace lines */
#define U_TEXT 512  /* wide text assembled before logging */
#define U_PATH 4096 /* executable and settings paths */

static const wchar_t u_window_class[] = L"UnsleepTrayHost";
static const wchar_t u_window_title[] = L"Unsleep";
static const wchar_t u_instance_mutex[] = L"Local\\Unsleep.SingleInstance";

static const UINT u_tray_message = WM_APP + 1;
/* Posted to itself once the tray exists, to surface a failed suspend
 * registration; see the suspend_note_message case in handle_message(). */
static const UINT u_suspend_note_message = WM_APP + 2;
static const UINT_PTR u_tick_timer = 1;
/* Deadline and power check, well inside the 1 s target and the 5 s ceiling. */
static const int u_tick_interval_ms = 500;
/* The tray icon is the only control surface. A shell that is still starting can
 * refuse the first NIM_ADD, so retry for a few seconds before the failure is
 * treated as fatal. */
static const int u_tray_retry_attempts = 6;
static const int u_tray_retry_ms = 1000;
static const UINT u_tray_id = 1;

#define U_TOGGLE_COMMAND 40001U
#define U_EXIT_COMMAND 40002U
#define U_DISPLAY_COMMAND 40006U
static const UINT u_threshold_commands[3] = {40003, 40004, 40005};
static const UINT u_duration_commands[4] = {40010, 40011, 40012, 40013};
static const int u_menu_resource = 129;

/* Tray icons. Two palettes by taskbar background (light-*.ico holds dark
 * strokes for a light taskbar, dark-*.ico holds light strokes for a dark one)
 * and one id per configuration combination. The table is fixed and small on
 * purpose: the runtime picks an id with a lookup instead of drawing an icon.
 * Kept in step with resources/unsleep.rc and SPEC.md, section 6. */
static const int u_icon_app = 128;
static const int u_icon_light_inactive = 130;
static const int u_icon_dark_inactive = 144;

/* Configuration badges carried by the icon. 0 is the plain state; SCREEN means
 * "screen keep-awake selected and the display request is in force", PAUSED
 * means "selected but deferred because the session is locked or unknown",
 * DURATION means "a finite duration is selected". */
#define U_BADGE_SCREEN 1U
#define U_BADGE_PAUSED 2U
#define U_BADGE_DURATION 4U

/* Index = badge combination; value = resource id for a light taskbar, which
 * holds DARK strokes. A dark taskbar uses the same index with +5 added below. */
static const int u_light_running_icons[6] = {140, 150, 151, 152, 153, 154};
static const int u_dark_running_icons[6] = {145, 155, 156, 157, 158, 159};

/* NOTIFYICONDATAW::szTip is 128 wide characters including the terminator. */
static const size_t u_tip_max = 127;

/* WTSINFOEXW carries the session lock state. MinGW-w64's wtsapi32.h omits the
 * structure, the WTS_INFO_CLASS value and the WTS_SESSIONSTATE_* constants
 * together, so they are declared here. The layout and the values are fixed by
 * the documented Windows ABI, not guesses. Only the level-1 member of the
 * union is modelled, so the size guard checks the level-1 layout. */
typedef struct wtsinfoex_level1w {
    ULONG SessionId;
    WTS_CONNECTSTATE_CLASS SessionState;
    LONG SessionFlags;
} wtsinfoex_level1w;

typedef struct wtsinfoexw {
    LONG Level;
    wtsinfoex_level1w Level1; /* first member of the documented union */
} wtsinfoexw;

static const WTS_INFO_CLASS u_wts_session_info_ex = (WTS_INFO_CLASS)25;
static const LONG u_wts_sessionstate_lock = 0;
static const LONG u_wts_sessionstate_unlock = 1;

typedef struct app {
    HINSTANCE instance;
    HWND window;
    unsleep_model model;
    wchar_t settings_file[U_PATH];
    int tray_added;
    int system_request_held;
    int display_request_held;
    int session_notifications_registered;
    /* Owned by this application: the HPOWERNOTIFY returned by
     * RegisterSuspendResumeNotification, or null. suspend_registered tracks
     * that a registration was attempted so a repeated call is a no-op. */
    HPOWERNOTIFY suspend_handle;
    int suspend_registered;
    unsigned long suspend_registration_error;
    /* Whether the subscription really returned a handle. Passed to
     * compose_tooltip() so the tray states the limitation while running. */
    int suspend_subscribed;
    int failed;
    wchar_t last_tooltip[U_TEXT];
    char last_icon_line[U_LINE];
    char last_state_line[U_LINE];
    /* Non-owning: set only while TrackPopupMenu runs. */
    HMENU open_popup;
    UINT taskbar_created;
} app;

/* --- prototypes ---------------------------------------------------------- */

static void copy_w(wchar_t *destination, size_t capacity, const wchar_t *source);
static void log_a(const char *text);
static void log_utf8(const wchar_t *text);
static int executable_path(wchar_t *out, size_t capacity);
static int query_session_locked(int *locked);
static int light_taskbar(void);
static unsleep_battery_sample sample_battery(void);

static const char *load_status_name(unsleep_threshold_load_status status);
static const char *save_status_name(unsleep_threshold_save_status status);
static const char *session_name(unsleep_session_state state);
static const char *reason_name(unsleep_stop_reason reason);
static const char *ac_name(unsleep_ac_state state);
static const char *presence_name(unsleep_battery_presence presence);
static const char *duration_name(unsleep_duration duration);

static unsleep_duration duration_for_command(UINT id);
static int is_duration_command(UINT id);
static UINT command_for_duration(unsleep_duration duration);
static int threshold_for_command(UINT id);
static UINT command_for_threshold(int percent);

static const wchar_t *short_duration_name(unsleep_duration duration);
static void duration_field(const unsleep_model *model, wchar_t *out, size_t capacity);
static void screen_field(const unsleep_model *model, wchar_t *out, size_t capacity);
static void append_field(wchar_t *text, size_t capacity, size_t limit, const wchar_t *field);
static void compose_tooltip(const unsleep_model *model, size_t limit, int suspend_subscribed,
                            wchar_t *out, size_t capacity);

static void suspend_registration_line(char *out, size_t capacity, const char *state, int release,
                                      unsigned long error);
static void log_suspend_registration(const char *state, int release, unsigned long error);
static void log_suspend_release_failure(unsigned long error);
static void log_session_release_failure(unsigned long error);

static int menu_state_disabled(UINT item_state);
static int menu_enabled_flag(UINT item_state);

static void app_init(app *self, HINSTANCE instance);
static int app_run(app *self);
static void app_shutdown(app *self);
static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
static LRESULT handle_message(app *self, HWND window, UINT message, WPARAM wparam, LPARAM lparam);
static LRESULT power_broadcast(app *self, WPARAM event);
static void session_change(app *self, WPARAM event);
static void tick(app *self);
static void after_change(app *self);
static void register_session_notifications(app *self);
static void register_suspend_notification(app *self);
static void unregister_suspend_notification(app *self);
static void unregister_session_notification(app *self);
static void load_settings(app *self);
static void reconcile(app *self);
static void release_request(app *self);
static unsigned icon_badges(const app *self);
static int icon_for_state(const app *self);
static HICON load_state_icon(const app *self);
static void refresh(app *self);
static void flush_notifications(app *self);
static void balloon(app *self, const wchar_t *text);
static void add_tray(app *self);
static int ensure_tray(app *self);
static void remove_tray(app *self);
static void tray_event(app *self, UINT event);
static void apply_menu_state(app *self, HMENU popup);
static void show_menu(app *self);
static void command(app *self, UINT id);
static void toggle_display(app *self);
static void select_duration(app *self, unsleep_duration duration);
static void select_threshold(app *self, int percent);

/* --- small helpers ------------------------------------------------------- */

static void copy_w(wchar_t *destination, size_t capacity, const wchar_t *source)
{
    if (capacity == 0) return;
    (void)unsleep_copy_w(destination, capacity, source);
}


static void log_a(const char *text)
{
    char line[U_LINE * 2];

    if (!(unsleep_fmt_a(line, sizeof line, "Unsleep: %s\n", text))) {
        OutputDebugStringA("Unsleep: <log line unavailable>\n");
        return;
    }
    OutputDebugStringA(line);
}

static void log_utf8(const wchar_t *text)
{
    char utf8[U_TEXT * 3];
    int size;

    if (text[0] == L'\0') return;
    size = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, (int)sizeof utf8, NULL, NULL);
    if (size <= 0) return;
    log_a(utf8);
}

static int executable_path(wchar_t *out, size_t capacity)
{
    DWORD length;

    length = GetModuleFileNameW(NULL, out, (DWORD)capacity);
    if (length == 0 || length >= capacity) return 0;
    out[length] = L'\0';
    return 1;
}

static int light_taskbar(void)
{
    DWORD value = 0;
    DWORD size = sizeof value;
    DWORD type = 0;

    /* The name describes the BACKGROUND; the matching icon family is the
     * opposite palette. */
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, &type, &value, &size) != ERROR_SUCCESS) {
        return 0;
    }
    return type == REG_DWORD && value != 0;
}

static unsleep_battery_sample sample_battery(void)
{
    unsleep_battery_sample sample;
    SYSTEM_POWER_STATUS status;

    memset(&sample, 0, sizeof sample);
    memset(&status, 0, sizeof status);
    if (!GetSystemPowerStatus(&status)) {
        sample.read_failed = 1;
        return sample;
    }
    if (status.BatteryFlag == 255) {
        sample.presence = UNSLEEP_BATTERY_UNKNOWN;
    } else if ((status.BatteryFlag & 128) != 0) {
        sample.presence = UNSLEEP_BATTERY_ABSENT;
    } else {
        sample.presence = UNSLEEP_BATTERY_PRESENT;
    }
    sample.ac = status.ACLineStatus == 0 ? UNSLEEP_AC_UNPLUGGED
                : status.ACLineStatus == 1 ? UNSLEEP_AC_PLUGGED
                                           : UNSLEEP_AC_UNKNOWN;
    if (status.BatteryLifePercent != 255) {
        sample.percent_known = 1;
        sample.percent = (int)status.BatteryLifePercent;
    }
    return sample;
}

/* Returns 1 and writes *locked when the current lock state is readable. A
 * missing or unreadable value must stay unknown: lock state cannot be inferred
 * from a missing event. */
static int query_session_locked(int *locked)
{
    LPWSTR buffer = NULL;
    DWORD bytes = 0;
    wtsinfoexw *info;
    LONG flags;

    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, u_wts_session_info_ex,
                                     &buffer, &bytes) ||
        buffer == NULL) {
        return 0;
    }
    if (bytes >= sizeof(wtsinfoexw)) {
        info = (wtsinfoexw *)buffer;
        if (info->Level == 1) {
            flags = info->Level1.SessionFlags;
            if (flags == u_wts_sessionstate_lock) {
                *locked = 1;
                WTSFreeMemory(buffer);
                return 1;
            }
            if (flags == u_wts_sessionstate_unlock) {
                *locked = 0;
                WTSFreeMemory(buffer);
                return 1;
            }
        }
    }
    WTSFreeMemory(buffer);
    return 0;
}

/* --- names --------------------------------------------------------------- */

static const char *load_status_name(unsleep_threshold_load_status status)
{
    switch (status) {
    case UNSLEEP_THRESHOLD_LOADED: return "loaded";
    case UNSLEEP_THRESHOLD_MISSING: return "missing";
    case UNSLEEP_THRESHOLD_INVALID: return "invalid";
    case UNSLEEP_THRESHOLD_READ_FAILED: return "read_failed";
    }
    return "unknown";
}

static const char *save_status_name(unsleep_threshold_save_status status)
{
    switch (status) {
    case UNSLEEP_THRESHOLD_SAVED: return "saved";
    case UNSLEEP_THRESHOLD_INVALID_VALUE: return "invalid_value";
    case UNSLEEP_THRESHOLD_WRITE_FAILED: return "write_failed";
    }
    return "unknown";
}

static const char *session_name(unsleep_session_state state)
{
    switch (state) {
    case UNSLEEP_SESSION_UNKNOWN: return "unknown";
    case UNSLEEP_SESSION_UNLOCKED: return "unlocked";
    case UNSLEEP_SESSION_LOCKED: return "locked";
    }
    return "unknown";
}

static const char *reason_name(unsleep_stop_reason reason)
{
    switch (reason) {
    case UNSLEEP_STOP_NONE: return "none";
    case UNSLEEP_STOP_MANUAL: return "manual";
    case UNSLEEP_STOP_EXPIRED: return "expired";
    case UNSLEEP_STOP_LOW_BATTERY: return "low_battery";
    case UNSLEEP_STOP_BATTERY_UNKNOWN: return "battery_unknown";
    case UNSLEEP_STOP_REQUEST_FAILED: return "request_failed";
    case UNSLEEP_STOP_SLEEP: return "sleep";
    }
    return "unknown";
}

static const char *ac_name(unsleep_ac_state state)
{
    switch (state) {
    case UNSLEEP_AC_UNKNOWN: return "unknown";
    case UNSLEEP_AC_PLUGGED: return "plugged";
    case UNSLEEP_AC_UNPLUGGED: return "unplugged";
    }
    return "unknown";
}

static const char *presence_name(unsleep_battery_presence presence)
{
    switch (presence) {
    case UNSLEEP_BATTERY_UNKNOWN: return "unknown";
    case UNSLEEP_BATTERY_ABSENT: return "absent";
    case UNSLEEP_BATTERY_PRESENT: return "present";
    }
    return "unknown";
}

static const char *duration_name(unsleep_duration duration)
{
    switch (duration) {
    case UNSLEEP_DURATION_UNLIMITED: return "unlimited";
    case UNSLEEP_DURATION_MINUTES_30: return "30m";
    case UNSLEEP_DURATION_HOURS_1: return "1h";
    case UNSLEEP_DURATION_HOURS_2: return "2h";
    }
    return "unknown";
}

/* --- menu command mapping ------------------------------------------------ */

static unsleep_duration duration_for_command(UINT id)
{
    int index;

    for (index = 0; index < 4; index++) {
        if (u_duration_commands[index] == id) return (unsleep_duration)index;
    }
    return UNSLEEP_DURATION_UNLIMITED;
}

static int is_duration_command(UINT id)
{
    int index;

    for (index = 0; index < 4; index++) {
        if (u_duration_commands[index] == id) return 1;
    }
    return 0;
}

static UINT command_for_duration(unsleep_duration duration)
{
    int index;

    for (index = 0; index < 4; index++) {
        if ((unsleep_duration)index == duration) return u_duration_commands[index];
    }
    return 0;
}

static int threshold_for_command(UINT id)
{
    int index;

    for (index = 0; index < 3; index++) {
        if (u_threshold_commands[index] == id) return unsleep_battery_thresholds()[index];
    }
    return 0;
}

static UINT command_for_threshold(int percent)
{
    int index;

    for (index = 0; index < 3; index++) {
        if (unsleep_battery_thresholds()[index] == percent) return u_threshold_commands[index];
    }
    return 0;
}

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
static void compose_tooltip(const unsleep_model *model, size_t limit, int suspend_subscribed,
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
    copy_w(out, capacity, text);
}

/* --- diagnostics --------------------------------------------------------- */

/* One-line, space-free record of the suspend/resume subscription, so a verifier
 * can tell a real registration (`registered`) from a failed one (`failed`, with
 * the Win32 error). `release` records the unregister result: -1 not attempted,
 * 0 failed, 1 done. */
static void suspend_registration_line(char *out, size_t capacity, const char *state, int release,
                                      unsigned long error)
{
    (void)unsleep_fmt_a(out, capacity,
                           "suspend_registration state=%s api=RegisterSuspendResumeNotification "
                           "flag=DEVICE_NOTIFY_WINDOW_HANDLE release=%d error=%lu",
                           state, release, error);
}

static void log_suspend_registration(const char *state, int release, unsigned long error)
{
    char line[U_LINE];

    suspend_registration_line(line, sizeof line, state, release, error);
    log_a(line);
}

static void log_suspend_release_failure(unsigned long error)
{
    char line[U_LINE];

    (void)unsleep_fmt_a(line, sizeof line, "suspend notification unregister failed (%lu)", error);
    log_a(line);
}

static void log_session_release_failure(unsigned long error)
{
    char line[U_LINE];

    (void)unsleep_fmt_a(line, sizeof line, "session notification unregister failed (%lu)", error);
    log_a(line);
}

static int menu_state_disabled(UINT item_state)
{
    return (item_state & (MF_DISABLED | MF_GRAYED)) != 0;
}

static int menu_enabled_flag(UINT item_state)
{
    if (item_state == (UINT)-1) return -1;
    return menu_state_disabled(item_state) ? 0 : 1;
}

/* --- application --------------------------------------------------------- */

static unsigned long app_clock(void *context)
{
    (void)context;
    return (unsigned long)GetTickCount();
}

static void app_init(app *self, HINSTANCE instance)
{
    memset(self, 0, sizeof *self);
    self->instance = instance;
    self->taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    (void)unsleep_model_init(&self->model, UNSLEEP_DEFAULT_THRESHOLD, app_clock, self);
}

/* Every app_run() result, INCLUDING the early failures before the message
 * loop, reaches this through wWinMain: this is the only place that releases
 * what was already created, so a failure path must not exit by itself. A
 * window that still exists is torn down first so WM_DESTROY runs the one
 * place that releases the subscriptions; the calls after it are idempotent for
 * a window that was already destroyed. */
static void app_shutdown(app *self)
{
    if (self->window != NULL && IsWindow(self->window)) DestroyWindow(self->window);
    unregister_suspend_notification(self);
    unregister_session_notification(self);
    remove_tray(self);
    release_request(self);
}

static int app_run(app *self)
{
    WNDCLASSEXW wc;
    MSG message;
    int result;

    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = window_proc;
    wc.hInstance = self->instance;
    wc.lpszClassName = u_window_class;
    wc.hIcon = LoadIconW(self->instance, MAKEINTRESOURCEW(u_icon_app));
    wc.hIconSm = wc.hIcon;
    if (!RegisterClassExW(&wc)) {
        log_a("fatal: RegisterClassEx failed");
        return 1;
    }
    self->window = CreateWindowExW(0, u_window_class, u_window_title, WS_POPUP, 0, 0, 0, 0, NULL, NULL,
                                   self->instance, self);
    if (self->window == NULL) {
        log_a("fatal: CreateWindowEx failed");
        return 1;
    }
    if (!ensure_tray(self)) {
        /* One visible failure instead of a silent process: without a tray icon
         * there is no way to open the menu or quit. The window exists now, so
         * the failure returns through app_shutdown like every other result. */
        log_a("fatal: tray icon unavailable; reporting once and exiting");
        MessageBoxW(NULL, L"无法创建托盘图标，程序将退出。", L"Unsleep", MB_ICONERROR | MB_OK);
        return 1;
    }
    register_session_notifications(self);
    /* The suspend/resume subscription is owned by the window that now exists,
     * so it is registered here: every later path has a handle to release. */
    register_suspend_notification(self);
    load_settings(self);
    {
        unsleep_battery_sample sample;
        sample = sample_battery();
        unsleep_model_observe(&self->model, &sample);
    }
    if (!unsleep_model_start(&self->model)) {
        char line[U_LINE];
        (void)unsleep_fmt_a(line, sizeof line, "launch start refused reason=%s",
                               reason_name(unsleep_model_stop_reason(&self->model)));
        log_a(line);
    }
    after_change(self);
    /* register_suspend_notification() logs before the tray exists, so the
     * balloon is delivered here, once the tray can carry it. */
    if (!self->suspend_subscribed) PostMessageW(self->window, u_suspend_note_message, 0, 0);
    if (!SetTimer(self->window, u_tick_timer, (UINT)u_tick_interval_ms, NULL)) {
        log_a("fatal: SetTimer failed");
        return 1;
    }
    memset(&message, 0, sizeof message);
    result = 0;
    while ((result = GetMessageW(&message, NULL, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (result < 0) log_a("fatal: GetMessage failed");
    return (self->failed || result < 0) ? 1 : 0;
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    app *self;

    self = (app *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (message == WM_NCCREATE) {
        self = (app *)((CREATESTRUCTW *)lparam)->lpCreateParams;
        self->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)self);
    }
    if (self == NULL) return DefWindowProcW(window, message, wparam, lparam);
    return handle_message(self, window, message, wparam, lparam);
}


static LRESULT handle_message(app *self, HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (self->taskbar_created != 0 && message == self->taskbar_created) {
        add_tray(self);
        refresh(self);
        flush_notifications(self);
        return 0;
    }
    switch (message) {
    case WM_TIMER:
        if (wparam == u_tick_timer) tick(self);
        return 0;
    case WM_POWERBROADCAST:
        return power_broadcast(self, wparam);
    case WM_WTSSESSION_CHANGE:
        session_change(self, wparam);
        return 0;
    case WM_COMMAND:
        command(self, LOWORD(wparam));
        return 0;
    case WM_ENTERMENULOOP:
        /* The session can stop, expire or fail while the native menu owns the UI
         * loop; refresh the marks before Windows paints it. */
        if (self->open_popup != NULL) apply_menu_state(self, self->open_popup);
        return 0;
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        KillTimer(window, u_tick_timer);
        /* Drop the non-owning reference so a window torn down while the popup is
         * open never leaves a dangling HMENU here. */
        self->open_popup = NULL;
        /* The window that owns both subscriptions is going away: this is the
         * one place that releases them. Each call is idempotent. */
        unregister_suspend_notification(self);
        unregister_session_notification(self);
        remove_tray(self);
        release_request(self);
        self->window = NULL;
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    if (message == u_suspend_note_message) {
        /* One-time feedback that the subscription is missing. The wording states
         * the limitation; it never claims sleep protection. */
        if (!self->suspend_subscribed) balloon(self, L"睡眠通知未订阅：系统睡眠时可能无法自动停止");
        return 0;
    }
    if (message == u_tray_message) {
        tray_event(self, LOWORD(lparam));
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

static LRESULT power_broadcast(app *self, WPARAM event)
{
    char line[U_LINE];

    switch (event) {
    case PBT_APMSUSPEND:
    case PBT_APMRESUMEAUTOMATIC:
    case PBT_APMRESUMESUSPEND:
        /* Conservative rule: sleep and resume both end the current session, so a
         * missed pre-sleep notification still cannot leave a request behind. */
        (void)unsleep_fmt_a(line, sizeof line, "power event=%lu stops the session (running_before=%d)",
                               (unsigned long)event, unsleep_model_running(&self->model) ? 1 : 0);
        log_a(line);
        unsleep_model_stop(&self->model, UNSLEEP_STOP_SLEEP);
        after_change(self);
        break;
    case PBT_APMPOWERSTATUSCHANGE:
        tick(self);
        break;
    default:
        break;
    }
    return TRUE;
}

static void session_change(app *self, WPARAM event)
{
    if (event == WTS_SESSION_LOCK) {
        log_a("session locked; releasing display request and keeping system request");
        unsleep_model_observe_session(&self->model, UNSLEEP_SESSION_LOCKED);
        after_change(self);
    } else if (event == WTS_SESSION_UNLOCK) {
        log_a("session unlocked; restoring display request only if still selected");
        unsleep_model_observe_session(&self->model, UNSLEEP_SESSION_UNLOCKED);
        after_change(self);
    }
}

static void tick(app *self)
{
    int was_running;

    if (!self->tray_added) add_tray(self);
    was_running = unsleep_model_running(&self->model);
    /* The model refreshes its monotonic clock here and stops the session as soon
     * as the deadline has passed (the timer interval is below 1 s). */
    {
        unsleep_battery_sample sample;
        sample = sample_battery();
        unsleep_model_observe(&self->model, &sample);
    }
    if (was_running && !unsleep_model_running(&self->model) &&
        unsleep_model_stop_reason(&self->model) == UNSLEEP_STOP_EXPIRED) {
        /* Only the intent is known here; reconcile() reports the real API result
         * of the release that follows. */
        log_a("duration expiry reached; session stopped, requesting full release");
    }
    after_change(self);
}

static void after_change(app *self)
{
    reconcile(self);
    refresh(self);
    /* A menu can be open while a timer, battery, power or session event stops the
     * session; update its marks immediately. */
    if (self->open_popup != NULL) apply_menu_state(self, self->open_popup);
    flush_notifications(self);
}

/* Registers for lock/unlock notifications and reads the initial lock state
 * before any display request can be considered. A session that is already
 * locked is therefore never assumed to be unlocked. */
static void register_session_notifications(app *self)
{
    BOOL registered;
    int locked;
    char line[U_LINE];

    registered = WTSRegisterSessionNotification(self->window, NOTIFY_FOR_THIS_SESSION);
    self->session_notifications_registered = registered != FALSE;
    if (!self->session_notifications_registered) {
        (void)unsleep_fmt_a(line, sizeof line,
                               "session notification registration failed (%lu); screen keep-awake "
                               "stays paused",
                               (unsigned long)GetLastError());
        log_a(line);
        unsleep_model_observe_session(&self->model, UNSLEEP_SESSION_UNKNOWN);
        return;
    }
    log_a("session notifications registered");
    if (!query_session_locked(&locked)) {
        log_a("initial session state unknown; treating it as locked until an unlock notification");
        unsleep_model_observe_session(&self->model, UNSLEEP_SESSION_UNKNOWN);
        return;
    }
    log_a(locked ? "initial session state=locked" : "initial session state=unlocked");
    unsleep_model_observe_session(&self->model,
                                  locked ? UNSLEEP_SESSION_LOCKED : UNSLEEP_SESSION_UNLOCKED);
    (void)unsleep_fmt_a(line, sizeof line, "initial session state applied=%s",
                           session_name(unsleep_model_session_state(&self->model)));
    log_a(line);
}

/* Registers for suspend/resume notifications through
 * RegisterSuspendResumeNotification(hwnd, DEVICE_NOTIFY_WINDOW_HANDLE).
 *
 * why: WTSRegisterSessionNotification only reports lock/unlock; Windows 8+
 * Modern Standby transitions reach a desktop app through the power-notification
 * subscription. Without it a session that the user suspends is not told about
 * the transition and keeps its request. S0 "screen off" is not a user sleep, so
 * this is the sleep/resume signal only and the documented "may allow the display
 * to turn off" behaviour is unchanged. */
static void register_suspend_notification(app *self)
{
    DWORD error;
    char line[U_LINE];

    /* Idempotent: one pending or live registration per process. */
    if (self->suspend_registered || self->suspend_handle != NULL) return;
    self->suspend_registered = 1;
    SetLastError(ERROR_SUCCESS);
    self->suspend_handle = RegisterSuspendResumeNotification(self->window, DEVICE_NOTIFY_WINDOW_HANDLE);
    error = self->suspend_handle != NULL ? ERROR_SUCCESS : GetLastError();
    self->suspend_subscribed = self->suspend_handle != NULL;
    self->suspend_registration_error = self->suspend_handle != NULL ? 0UL : (unsigned long)error;
    log_suspend_registration(self->suspend_subscribed ? "registered" : "failed", -1,
                             self->suspend_registration_error);
    if (!self->suspend_subscribed) {
        (void)unsleep_fmt_a(line, sizeof line,
                               "suspend notification registration failed (%lu); sleep/resume will "
                               "not be observed, the session keeps running across sleep and the tray "
                               "reports it",
                               self->suspend_registration_error);
        log_a(line);
    }
}

/* Releases the subscription if this application holds one. Safe to call on every
 * teardown path and repeatedly: the handle is cleared before the call returns,
 * so a second call cannot double-free it. */
static void unregister_suspend_notification(app *self)
{
    HPOWERNOTIFY handle;
    BOOL released;
    unsigned long error;

    if (!self->suspend_registered && self->suspend_handle == NULL) return;
    handle = self->suspend_handle;
    self->suspend_handle = NULL;
    self->suspend_registered = 0;
    if (handle == NULL) return;
    SetLastError(ERROR_SUCCESS);
    released = UnregisterSuspendResumeNotification(handle);
    error = released ? ERROR_SUCCESS : GetLastError();
    log_suspend_registration("unregistered", released ? 1 : 0, released ? 0UL : (unsigned long)error);
    if (!released) log_suspend_release_failure((unsigned long)error);
}

/* Releases the session (lock/unlock) subscription. Same contract as the suspend
 * one: idempotent, clears its flag before returning, logs failure. */
static void unregister_session_notification(app *self)
{
    BOOL released;
    unsigned long error;

    if (!self->session_notifications_registered) return;
    self->session_notifications_registered = 0;
    SetLastError(ERROR_SUCCESS);
    released = WTSUnRegisterSessionNotification(self->window);
    error = released ? ERROR_SUCCESS : GetLastError();
    if (!released) {
        log_session_release_failure((unsigned long)error);
    } else {
        log_a("session notifications unregistered");
    }
}

/* Loads the persisted threshold (or the 20% default when the file is missing,
 * unreadable or invalid) before the first battery check. */
static void load_settings(app *self)
{
    wchar_t executable[U_PATH];
    unsleep_threshold_load loaded;
    unsleep_threshold_change change;
    char line[U_LINE];

    self->settings_file[0] = L'\0';
    if (executable_path(executable, U_PATH)) {
        (void)unsleep_settings_path_for(executable, self->settings_file, U_PATH);
        loaded = unsleep_load_threshold(self->settings_file);
    } else {
        memset(&loaded, 0, sizeof loaded);
        loaded.threshold = UNSLEEP_DEFAULT_THRESHOLD;
        loaded.status = UNSLEEP_THRESHOLD_READ_FAILED;
    }
    change = unsleep_model_set_threshold(&self->model, loaded.threshold);
    (void)unsleep_fmt_a(line, sizeof line, "settings load status=%s threshold=%d",
                           load_status_name(loaded.status), loaded.threshold);
    log_a(line);
    if (change == UNSLEEP_THRESHOLD_CHANGE_REJECTED) {
        log_a("settings threshold rejected; keeping the current threshold");
    }
}

/* Executes the actions queued by the core model and reports the real API
 * results back. A queued action may enqueue another one (a failed apply is
 * followed by a release). */
static void reconcile(app *self)
{
    unsleep_action batch[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int count;
    int index;
    BOOL accepted;
    DWORD error;
    char line[U_LINE];

    for (;;) {
        count = unsleep_model_take_actions(&self->model, batch, UNSLEEP_ACTION_QUEUE_CAPACITY);
        if (count <= 0) break;
        for (index = 0; index < count; index++) {
            if (batch[index] == UNSLEEP_ACTION_APPLY_SYSTEM) {
                SetLastError(ERROR_SUCCESS);
                accepted = SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
                error = accepted ? ERROR_SUCCESS : GetLastError();
                self->system_request_held = accepted != FALSE;
                if (accepted) {
                    log_a("system request accepted");
                } else {
                    (void)unsleep_fmt_a(line, sizeof line, "system request failed (%lu)",
                                           (unsigned long)error);
                    log_a(line);
                }
                unsleep_model_on_request_result(&self->model, accepted != FALSE, (int)error);
            } else if (batch[index] == UNSLEEP_ACTION_APPLY_DISPLAY) {
                SetLastError(ERROR_SUCCESS);
                accepted = SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
                error = accepted ? ERROR_SUCCESS : GetLastError();
                if (accepted) {
                    self->system_request_held = 1;
                    self->display_request_held = 1;
                    log_a("display request accepted");
                } else {
                    (void)unsleep_fmt_a(line, sizeof line, "display request failed (%lu)",
                                           (unsigned long)error);
                    log_a(line);
                }
                unsleep_model_on_display_result(&self->model, accepted != FALSE, (int)error);
            } else if (batch[index] == UNSLEEP_ACTION_RELEASE_DISPLAY &&
                       !unsleep_model_requires_full_release(&self->model, batch[index])) {
                /* Keep the system request while dropping the display one. */
                SetLastError(ERROR_SUCCESS);
                accepted = SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
                error = accepted ? ERROR_SUCCESS : GetLastError();
                if (accepted) self->display_request_held = 0;
                if (accepted) {
                    log_a("display request released (system request retained)");
                } else {
                    (void)unsleep_fmt_a(line, sizeof line, "display request release failed (%lu)",
                                           (unsigned long)error);
                    log_a(line);
                }
                unsleep_model_on_display_release_result(&self->model, accepted != FALSE, (int)error);
            } else {
                if (batch[index] == UNSLEEP_ACTION_RELEASE_DISPLAY) {
                    log_a("stale display release after stop; releasing all requests");
                }
                SetLastError(ERROR_SUCCESS);
                accepted = SetThreadExecutionState(ES_CONTINUOUS);
                error = accepted ? ERROR_SUCCESS : GetLastError();
                if (accepted) {
                    self->system_request_held = 0;
                    self->display_request_held = 0;
                }
                if (accepted) {
                    log_a("system request released");
                } else {
                    (void)unsleep_fmt_a(line, sizeof line, "system request release failed (%lu)",
                                           (unsigned long)error);
                    log_a(line);
                    log_a("release not confirmed; reporting unconfirmed state");
                }
                unsleep_model_on_release_result(&self->model, accepted != FALSE);
            }
        }
    }
}

/* Best-effort cleanup on exit; a failure is reported in the debug trace and
 * cannot be shown in the tray once the icon is gone. */
static void release_request(app *self)
{
    char line[U_LINE];

    if (!self->system_request_held && !self->display_request_held) return;
    if (SetThreadExecutionState(ES_CONTINUOUS)) {
        self->system_request_held = 0;
        self->display_request_held = 0;
        log_a("system request released on exit");
        return;
    }
    (void)unsleep_fmt_a(line, sizeof line, "system request release failed on exit (%lu)",
                           (unsigned long)GetLastError());
    log_a(line);
}

/* Which configuration badges the icon carries. Only selections that belong to
 * the current running session are marked; a stop clears them all. */
static unsigned icon_badges(const app *self)
{
    unsigned badges = 0;

    if (!unsleep_model_running(&self->model)) return 0;
    if (unsleep_model_display_selected(&self->model)) {
        /* "Accepted" requires the display request to be confirmed. A selection
         * that is merely remembered is drawn as an outline. */
        badges |= unsleep_model_display_confirmed(&self->model) ? U_BADGE_SCREEN : U_BADGE_PAUSED;
    }
    if (unsleep_model_duration(&self->model) != UNSLEEP_DURATION_UNLIMITED) badges |= U_BADGE_DURATION;
    return badges;
}

/* Maps a badge combination to the table slot. The tables list 0, SCREEN, PAUSED,
 * DURATION, SCREEN|DURATION and PAUSED|DURATION, so a combination with both the
 * paused and the accepted screen mark collapses onto the paused entry: a
 * deferred request must never look accepted. */
static unsigned badge_slot(unsigned combo)
{
    switch (combo) {
    case 0: return 0;
    case U_BADGE_SCREEN: return 1;
    case U_BADGE_PAUSED: return 2;
    case U_BADGE_DURATION: return 3;
    case U_BADGE_SCREEN | U_BADGE_DURATION: return 4;
    default: return 5;
    }
}

static int icon_for_state(const app *self)
{
    unsigned slot;

    if (!unsleep_model_running(&self->model)) {
        return light_taskbar() ? u_icon_light_inactive : u_icon_dark_inactive;
    }
    slot = badge_slot(icon_badges(self));
    return light_taskbar() ? u_light_running_icons[slot] : u_dark_running_icons[slot];
}

static HICON load_state_icon(const app *self)
{
    return LoadIconW(self->instance, MAKEINTRESOURCEW(icon_for_state(self)));
}

static void refresh(app *self)
{
    wchar_t tooltip[U_TEXT];
    wchar_t line[U_TEXT];
    int icon_id;
    int has_remaining;
    unsigned long remaining;
    char icon_line[U_LINE];
    char state_line[U_LINE];

    compose_tooltip(&self->model, u_tip_max, self->suspend_subscribed, tooltip,
                    sizeof tooltip / sizeof tooltip[0]);
    icon_id = icon_for_state(self);

    if (self->tray_added) {
        NOTIFYICONDATAW data;
        memset(&data, 0, sizeof data);
        data.cbSize = sizeof data;
        data.hWnd = self->window;
        data.uID = u_tray_id;
        data.uFlags = NIF_ICON | NIF_TIP;
        data.hIcon = load_state_icon(self);
        copy_w(data.szTip, sizeof data.szTip / sizeof data.szTip[0], tooltip);
        if (!Shell_NotifyIconW(NIM_MODIFY, &data)) log_a("tray update failed");
    }
    if (wcscmp(tooltip, self->last_tooltip) != 0) {
        copy_w(self->last_tooltip, sizeof self->last_tooltip / sizeof self->last_tooltip[0], tooltip);
        /* The tooltip is the ordinary in-place feedback channel; this trace makes
         * its exact text inspectable without a popup, and records the resource id
         * actually loaded so the icon choice is verifiable. */
        (void)unsleep_fmt_w(line, sizeof line / sizeof line[0], L"tooltip chars=%lu icon=%d text=%ls",
                               (unsigned long)wcslen(tooltip), icon_id, tooltip);
        log_utf8(line);
    }

    /* One space-free line so an external checker can compare the selected
     * resource and the badge bits with the model state exactly. */
    (void)unsleep_fmt_a(icon_line, sizeof icon_line,
                           "icon id=%d background=%s badges=%u running=%d display_selected=%d "
                           "display_confirmed=%d session=%s duration=%s",
                           icon_id, light_taskbar() ? "light" : "dark", icon_badges(self),
                           unsleep_model_running(&self->model) ? 1 : 0,
                           unsleep_model_display_selected(&self->model) ? 1 : 0,
                           unsleep_model_display_confirmed(&self->model) ? 1 : 0,
                           session_name(unsleep_model_session_state(&self->model)),
                           duration_name(unsleep_model_duration(&self->model)));
    if (strcmp(icon_line, self->last_icon_line) != 0) {
        (void)unsleep_copy_a(self->last_icon_line, sizeof self->last_icon_line, icon_line);
        log_a(icon_line);
    }

    has_remaining = unsleep_model_remaining_time(&self->model, &remaining);
    (void)unsleep_fmt_a(
        state_line, sizeof state_line,
        "state running=%d confirmed=%d reason=%s threshold=%d release_unconfirmed=%d persisted=%d "
        "display_selected=%d display_confirmed=%d display_release_unconfirmed=%d session=%s "
        "duration=%s remaining=%ld suspend_subscribed=%d",
        unsleep_model_running(&self->model) ? 1 : 0, unsleep_model_request_confirmed(&self->model) ? 1 : 0,
        reason_name(unsleep_model_stop_reason(&self->model)), unsleep_model_threshold(&self->model),
        unsleep_model_release_unconfirmed(&self->model) ? 1 : 0,
        unsleep_model_threshold_persisted(&self->model) ? 1 : 0,
        unsleep_model_display_selected(&self->model) ? 1 : 0,
        unsleep_model_display_confirmed(&self->model) ? 1 : 0,
        unsleep_model_display_release_unconfirmed(&self->model) ? 1 : 0,
        session_name(unsleep_model_session_state(&self->model)),
        duration_name(unsleep_model_duration(&self->model)), has_remaining ? (long)remaining : -1L,
        self->suspend_subscribed ? 1 : 0);
    if (strcmp(state_line, self->last_state_line) != 0) {
        (void)unsleep_copy_a(self->last_state_line, sizeof self->last_state_line, state_line);
        log_a(state_line);
    }
}

static void flush_notifications(app *self)
{
    wchar_t texts[UNSLEEP_NOTIFICATION_COUNT][UNSLEEP_NOTIFICATION_CAPACITY];
    int count;
    int index;

    /* Keep notifications queued in the model until a tray icon exists so that
     * one-time feedback is not lost while Explorer restarts. */
    if (!self->tray_added) return;
    count = unsleep_model_take_notifications(&self->model, texts, UNSLEEP_NOTIFICATION_COUNT);
    for (index = 0; index < count; index++) balloon(self, texts[index]);
}

static void balloon(app *self, const wchar_t *text)
{
    NOTIFYICONDATAW data;

    memset(&data, 0, sizeof data);
    data.cbSize = sizeof data;
    data.hWnd = self->window;
    data.uID = u_tray_id;
    data.uFlags = NIF_INFO;
    copy_w(data.szInfo, sizeof data.szInfo / sizeof data.szInfo[0], text);
    copy_w(data.szInfoTitle, sizeof data.szInfoTitle / sizeof data.szInfoTitle[0], L"Unsleep");
    data.dwInfoFlags = NIIF_INFO;
    data.uTimeout = 10000;
    if (!Shell_NotifyIconW(NIM_MODIFY, &data)) log_a("tray notification failed");
}

static void add_tray(app *self)
{
    NOTIFYICONDATAW data;
    wchar_t tooltip[U_TEXT];

    memset(&data, 0, sizeof data);
    data.cbSize = sizeof data;
    data.hWnd = self->window;
    data.uID = u_tray_id;
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = u_tray_message;
    data.hIcon = load_state_icon(self);
    compose_tooltip(&self->model, u_tip_max, self->suspend_subscribed, tooltip,
                    sizeof tooltip / sizeof tooltip[0]);
    copy_w(data.szTip, sizeof data.szTip / sizeof data.szTip[0], tooltip);
    self->tray_added = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    if (!self->tray_added) log_a("tray icon add failed");
}

/* Adds the tray icon, retrying briefly while a starting shell catches up. The
 * caller reports the failure and exits: a tray application without a tray is
 * an invisible process the user cannot stop. */
static int ensure_tray(app *self)
{
    int attempt;

    for (attempt = 0; attempt < u_tray_retry_attempts; attempt++) {
        if (attempt > 0) Sleep((DWORD)u_tray_retry_ms);
        add_tray(self);
        if (self->tray_added) return 1;
    }
    return 0;
}

static void remove_tray(app *self)
{
    NOTIFYICONDATAW data;

    if (!self->tray_added) return;
    memset(&data, 0, sizeof data);
    data.cbSize = sizeof data;
    data.hWnd = self->window;
    data.uID = u_tray_id;
    (void)Shell_NotifyIconW(NIM_DELETE, &data);
    self->tray_added = 0;
}

/* Left and right click open the same native menu; there is no double-click
 * action and no extra status window. */
static void tray_event(app *self, UINT event)
{
    switch (event) {
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
        show_menu(self);
        break;
    case WM_LBUTTONDBLCLK:
        break;
    default:
        break;
    }
}

/* Writes the model's current state into a loaded popup menu. The check marks
 * always describe the model, never a request result. */
static void apply_menu_state(app *self, HMENU popup)
{
    HMENU battery_menu = NULL;
    HMENU duration_menu = NULL;
    int duration_position = -1;
    int top_count;
    int index;
    UINT checked_command;
    UINT toggle_native;
    UINT display_native;
    MENUITEMINFOW duration_parent;
    int duration_parent_ok;
    int threshold_enabled = 0;
    int toggle_checked;
    int display_checked;
    int display_enabled;
    int duration_enabled;
    char line[U_LINE];

    if (popup == NULL) return;

    if (CheckMenuItem(popup, U_TOGGLE_COMMAND,
                      MF_BYCOMMAND | (unsleep_model_running(&self->model) ? MF_CHECKED : MF_UNCHECKED)) ==
        (UINT)-1) {
        log_a("keep-awake menu state check failed");
    }
    /* CheckMenuItem only owns the check mark; it does not enable or disable an
     * item. Checking and enabling are two separate calls. */
    if (CheckMenuItem(popup, U_DISPLAY_COMMAND,
                      MF_BYCOMMAND |
                          (unsleep_model_display_selected(&self->model) ? MF_CHECKED : MF_UNCHECKED)) ==
        (UINT)-1) {
        log_a("screen keep-awake menu state check failed");
    }
    /* EnableMenuItem returns BOOL, -1 on failure, so compare with -1 as int. */
    if (EnableMenuItem(popup, U_DISPLAY_COMMAND,
                       MF_BYCOMMAND | (unsleep_model_running(&self->model) ? MF_ENABLED : MF_GRAYED)) ==
        -1) {
        log_a("screen keep-awake menu enable state check failed");
    }

    /* Locate the threshold and duration submenus by their command ids rather
     * than by a fixed index. */
    top_count = GetMenuItemCount(popup);
    for (index = 0; index < top_count; index++) {
        MENUITEMINFOW item;
        memset(&item, 0, sizeof item);
        item.cbSize = sizeof item;
        item.fMask = MIIM_SUBMENU;
        if (!GetMenuItemInfoW(popup, (UINT)index, TRUE, &item) || item.hSubMenu == NULL) continue;
        if (battery_menu == NULL &&
            GetMenuState(item.hSubMenu, u_threshold_commands[0], MF_BYCOMMAND) != (UINT)-1) {
            battery_menu = item.hSubMenu;
        }
        if (duration_menu == NULL &&
            GetMenuState(item.hSubMenu, u_duration_commands[0], MF_BYCOMMAND) != (UINT)-1) {
            duration_menu = item.hSubMenu;
            duration_position = index;
        }
    }

    /* The battery threshold stays editable while stopped. */
    if (battery_menu != NULL) {
        checked_command = command_for_threshold(unsleep_model_threshold(&self->model));
        if (checked_command == 0 ||
            !CheckMenuRadioItem(battery_menu, u_threshold_commands[0], u_threshold_commands[2],
                                checked_command, MF_BYCOMMAND)) {
            log_a("battery threshold radio check failed");
        }
    } else {
        log_a("battery protection submenu missing");
    }

    /* Duration is this-session only and disabled while stopped; the check mark
     * shows the selected tier, not the remaining time. */
    if (duration_menu != NULL && duration_position >= 0) {
        checked_command = command_for_duration(unsleep_model_duration(&self->model));
        if (checked_command == 0 ||
            !CheckMenuRadioItem(duration_menu, u_duration_commands[0], u_duration_commands[3],
                                checked_command, MF_BYCOMMAND)) {
            log_a("duration radio check failed");
        }
        if (EnableMenuItem(popup, (UINT)duration_position,
                           MF_BYPOSITION |
                               (unsleep_model_running(&self->model) ? MF_ENABLED : MF_GRAYED)) ==
            -1) {
            log_a("duration menu enable state check failed");
        }
    } else {
        log_a("duration submenu missing");
    }

    /* Read the real HMENU back instead of trusting the model: every value below
     * comes from GetMenuState/GetMenuItemInfoW on the live popup. */
    toggle_native = GetMenuState(popup, U_TOGGLE_COMMAND, MF_BYCOMMAND);
    display_native = GetMenuState(popup, U_DISPLAY_COMMAND, MF_BYCOMMAND);
    memset(&duration_parent, 0, sizeof duration_parent);
    duration_parent.cbSize = sizeof duration_parent;
    duration_parent.fMask = MIIM_STATE | MIIM_SUBMENU;
    duration_parent_ok = duration_menu != NULL && duration_position >= 0 &&
                         GetMenuItemInfoW(popup, (UINT)duration_position, TRUE, &duration_parent);
    if (battery_menu != NULL) {
        threshold_enabled = 1;
        for (index = 0; index < 3; index++) {
            if (GetMenuState(battery_menu, u_threshold_commands[index], MF_BYCOMMAND) == (UINT)-1) {
                threshold_enabled = 0;
            }
        }
    }
    toggle_checked = (toggle_native & MF_CHECKED) != 0 ? 1 : 0;
    display_checked = (display_native != (UINT)-1 && (display_native & MF_CHECKED) != 0) ? 1 : 0;
    display_enabled = menu_enabled_flag(display_native);
    duration_enabled = !duration_parent_ok ? -1 : (menu_state_disabled(duration_parent.fState) ? 0 : 1);
    (void)unsleep_fmt_a(line, sizeof line,
                           "menu_native toggle_checked=%d,display_checked=%d,display_enabled=%d,"
                           "duration_enabled=%d,threshold_enabled=%d",
                           toggle_checked, display_checked, display_enabled, duration_enabled,
                           threshold_enabled);
    log_a(line);

    /* Observable summary so external verification can compare the menu marks
     * with the model state without reading internal fields. */
    (void)unsleep_fmt_a(line, sizeof line,
                           "menu state checked=%d display_checked=%d display_enabled=%d threshold=%d "
                           "duration=%s duration_enabled=%d",
                           unsleep_model_running(&self->model) ? 1 : 0,
                           unsleep_model_display_selected(&self->model) ? 1 : 0,
                           unsleep_model_running(&self->model) ? 1 : 0,
                           unsleep_model_threshold(&self->model),
                           duration_name(unsleep_model_duration(&self->model)),
                           unsleep_model_running(&self->model) ? 1 : 0);
    log_a(line);
}

/* Opens the single native popup. State is written before the menu shows and
 * rewritten by WM_ENTERMENULOOP if the session changed meanwhile. */
static void show_menu(app *self)
{
    HMENU menu;
    HMENU popup;
    POINT point;
    UINT selected;

    menu = LoadMenuW(self->instance, MAKEINTRESOURCEW(u_menu_resource));
    if (menu == NULL) {
        log_a("menu load failed");
        return;
    }
    popup = GetSubMenu(menu, 0);
    if (popup == NULL) {
        log_a("menu popup missing");
        DestroyMenu(menu);
        return;
    }
    /* Recorded before TrackPopupMenu so WM_ENTERMENULOOP/WM_COMMAND handling can
     * reach the same popup while it is on screen. */
    self->open_popup = popup;
    apply_menu_state(self, popup);
    memset(&point, 0, sizeof point);
    (void)GetCursorPos(&point);
    (void)SetForegroundWindow(self->window);
    selected = TrackPopupMenu(popup, TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                              point.x, point.y, 0, self->window, NULL);
    self->open_popup = NULL;
    (void)PostMessageW(self->window, WM_NULL, 0, 0);
    /* The menu is destroyed exactly once here; a WM_CLOSE during the popup only
     * clears open_popup in WM_DESTROY, so no handle is leaked or double freed. */
    DestroyMenu(menu);
    if (selected != 0) command(self, selected);
}

static void command(app *self, UINT id)
{
    char line[U_LINE];

    if (is_duration_command(id)) {
        select_duration(self, duration_for_command(id));
        return;
    }
    switch (id) {
    case U_TOGGLE_COMMAND:
        /* Decide the user's intent before touching battery state: a stop must
         * never turn into a restart as a side effect of sampling. */
        if (unsleep_model_running(&self->model)) {
            unsleep_model_stop(&self->model, UNSLEEP_STOP_MANUAL);
            (void)unsleep_fmt_a(line, sizeof line, "user stopped keep-awake reason=%s",
                                   reason_name(unsleep_model_stop_reason(&self->model)));
            log_a(line);
        } else {
            /* Manual start samples immediately in this same event instead of
             * relying on the cached periodic sample (up to 1 s old). */
            unsleep_battery_sample sample;
            sample = sample_battery();
            unsleep_model_observe(&self->model, &sample);
            if (unsleep_model_start(&self->model)) {
                log_a("user started keep-awake");
            } else {
                (void)unsleep_fmt_a(line, sizeof line, "user start refused reason=%s",
                                       reason_name(unsleep_model_stop_reason(&self->model)));
                log_a(line);
            }
        }
        after_change(self);
        break;
    case 40003U:
    case 40004U:
    case 40005U:
        select_threshold(self, threshold_for_command(id));
        break;
    case U_DISPLAY_COMMAND:
        toggle_display(self);
        break;
    case U_EXIT_COMMAND:
        (void)PostMessageW(self->window, WM_CLOSE, 0, 0);
        break;
    default:
        break;
    }
}

/* Screen keep-awake is a this-session option and never persisted. */
static void toggle_display(app *self)
{
    switch (unsleep_model_toggle_display(&self->model)) {
    case UNSLEEP_DISPLAY_ENABLED:
        log_a("user enabled screen keep-awake for this session; requesting display");
        break;
    case UNSLEEP_DISPLAY_DEFERRED_LOCKED:
        log_a("user enabled screen keep-awake; deferred until the session is known unlocked");
        break;
    case UNSLEEP_DISPLAY_DISABLED:
        log_a("user disabled screen keep-awake; requesting display release");
        break;
    case UNSLEEP_DISPLAY_REJECTED_STOPPED:
        log_a("screen keep-awake toggle ignored while stopped");
        break;
    }
    after_change(self);
}

/* The duration selection is a this-session option: it restarts the countdown
 * from the current monotonic moment, is only selectable while running, and is
 * never written to the settings file. */
static void select_duration(app *self, unsleep_duration duration)
{
    char line[U_LINE];
    int has_remaining;
    unsigned long remaining;

    switch (unsleep_model_set_duration(&self->model, duration)) {
    case UNSLEEP_DURATION_UPDATED:
        has_remaining = unsleep_model_remaining_time(&self->model, &remaining);
        (void)unsleep_fmt_a(line, sizeof line, "user selected duration=%s remaining=%ld",
                               duration_name(duration), has_remaining ? (long)remaining : -1L);
        log_a(line);
        break;
    case UNSLEEP_DURATION_UNCHANGED:
        (void)unsleep_fmt_a(line, sizeof line, "duration %s already selected", duration_name(duration));
        log_a(line);
        break;
    case UNSLEEP_DURATION_REJECTED_STOPPED:
        log_a("duration change ignored while stopped");
        break;
    case UNSLEEP_DURATION_REJECTED:
        log_a("duration change rejected");
        break;
    }
    after_change(self);
}

/* A threshold selection samples the battery in this same event so a new higher
 * threshold can stop a running session immediately. Only a real user change
 * writes the settings file. */
static void select_threshold(app *self, int percent)
{
    unsleep_battery_sample sample;
    unsleep_threshold_change change;
    unsleep_threshold_save_status saved;
    char line[U_LINE];

    if (percent == 0) return;
    if (unsleep_model_threshold(&self->model) == percent) {
        (void)unsleep_fmt_a(line, sizeof line, "threshold %d already selected; not saved", percent);
        log_a(line);
        after_change(self);
        return;
    }
    sample = sample_battery();
    unsleep_model_observe(&self->model, &sample);
    (void)unsleep_fmt_a(line, sizeof line,
                           "threshold %d sampled ac=%s presence=%s percent=%d read_failed=%d", percent,
                           ac_name(sample.ac), presence_name(sample.presence),
                           sample.percent_known ? sample.percent : -1, sample.read_failed ? 1 : 0);
    log_a(line);

    change = unsleep_model_set_threshold(&self->model, percent);
    if (change == UNSLEEP_THRESHOLD_CHANGE_REJECTED || change == UNSLEEP_THRESHOLD_CHANGE_UNCHANGED) {
        (void)unsleep_fmt_a(line, sizeof line, "threshold %d refused; keeping %d", percent,
                               unsleep_model_threshold(&self->model));
        log_a(line);
        after_change(self);
        return;
    }
    saved = unsleep_save_threshold(self->settings_file, percent);
    unsleep_model_set_threshold_persisted(&self->model, saved == UNSLEEP_THRESHOLD_SAVED);
    (void)unsleep_fmt_a(line, sizeof line, "settings save status=%s threshold=%d",
                           save_status_name(saved), percent);
    log_a(line);
    if (saved != UNSLEEP_THRESHOLD_SAVED) {
        /* Keep the in-memory selection; the tooltip reports it as unsaved. */
        log_a("settings write failed; keeping the in-memory threshold and reporting unsaved");
    }
    if (change == UNSLEEP_THRESHOLD_CHANGE_STOPPED) {
        (void)unsleep_fmt_a(line, sizeof line, "threshold change stopped the session reason=%s",
                               reason_name(unsleep_model_stop_reason(&self->model)));
        log_a(line);
    }
    after_change(self);
}

/* --- entry point --------------------------------------------------------- */

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command_line, int show)
{
    HANDLE mutex;
    app self;
    int code;
    char line[U_LINE];

    (void)previous;
    (void)command_line;
    (void)show;

    mutex = CreateMutexW(NULL, FALSE, u_instance_mutex);
    if (mutex == NULL) {
        (void)unsleep_fmt_a(line, sizeof line, "fatal: single-instance mutex failed (%lu)",
                               (unsigned long)GetLastError());
        log_a(line);
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        log_a("another instance is running; exiting without changing it");
        return 0;
    }
    app_init(&self, instance);
    code = app_run(&self);
    app_shutdown(&self);
    CloseHandle(mutex);
    return code;
}
