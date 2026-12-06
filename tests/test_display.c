#include "test_harness.h"
#include "test_support.h"

#include <wchar.h>

/* The C model exposes take_notifications() directly, while u_driver_drain()
 * both executes queued actions and collects notifications. A check that drains
 * actions would hide a queued action from the take_actions() check that follows
 * it, so notifications are collected here without touching the action queue. */

static void observe_battery(u_driver *driver, unsleep_battery_sample sample)
{
    unsleep_model_observe(&driver->model, &sample);
}

static int collect_notifications(u_driver *driver)
{
    wchar_t texts[UNSLEEP_NOTIFICATION_COUNT][UNSLEEP_NOTIFICATION_CAPACITY];
    int taken;
    int i;

    taken = unsleep_model_take_notifications(&driver->model, texts, UNSLEEP_NOTIFICATION_COUNT);
    for (i = 0; i < taken; i++) {
        if (driver->notification_count >= U_DRIVER_NOTIFICATIONS) break;
        wcscpy(driver->notifications[driver->notification_count], texts[i]);
        driver->notification_count++;
    }
    return taken;
}

/* --- display defaults, toggle, lock and stop paths ------------------------ */

static void display_defaults_and_toggle(void)
{
    u_driver driver;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int action_count;

    u_driver_init(&driver, 20);
    observe_battery(&driver, u_no_battery());
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(!unsleep_model_display_selected(&driver.model), "Screen keep-awake defaults to off");
    CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_REJECTED_STOPPED,
              "Screen keep-awake cannot be selected while stopped");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Stopped display toggle queues nothing");
    CHECK_MSG(!unsleep_model_display_selected(&driver.model), "Rejected display toggle keeps the option off");

    CHECK_MSG(unsleep_model_start(&driver.model), "Start before enabling screen keep-awake");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_SYSTEM,
              "Start applies only the system request");
    unsleep_model_on_request_result(&driver.model, 1, 0);
    CHECK_MSG(!unsleep_model_display_selected(&driver.model), "Start keeps screen keep-awake off");
    CHECK_MSG(u_status_contains(&driver.model, L"允许息屏"),
              "Default running status allows the display to sleep");
    CHECK_MSG(!u_status_contains(&driver.model, L"屏幕请求"), "No screen request is claimed by default");

    CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
              "Enabling screen keep-awake queues a request");
    CHECK_MSG(unsleep_model_display_selected(&driver.model),
              "Selection is recorded before the system result");
    CHECK_MSG(!unsleep_model_display_confirmed(&driver.model),
              "Selection alone is not reported as a confirmed request");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_DISPLAY,
              "Enabling queues the display request");
    CHECK_MSG(u_status_contains(&driver.model, L"正在请求屏幕常亮"),
              "Pending display request is shown honestly");
    unsleep_model_on_display_result(&driver.model, 1, 0);
    CHECK_MSG(unsleep_model_display_confirmed(&driver.model), "Accepted display request is confirmed");
    CHECK_MSG(u_status_contains(&driver.model, L"系统及屏幕请求已接受"),
              "Confirmed display request is shown separately from the system request");
    CHECK_MSG(!u_status_contains(&driver.model, L"允许息屏"),
              "Confirmed display request no longer allows screen off");

    CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_DISABLED,
              "Disabling keeps the option off");
    CHECK_MSG(!unsleep_model_display_selected(&driver.model) && !unsleep_model_display_confirmed(&driver.model),
              "Disabling clears selection and confirmation");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE_DISPLAY,
              "Disabling releases only the display request");
    CHECK_MSG(unsleep_model_running(&driver.model) && unsleep_model_request_confirmed(&driver.model),
              "Disabling keeps the system request running");
    unsleep_model_on_display_release_result(&driver.model, 1, 0);
    CHECK_MSG(!unsleep_model_display_release_unconfirmed(&driver.model), "Display release is confirmed");
    CHECK_MSG(u_status_contains(&driver.model, L"允许息屏"), "Running status returns to display-off");
}

static void display_lock_and_unlock(void)
{
    u_driver driver;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int action_count;
    int releases_before_lock;

    u_driver_init(&driver, 20);
    observe_battery(&driver, u_no_battery());
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(unsleep_model_start(&driver.model), "Start before lock checks");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
              "Enable display before locking");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_display_confirmed(&driver.model), "Display request confirmed before locking");

    releases_before_lock = driver.releases;
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_LOCKED);
    CHECK_MSG(unsleep_model_session_state(&driver.model) == UNSLEEP_SESSION_LOCKED,
              "Lock state getter reports locked");
    CHECK_MSG(unsleep_model_running(&driver.model), "Lock does not stop the keep-awake session");
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model), "Lock keeps the system request confirmed");
    CHECK_MSG(unsleep_model_display_selected(&driver.model), "Lock keeps this session's display selection");
    CHECK_MSG(!unsleep_model_display_confirmed(&driver.model), "Lock withdraws the confirmed display request");
    CHECK_MSG(u_status_contains(&driver.model, L"锁屏期间已释放屏幕请求"),
              "Lock status reports the display release");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE_DISPLAY,
              "Lock releases only the display request");
    CHECK_MSG(driver.releases == releases_before_lock,
              "Lock queues no full release before the adapter result");
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_LOCKED);
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Repeated lock events queue nothing");
    unsleep_model_on_display_release_result(&driver.model, 1, 0);
    CHECK_MSG(!unsleep_model_display_release_unconfirmed(&driver.model), "Lock display release is confirmed");

    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_DISPLAY,
              "Unlock restores the display request when still selected");
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Repeated unlock events do not duplicate the request");
    unsleep_model_on_display_result(&driver.model, 1, 0);
    CHECK_MSG(unsleep_model_display_confirmed(&driver.model), "Restored display request is confirmed");
    CHECK_MSG(unsleep_model_running(&driver.model) && unsleep_model_request_confirmed(&driver.model),
              "Unlock keeps the system session");

    /* A lock that arrives while the display request is still in flight must
     * not leave the display held after the late success. */
    CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_DISABLED,
              "Disable before the pending-lock case");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
              "Request display again");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_DISPLAY,
              "Display request is pending");
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_LOCKED);
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Lock while pending queues no second request");
    unsleep_model_on_display_result(&driver.model, 1, 0);
    CHECK_MSG(!unsleep_model_display_confirmed(&driver.model),
              "Late display success after lock is not confirmed");
    CHECK_MSG(unsleep_model_running(&driver.model) && unsleep_model_request_confirmed(&driver.model),
              "Late display success keeps the system session");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE_DISPLAY,
              "Late display success after lock is withdrawn");
    unsleep_model_on_display_release_result(&driver.model, 1, 0);

    /* Lock/unlock while stopped never applies or restores anything. */
    unsleep_model_stop(&driver.model, UNSLEEP_STOP_MANUAL);
    u_driver_drain(&driver);
    CHECK_MSG(!unsleep_model_display_selected(&driver.model), "Stop clears the display selection");
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_LOCKED);
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Lock while stopped queues nothing");
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Unlock while stopped queues nothing");
    CHECK_MSG(!unsleep_model_running(&driver.model), "Session events while stopped never restart");
}

static void display_stop_paths(void)
{
    /* Manual and sleep stops clear the option; the next start is display-off. */
    {
        u_driver driver;
        unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
        int action_count;

        u_driver_init(&driver, 20);
        observe_battery(&driver, u_no_battery());
        unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
        CHECK_MSG(unsleep_model_start(&driver.model), "Manual stop path starts");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
                  "Enable before manual stop");
        u_driver_drain(&driver);
        unsleep_model_stop(&driver.model, UNSLEEP_STOP_MANUAL);
        CHECK_MSG(!unsleep_model_display_selected(&driver.model), "Manual stop clears the display option");
        action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
                  "Manual stop releases both requests");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_start(&driver.model), "Restart after manual stop");
        action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_SYSTEM,
                  "Restart defaults to display-off");
    }
    {
        u_driver driver;
        unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
        int action_count;

        u_driver_init(&driver, 20);
        observe_battery(&driver, u_no_battery());
        unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
        CHECK_MSG(unsleep_model_start(&driver.model), "Sleep stop path starts");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
                  "Enable before sleep stop");
        u_driver_drain(&driver);
        unsleep_model_stop(&driver.model, UNSLEEP_STOP_SLEEP);
        CHECK_MSG(!unsleep_model_display_selected(&driver.model), "Sleep stop clears the display option");
        action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
                  "Sleep stop releases both requests");
        u_driver_drain(&driver);
        CHECK_MSG(!unsleep_model_running(&driver.model), "Sleep stop stays stopped");
    }
    /* Low-battery stop (including a threshold-driven stop) clears the option. */
    {
        u_driver driver;
        unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
        int action_count;

        u_driver_init(&driver, 20);
        observe_battery(&driver, u_battery(UNSLEEP_AC_UNPLUGGED, 1, 50));
        unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
        CHECK_MSG(unsleep_model_start(&driver.model), "Battery stop path starts");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
                  "Enable before low battery");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_display_confirmed(&driver.model), "Display confirmed before low battery");
        observe_battery(&driver, u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20));
        CHECK_MSG(!unsleep_model_running(&driver.model),
                  "Low battery stops the session with display enabled");
        CHECK_MSG(!unsleep_model_display_selected(&driver.model), "Low battery clears the display option");
        action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
                  "Low battery releases both requests");
        (void)collect_notifications(&driver);
        CHECK_MSG(u_contains(&driver, L"电量低"), "Low battery notifies once");
        observe_battery(&driver, u_battery(UNSLEEP_AC_PLUGGED, 1, 100));
        CHECK_MSG(unsleep_model_start(&driver.model), "Manual restart after low battery");
        action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_SYSTEM,
                  "Restart after low battery defaults to display-off");
    }
    /* A running threshold change that stops the session also clears the option. */
    {
        u_driver driver;
        unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
        int action_count;

        u_driver_init(&driver, 20);
        observe_battery(&driver, u_battery(UNSLEEP_AC_UNPLUGGED, 1, 25));
        unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
        CHECK_MSG(unsleep_model_start(&driver.model), "Threshold stop path starts");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
                  "Enable before threshold stop");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_set_threshold(&driver.model, 30) == UNSLEEP_THRESHOLD_CHANGE_STOPPED,
                  "Raised threshold stops the session");
        CHECK_MSG(!unsleep_model_display_selected(&driver.model), "Threshold stop clears the display option");
        action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
                  "Threshold stop releases both requests");
    }
}

static void display_failures(void)
{
    u_driver driver;
    u_driver release;
    u_driver manual;
    u_driver release_full;
    u_driver late;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int action_count;

    /* Display request failure stops the session, revokes the option and makes
     * the next start default to display-off. */
    u_driver_init(&driver, 20);
    observe_battery(&driver, u_no_battery());
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(unsleep_model_start(&driver.model), "Start before display failure");
    u_driver_drain(&driver);
    driver.display_apply_ok = 0;
    CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
              "Request display before failure");
    u_driver_drain(&driver);
    CHECK_MSG(!unsleep_model_running(&driver.model), "Failed display request stops the session");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_REQUEST_FAILED,
              "Display failure reason recorded");
    CHECK_MSG(unsleep_model_failed_request(&driver.model) == UNSLEEP_TARGET_DISPLAY,
              "Failure target is the display request");
    CHECK_MSG(!unsleep_model_display_selected(&driver.model) && !unsleep_model_display_confirmed(&driver.model),
              "Failed display request clears the selection");
    CHECK_MSG(driver.releases == 1, "Failed display request is reverted with a full release");
    CHECK_MSG(u_notification_count(&driver) == 1 && u_contains(&driver, L"屏幕请求失败"),
              "Display failure notifies once with the right request");
    CHECK_MSG(u_status_contains(&driver.model, L"屏幕请求失败"), "Display failure is shown honestly");
    CHECK_MSG(!u_status_contains(&driver.model, L"系统请求失败"),
              "Display failure is not mislabelled as a system failure");
    unsleep_model_on_display_result(&driver.model, 0, 6);
    CHECK_MSG(collect_notifications(&driver) == 0, "Repeated display failure callbacks do not notify");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Repeated display failure callbacks queue nothing");
    driver.display_apply_ok = 1;
    CHECK_MSG(unsleep_model_start(&driver.model), "Start after display failure");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model), "Start after display failure is confirmed");
    CHECK_MSG(!unsleep_model_display_selected(&driver.model),
              "Start after display failure defaults to display-off");

    /* A failed display release during lock stops the session, clears the
     * option and asks for a full release instead of retrying the display-only
     * call. */
    u_driver_init(&release, 20);
    observe_battery(&release, u_no_battery());
    unsleep_model_observe_session(&release.model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(unsleep_model_start(&release.model), "Start before display release failure");
    u_driver_drain(&release);
    CHECK_MSG(unsleep_model_toggle_display(&release.model) == UNSLEEP_DISPLAY_ENABLED,
              "Enable before release failure");
    u_driver_drain(&release);
    release.display_release_ok = 0;
    unsleep_model_observe_session(&release.model, UNSLEEP_SESSION_LOCKED);
    u_driver_drain(&release);
    CHECK_MSG(!unsleep_model_running(&release.model), "Failed display release during lock stops the session");
    CHECK_MSG(unsleep_model_stop_reason(&release.model) == UNSLEEP_STOP_REQUEST_FAILED,
              "Failed display release records the failure reason");
    CHECK_MSG(unsleep_model_failed_request(&release.model) == UNSLEEP_TARGET_DISPLAY,
              "Failed display release reports the display target");
    CHECK_MSG(!unsleep_model_display_selected(&release.model) && !unsleep_model_display_confirmed(&release.model),
              "Failed display release clears the selection");
    CHECK_MSG(release.releases == 1, "Failed display release attempts one full release");
    CHECK_MSG(release.display_releases == 1, "Failed display release is not retried");
    CHECK_MSG(u_notification_count(&release) == 1 && u_contains(&release, L"屏幕请求释放失败"),
              "Failed display release notifies once with the release error");
    CHECK_MSG(u_status_contains(&release.model, L"屏幕请求失败"),
              "Failed display release is shown with the display target");
    unsleep_model_on_display_release_result(&release.model, 0, 7);
    CHECK_MSG(collect_notifications(&release) == 0,
              "Repeated display release failures do not notify again");
    action_count = unsleep_model_take_actions(&release.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Repeated display release failures do not queue retries");
    CHECK_MSG(unsleep_model_start(&release.model), "Restart after a failed display release");
    u_driver_drain(&release);
    CHECK_MSG(!unsleep_model_display_selected(&release.model),
              "Restart after a failed display release defaults to display-off");

    /* The same failure while manually turning the option off stops the session. */
    u_driver_init(&manual, 20);
    observe_battery(&manual, u_no_battery());
    unsleep_model_observe_session(&manual.model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(unsleep_model_start(&manual.model), "Start before manual display-off failure");
    u_driver_drain(&manual);
    CHECK_MSG(unsleep_model_toggle_display(&manual.model) == UNSLEEP_DISPLAY_ENABLED,
              "Enable before manual display-off failure");
    u_driver_drain(&manual);
    manual.display_release_ok = 0;
    CHECK_MSG(unsleep_model_toggle_display(&manual.model) == UNSLEEP_DISPLAY_DISABLED,
              "Manual display-off failure still clears the selection first");
    u_driver_drain(&manual);
    CHECK_MSG(!unsleep_model_running(&manual.model), "Failed manual display-off stops the session");
    CHECK_MSG(unsleep_model_stop_reason(&manual.model) == UNSLEEP_STOP_REQUEST_FAILED,
              "Failed manual display-off records the failure reason");
    CHECK_MSG(manual.releases == 1 && manual.display_releases == 1,
              "Failed manual display-off attempts one full release and no retry");
    CHECK_MSG(u_notification_count(&manual) == 1 && u_contains(&manual, L"屏幕请求释放失败"),
              "Failed manual display-off notifies once");

    /* If the follow-up full release also fails, both release notes stay honest. */
    u_driver_init(&release_full, 20);
    observe_battery(&release_full, u_no_battery());
    unsleep_model_observe_session(&release_full.model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(unsleep_model_start(&release_full.model), "Start before failed follow-up full release");
    u_driver_drain(&release_full);
    CHECK_MSG(unsleep_model_toggle_display(&release_full.model) == UNSLEEP_DISPLAY_ENABLED,
              "Enable before failed follow-up full release");
    u_driver_drain(&release_full);
    release_full.display_release_ok = 0;
    release_full.release_ok = 0;
    unsleep_model_observe_session(&release_full.model, UNSLEEP_SESSION_LOCKED);
    u_driver_drain(&release_full);
    CHECK_MSG(!unsleep_model_running(&release_full.model),
              "Failed full release after display failure stays stopped");
    CHECK_MSG(unsleep_model_release_unconfirmed(&release_full.model) &&
                  unsleep_model_display_release_unconfirmed(&release_full.model),
              "Failed follow-up full release leaves both releases unconfirmed");
    CHECK_MSG(u_status_contains(&release_full.model, L"系统请求释放未确认") &&
                  u_status_contains(&release_full.model, L"屏幕请求释放未确认"),
              "Failed follow-up full release is shown honestly");

    /* A late display success after a stop must not revive the session. */
    u_driver_init(&late, 20);
    observe_battery(&late, u_no_battery());
    unsleep_model_observe_session(&late.model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(unsleep_model_start(&late.model), "Start before late display success");
    u_driver_drain(&late);
    CHECK_MSG(unsleep_model_toggle_display(&late.model) == UNSLEEP_DISPLAY_ENABLED,
              "Request display before late success");
    action_count = unsleep_model_take_actions(&late.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_DISPLAY, "Display request pending");
    unsleep_model_stop(&late.model, UNSLEEP_STOP_MANUAL);
    action_count = unsleep_model_take_actions(&late.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
              "Stop before the late result releases both");
    unsleep_model_on_display_result(&late.model, 1, 0);
    CHECK_MSG(!unsleep_model_running(&late.model), "Late display success does not revive the session");
    CHECK_MSG(!unsleep_model_display_selected(&late.model) && !unsleep_model_display_confirmed(&late.model),
              "Late display success is not recorded as the selection");
    action_count = unsleep_model_take_actions(&late.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
              "Late display success after stop is released again without re-requesting the system");
}

static void stale_action_targets(void)
{
    u_driver driver;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int action_count;

    u_driver_init(&driver, 20);
    observe_battery(&driver, u_no_battery());
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(unsleep_model_start(&driver.model), "Start before stale-action target checks");
    u_driver_drain(&driver);
    CHECK_MSG(!unsleep_model_requires_full_release(&driver.model, UNSLEEP_ACTION_RELEASE_DISPLAY),
              "A running display release stays display-only");
    CHECK_MSG(unsleep_model_requires_full_release(&driver.model, UNSLEEP_ACTION_RELEASE),
              "A full release always targets the system request");

    unsleep_model_stop(&driver.model, UNSLEEP_STOP_MANUAL);
    CHECK_MSG(unsleep_model_requires_full_release(&driver.model, UNSLEEP_ACTION_RELEASE_DISPLAY),
              "A display-only action arriving after stop targets a full release");
    u_driver_drain(&driver);
    CHECK_MSG(!unsleep_model_running(&driver.model) && !unsleep_model_release_unconfirmed(&driver.model),
              "The stale action releases everything without reviving the session");

    unsleep_model_on_display_release_result(&driver.model, 0, 9);
    CHECK_MSG(collect_notifications(&driver) == 0,
              "A late display release failure after stop does not notify");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "A late display release failure after stop queues no retry");
    CHECK_MSG(!unsleep_model_display_release_unconfirmed(&driver.model),
              "A late display release failure after stop does not invent a second release state");
}

static void display_unknown_session_state(void)
{
    u_driver driver;
    u_driver full;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int action_count;

    u_driver_init(&driver, 20);
    observe_battery(&driver, u_no_battery());
    CHECK_MSG(unsleep_model_session_state(&driver.model) == UNSLEEP_SESSION_UNKNOWN,
              "Initial session lock state is not assumed unlocked");
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_LOCKED);
    CHECK_MSG(unsleep_model_session_state(&driver.model) == UNSLEEP_SESSION_LOCKED,
              "A locked initial state is applied from unknown");
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNKNOWN);
    CHECK_MSG(unsleep_model_session_state(&driver.model) == UNSLEEP_SESSION_UNKNOWN,
              "An unknown state can be applied explicitly");
    CHECK_MSG(unsleep_model_start(&driver.model), "Start with an unknown initial session state");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_DEFERRED_LOCKED,
              "Display selection waits while the lock state is unknown");
    CHECK_MSG(unsleep_model_display_selected(&driver.model), "Deferred display selection is remembered");
    CHECK_MSG(!unsleep_model_display_confirmed(&driver.model),
              "Deferred display request is not reported as success");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Deferred display selection queues no request");
    CHECK_MSG(u_status_contains(&driver.model, L"锁定状态未知"), "Unknown lock state is reported");
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNKNOWN);
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Repeated unknown state queues nothing");
    unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_DISPLAY,
              "Unlock applies the deferred selection");
    unsleep_model_on_display_result(&driver.model, 1, 0);
    CHECK_MSG(unsleep_model_display_confirmed(&driver.model), "Deferred display request can be confirmed");

    /* A full release failure leaves both releases unconfirmed. */
    u_driver_init(&full, 20);
    observe_battery(&full, u_no_battery());
    unsleep_model_observe_session(&full.model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(unsleep_model_start(&full.model), "Start before a failed full release");
    u_driver_drain(&full);
    CHECK_MSG(unsleep_model_toggle_display(&full.model) == UNSLEEP_DISPLAY_ENABLED,
              "Enable before a failed full release");
    u_driver_drain(&full);
    full.release_ok = 0;
    unsleep_model_stop(&full.model, UNSLEEP_STOP_MANUAL);
    u_driver_drain(&full);
    CHECK_MSG(unsleep_model_release_unconfirmed(&full.model), "Failed full release is unconfirmed");
    CHECK_MSG(unsleep_model_display_release_unconfirmed(&full.model),
              "Failed full release also leaves the display unconfirmed");
    CHECK_MSG(u_status_contains(&full.model, L"系统请求释放未确认"), "System release note is shown");
    CHECK_MSG(u_status_contains(&full.model, L"屏幕请求释放未确认"), "Display release note is shown");
    CHECK_MSG(!unsleep_model_display_selected(&full.model),
              "Failed full release still clears the display option");
}

int main(void)
{
    display_defaults_and_toggle();
    display_lock_and_unlock();
    display_stop_paths();
    display_failures();
    stale_action_targets();
    display_unknown_session_state();
    return u_report("display");
}
