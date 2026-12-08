#ifndef UNSLEEP_WIN32_INTERNAL_H
#define UNSLEEP_WIN32_INTERNAL_H

/* Declarations shared by the three translation units of the Windows adapter:
 * app (window, message loop, orchestration), tray (icon, menu, tooltip) and
 * system (battery, session lock, power notifications, logging). Each of them
 * includes this header; anything only one file uses stays private to it.
 *
 * C17 in ISO mode, written conservatively: block comments, declarations at the
 * top of a block. See docs/adr/0008-c17-conservative-subset.md.
 */

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <string.h>
#include <wchar.h>
#include <wtsapi32.h>

#include "unsleep/core.h"
#include "unsleep/settings.h"
#include "unsleep/strings.h"
#include "unsleep/text.h"

#define U_LINE 512  /* narrow trace lines */
#define U_TEXT 512  /* wide text assembled before logging */
#define U_PATH 4096 /* executable and settings paths */

/* Command ids shared by the menu builder and the command handler. */
#define U_TOGGLE_COMMAND 40001U
#define U_EXIT_COMMAND 40002U
#define U_DISPLAY_COMMAND 40006U

/* The tray icon is the only control surface. */
#define U_TRAY_ID 1U
#define U_TRAY_MESSAGE (WM_APP + 1)
/* NOTIFYICONDATAW::szTip is 128 wide characters including the terminator. */
#define U_TIP_MAX 127

typedef struct app {
    HINSTANCE instance;
    HWND window;
    unsleep_model model;
    wchar_t settings_file[U_PATH];
    int tray_added;
    /* What Windows currently holds, as opposed to what the model intends: a
     * stop clears the model's "confirmed" immediately, but the power request
     * stays applied until the release action succeeds. Both flags are cleared
     * only after SetThreadExecutionState(ES_CONTINUOUS) returns success. */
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
     * unsleep_model_tooltip_text() so the tray states the limitation while
     * running. */
    int suspend_subscribed;
    wchar_t last_tooltip[U_TEXT];
    char last_icon_line[U_LINE];
    char last_state_line[U_LINE];
    /* Non-owning: set only while TrackPopupMenu runs. */
    HMENU open_popup;
    UINT taskbar_created;
} app;

void log_a(const char *text);
void log_utf8(const wchar_t *text);
int executable_path(wchar_t *out, size_t capacity);
int light_taskbar(void);
unsleep_battery_sample sample_battery(void);
int query_session_locked(int *locked);
const char *load_status_name(unsleep_threshold_load_status status);
const char *save_status_name(unsleep_threshold_save_status status);
const char *session_name(unsleep_session_state state);
const char *reason_name(unsleep_stop_reason reason);
const char *ac_name(unsleep_ac_state state);
const char *presence_name(unsleep_battery_presence presence);
const char *duration_name(unsleep_duration duration);
unsleep_duration duration_for_command(UINT id);
int is_duration_command(UINT id);
UINT command_for_duration(unsleep_duration duration);
int threshold_for_command(UINT id);
UINT command_for_threshold(int percent);
void suspend_registration_line(char *out, size_t capacity, const char *state, int release,
                                      unsigned long error);
void log_suspend_registration(const char *state, int release, unsigned long error);
void log_suspend_release_failure(unsigned long error);
void log_session_release_failure(unsigned long error);
int menu_state_disabled(UINT item_state);
int menu_enabled_flag(UINT item_state);
unsigned long app_clock(void *context);
void app_init(app *self, HINSTANCE instance);
void app_shutdown(app *self);
int app_run(app *self);
LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
LRESULT handle_message(app *self, HWND window, UINT message, WPARAM wparam, LPARAM lparam);
LRESULT power_broadcast(app *self, WPARAM event);
void session_change(app *self, WPARAM event);
void tick(app *self);
void after_change(app *self);
void register_session_notifications(app *self);
void register_suspend_notification(app *self);
void unregister_suspend_notification(app *self);
void unregister_session_notification(app *self);
void load_settings(app *self);
void reconcile(app *self);
void release_request(app *self);
int icon_for_state(const app *self);
HICON load_state_icon(const app *self);
void refresh(app *self);
void flush_notifications(app *self);
void balloon(app *self, const wchar_t *text);
void add_tray(app *self);
int ensure_tray(app *self);
void remove_tray(app *self);
void tray_event(app *self, UINT event);
void apply_menu_state(app *self, HMENU popup);
void show_menu(app *self);
void command(app *self, UINT id);
void toggle_display(app *self);
void select_duration(app *self, unsleep_duration duration);
void select_threshold(app *self, int percent);
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command_line, int show);

#endif
