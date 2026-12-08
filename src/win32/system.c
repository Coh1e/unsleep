#include "internal.h"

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


/* --- names --------------------------------------------------------------- */

const char *load_status_name(unsleep_threshold_load_status status)
{
    switch (status) {
    case UNSLEEP_THRESHOLD_LOADED: return "loaded";
    case UNSLEEP_THRESHOLD_MISSING: return "missing";
    case UNSLEEP_THRESHOLD_INVALID: return "invalid";
    case UNSLEEP_THRESHOLD_READ_FAILED: return "read_failed";
    }
    return "unknown";
}

const char *save_status_name(unsleep_threshold_save_status status)
{
    switch (status) {
    case UNSLEEP_THRESHOLD_SAVED: return "saved";
    case UNSLEEP_THRESHOLD_INVALID_VALUE: return "invalid_value";
    case UNSLEEP_THRESHOLD_WRITE_FAILED: return "write_failed";
    }
    return "unknown";
}

const char *session_name(unsleep_session_state state)
{
    switch (state) {
    case UNSLEEP_SESSION_UNKNOWN: return "unknown";
    case UNSLEEP_SESSION_UNLOCKED: return "unlocked";
    case UNSLEEP_SESSION_LOCKED: return "locked";
    }
    return "unknown";
}

const char *reason_name(unsleep_stop_reason reason)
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

const char *ac_name(unsleep_ac_state state)
{
    switch (state) {
    case UNSLEEP_AC_UNKNOWN: return "unknown";
    case UNSLEEP_AC_PLUGGED: return "plugged";
    case UNSLEEP_AC_UNPLUGGED: return "unplugged";
    }
    return "unknown";
}

const char *presence_name(unsleep_battery_presence presence)
{
    switch (presence) {
    case UNSLEEP_BATTERY_UNKNOWN: return "unknown";
    case UNSLEEP_BATTERY_ABSENT: return "absent";
    case UNSLEEP_BATTERY_PRESENT: return "present";
    }
    return "unknown";
}

const char *duration_name(unsleep_duration duration)
{
    switch (duration) {
    case UNSLEEP_DURATION_UNLIMITED: return "unlimited";
    case UNSLEEP_DURATION_MINUTES_30: return "30m";
    case UNSLEEP_DURATION_HOURS_1: return "1h";
    case UNSLEEP_DURATION_HOURS_2: return "2h";
    }
    return "unknown";
}

/* --- system sampling, logging and power notifications -------------------- */


void log_a(const char *text)
{
    char line[U_LINE * 2];

    if (!(unsleep_fmt_a(line, sizeof line, "Unsleep: %s\n", text))) {
        OutputDebugStringA("Unsleep: <log line unavailable>\n");
        return;
    }
    OutputDebugStringA(line);
}

void log_utf8(const wchar_t *text)
{
    char utf8[U_TEXT * 3];
    int size;

    if (text[0] == L'\0') return;
    size = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, (int)sizeof utf8, NULL, NULL);
    if (size <= 0) return;
    log_a(utf8);
}

int executable_path(wchar_t *out, size_t capacity)
{
    DWORD length;

    length = GetModuleFileNameW(NULL, out, (DWORD)capacity);
    if (length == 0 || length >= capacity) return 0;
    out[length] = L'\0';
    return 1;
}

int light_taskbar(void)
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

unsleep_battery_sample sample_battery(void)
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
int query_session_locked(int *locked)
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

/* --- diagnostics --------------------------------------------------------- */

/* One-line, space-free record of the suspend/resume subscription, so a verifier
 * can tell a real registration (`registered`) from a failed one (`failed`, with
 * the Win32 error). `release` records the unregister result: -1 not attempted,
 * 0 failed, 1 done. */
void suspend_registration_line(char *out, size_t capacity, const char *state, int release,
                                      unsigned long error)
{
    (void)unsleep_fmt_a(out, capacity,
                           "suspend_registration state=%s api=RegisterSuspendResumeNotification "
                           "flag=DEVICE_NOTIFY_WINDOW_HANDLE release=%d error=%lu",
                           state, release, error);
}

void log_suspend_registration(const char *state, int release, unsigned long error)
{
    char line[U_LINE];

    suspend_registration_line(line, sizeof line, state, release, error);
    log_a(line);
}

void log_suspend_release_failure(unsigned long error)
{
    char line[U_LINE];

    (void)unsleep_fmt_a(line, sizeof line, "suspend notification unregister failed (%lu)", error);
    log_a(line);
}

void log_session_release_failure(unsigned long error)
{
    char line[U_LINE];

    (void)unsleep_fmt_a(line, sizeof line, "session notification unregister failed (%lu)", error);
    log_a(line);
}

/* Registers for lock/unlock notifications and reads the initial lock state
 * before any display request can be considered. A session that is already
 * locked is therefore never assumed to be unlocked. */
void register_session_notifications(app *self)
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
void register_suspend_notification(app *self)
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
void unregister_suspend_notification(app *self)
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
void unregister_session_notification(app *self)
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