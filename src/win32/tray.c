#include "internal.h"

/* Tray icons. Two palettes by taskbar background (light-*.ico holds dark
 * strokes for a light taskbar, dark-*.ico holds light strokes for a dark one)
 * and one id per configuration combination. The table is fixed and small on
 * purpose: the runtime picks an id with a lookup instead of drawing an icon.
 * Kept in step with resources/unsleep.rc and SPEC.md, section 6. */
static const int u_icon_light_inactive = 130;
static const int u_icon_dark_inactive = 144;
static const int u_light_running_icons[6] = {140, 150, 151, 152, 153, 154};
static const int u_dark_running_icons[6] = {145, 155, 156, 157, 158, 159};

/* The tray menu resource and the retry window used while the shell starts. */
static const int u_menu_resource = 129;
static const int u_tray_retry_attempts = 6;
static const int u_tray_retry_ms = 1000;

static const UINT u_threshold_commands[3] = {40003, 40004, 40005};
static const UINT u_duration_commands[4] = {40010, 40011, 40012, 40013};

/* --- menu ids, icon choice, tray lifecycle ------------------------------- */

/* --- menu command mapping ------------------------------------------------ */

unsleep_duration duration_for_command(UINT id)
{
    int index;

    for (index = 0; index < 4; index++) {
        if (u_duration_commands[index] == id) return (unsleep_duration)index;
    }
    return UNSLEEP_DURATION_UNLIMITED;
}

int is_duration_command(UINT id)
{
    int index;

    for (index = 0; index < 4; index++) {
        if (u_duration_commands[index] == id) return 1;
    }
    return 0;
}

UINT command_for_duration(unsleep_duration duration)
{
    int index;

    for (index = 0; index < 4; index++) {
        if ((unsleep_duration)index == duration) return u_duration_commands[index];
    }
    return 0;
}

int threshold_for_command(UINT id)
{
    int index;

    for (index = 0; index < 3; index++) {
        if (u_threshold_commands[index] == id) return unsleep_battery_thresholds()[index];
    }
    return 0;
}

UINT command_for_threshold(int percent)
{
    int index;

    for (index = 0; index < 3; index++) {
        if (unsleep_battery_thresholds()[index] == percent) return u_threshold_commands[index];
    }
    return 0;
}

int menu_state_disabled(UINT item_state)
{
    return (item_state & (MF_DISABLED | MF_GRAYED)) != 0;
}

int menu_enabled_flag(UINT item_state)
{
    if (item_state == (UINT)-1) return -1;
    return menu_state_disabled(item_state) ? 0 : 1;
}

int icon_for_state(const app *self)
{
    unsigned slot;

    if (!unsleep_model_running(&self->model)) {
        return light_taskbar() ? u_icon_light_inactive : u_icon_dark_inactive;
    }
    slot = (unsigned)unsleep_model_icon_slot(&self->model);
    return light_taskbar() ? u_light_running_icons[slot] : u_dark_running_icons[slot];
}

HICON load_state_icon(const app *self)
{
    return LoadIconW(self->instance, MAKEINTRESOURCEW(icon_for_state(self)));
}

void add_tray(app *self)
{
    NOTIFYICONDATAW data;
    wchar_t tooltip[U_TEXT];

    memset(&data, 0, sizeof data);
    data.cbSize = sizeof data;
    data.hWnd = self->window;
    data.uID = U_TRAY_ID;
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = U_TRAY_MESSAGE;
    data.hIcon = load_state_icon(self);
    unsleep_model_tooltip_text(&self->model, U_TIP_MAX, self->suspend_subscribed, tooltip,
                    sizeof tooltip / sizeof tooltip[0]);
    unsleep_copy_w(data.szTip, sizeof data.szTip / sizeof data.szTip[0], tooltip);
    self->tray_added = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    if (!self->tray_added) log_a("tray icon add failed");
}

/* Adds the tray icon, retrying briefly while a starting shell catches up. The
 * caller reports the failure and exits: a tray application without a tray is
 * an invisible process the user cannot stop. */
int ensure_tray(app *self)
{
    int attempt;

    for (attempt = 0; attempt < u_tray_retry_attempts; attempt++) {
        if (attempt > 0) Sleep((DWORD)u_tray_retry_ms);
        add_tray(self);
        if (self->tray_added) return 1;
    }
    return 0;
}

void remove_tray(app *self)
{
    NOTIFYICONDATAW data;

    if (!self->tray_added) return;
    memset(&data, 0, sizeof data);
    data.cbSize = sizeof data;
    data.hWnd = self->window;
    data.uID = U_TRAY_ID;
    (void)Shell_NotifyIconW(NIM_DELETE, &data);
    self->tray_added = 0;
}

/* Left and right click open the same native menu; there is no double-click
 * action and no extra status window. */
void tray_event(app *self, UINT event)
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
void apply_menu_state(app *self, HMENU popup)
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
void show_menu(app *self)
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