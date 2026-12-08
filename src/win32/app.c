#include "internal.h"

static const wchar_t u_window_class[] = L"UnsleepTrayHost";
static const wchar_t u_window_title[] = L"Unsleep";
static const wchar_t u_instance_mutex[] = L"Local\\Unsleep.SingleInstance";

static const UINT_PTR u_tick_timer = 1;
/* Deadline and power check, well inside the 1 s target and the 5 s ceiling. */
static const int u_tick_interval_ms = 500;
/* Posted to itself once the tray exists, to surface a failed suspend
 * registration; see the suspend_note_message case in handle_message(). */
static const UINT u_suspend_note_message = WM_APP + 2;
static const int u_icon_app = 128;

/* --- application lifecycle and orchestration ----------------------------- */

/* --- application --------------------------------------------------------- */

unsigned long app_clock(void *context)
{
    (void)context;
    return (unsigned long)GetTickCount();
}

void app_init(app *self, HINSTANCE instance)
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
void app_shutdown(app *self)
{
    if (self->window != NULL && IsWindow(self->window)) DestroyWindow(self->window);
    unregister_suspend_notification(self);
    unregister_session_notification(self);
    remove_tray(self);
    release_request(self);
}

int app_run(app *self)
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
    return result < 0 ? 1 : 0;
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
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


LRESULT handle_message(app *self, HWND window, UINT message, WPARAM wparam, LPARAM lparam)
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
    if (message == U_TRAY_MESSAGE) {
        tray_event(self, LOWORD(lparam));
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

LRESULT power_broadcast(app *self, WPARAM event)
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

void session_change(app *self, WPARAM event)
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

void tick(app *self)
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

void after_change(app *self)
{
    reconcile(self);
    refresh(self);
    /* A menu can be open while a timer, battery, power or session event stops the
     * session; update its marks immediately. */
    if (self->open_popup != NULL) apply_menu_state(self, self->open_popup);
    flush_notifications(self);
}

/* Loads the persisted threshold (or the 20% default when the file is missing,
 * unreadable or invalid) before the first battery check. */
void load_settings(app *self)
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
void reconcile(app *self)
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
void release_request(app *self)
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

void refresh(app *self)
{
    wchar_t tooltip[U_TEXT];
    wchar_t line[U_TEXT];
    int icon_id;
    int has_remaining;
    unsigned long remaining;
    char icon_line[U_LINE];
    char state_line[U_LINE];

    unsleep_model_tooltip_text(&self->model, U_TIP_MAX, self->suspend_subscribed, tooltip,
                    sizeof tooltip / sizeof tooltip[0]);
    icon_id = icon_for_state(self);

    if (self->tray_added) {
        NOTIFYICONDATAW data;
        memset(&data, 0, sizeof data);
        data.cbSize = sizeof data;
        data.hWnd = self->window;
        data.uID = U_TRAY_ID;
        data.uFlags = NIF_ICON | NIF_TIP;
        data.hIcon = load_state_icon(self);
        unsleep_copy_w(data.szTip, sizeof data.szTip / sizeof data.szTip[0], tooltip);
        if (!Shell_NotifyIconW(NIM_MODIFY, &data)) log_a("tray update failed");
    }
    if (wcscmp(tooltip, self->last_tooltip) != 0) {
        unsleep_copy_w(self->last_tooltip, sizeof self->last_tooltip / sizeof self->last_tooltip[0], tooltip);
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
                           icon_id, light_taskbar() ? "light" : "dark", (unsigned)unsleep_model_icon_badges(&self->model),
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

void flush_notifications(app *self)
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

void balloon(app *self, const wchar_t *text)
{
    NOTIFYICONDATAW data;

    memset(&data, 0, sizeof data);
    data.cbSize = sizeof data;
    data.hWnd = self->window;
    data.uID = U_TRAY_ID;
    data.uFlags = NIF_INFO;
    unsleep_copy_w(data.szInfo, sizeof data.szInfo / sizeof data.szInfo[0], text);
    unsleep_copy_w(data.szInfoTitle, sizeof data.szInfoTitle / sizeof data.szInfoTitle[0], L"Unsleep");
    data.dwInfoFlags = NIIF_INFO;
    data.uTimeout = 10000;
    if (!Shell_NotifyIconW(NIM_MODIFY, &data)) log_a("tray notification failed");
}

void command(app *self, UINT id)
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
void toggle_display(app *self)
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
void select_duration(app *self, unsleep_duration duration)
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
void select_threshold(app *self, int percent)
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