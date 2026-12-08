#include "test_harness.h"
#include "test_support.h"

#include <wchar.h>

/* C1 lifecycle: defaults, start and stop, the display toggle, and idempotency.
 *
 * One executable per acceptance row: a failing case names the row it belongs to.
 */
static void defaults_and_lifecycle(void)
{
    u_driver driver;
    unsleep_battery_sample sample;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    unsleep_action stop_actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    wchar_t text[UNSLEEP_STATUS_CAPACITY];
    int count;
    int stop_count;
    int toggle_off;
    int toggle_on;

    u_driver_init(&driver, 20);
    sample = u_no_battery();
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(!unsleep_model_running(&driver.model), "Initial state is stopped");
    u_status_text(&driver.model, text);
    CHECK_MSG(wcscmp(text, L"已停止") == 0, "Initial status text");

    CHECK_MSG(unsleep_model_start(&driver.model), "Start succeeds with clear power data");
    CHECK_MSG(unsleep_model_running(&driver.model), "Start enters running state");
    CHECK_MSG(!unsleep_model_request_confirmed(&driver.model),
              "Request is not reported as confirmed before the system result");
    CHECK_MSG(u_status_contains(&driver.model, L"正在请求"), "Pending request is shown honestly");
    count = unsleep_model_take_actions(&driver.model, actions,
                                       UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_SYSTEM,
              "Start queues one system request");
    u_driver_drain(&driver);
    CHECK_MSG(u_notification_count(&driver) == 0, "Normal start is silent");
    /* The adapter reports the result of the request it just took. */
    unsleep_model_on_request_result(&driver.model, 1, 0);
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model), "System accepted the request");
    CHECK_MSG(u_status_contains(&driver.model, L"运行中"), "Running state shown");
    CHECK_MSG(u_status_contains(&driver.model, L"允许息屏"),
              "Default session allows the display to sleep");
    CHECK_MSG(u_status_contains(&driver.model, L"不限时"), "Default session has no time limit");

    unsleep_model_stop(&driver.model, UNSLEEP_STOP_MANUAL);
    stop_count = unsleep_model_take_actions(&driver.model, stop_actions,
                                            UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(!unsleep_model_running(&driver.model), "Manual stop leaves the app stopped");
    CHECK_MSG(stop_count == 1 && stop_actions[0] == UNSLEEP_ACTION_RELEASE,
              "Stop queues one release");
    unsleep_model_on_release_result(&driver.model, 1);
    CHECK_MSG(!unsleep_model_release_unconfirmed(&driver.model),
              "Successful release is confirmed");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_MANUAL,
              "Manual stop reason recorded");
    CHECK_MSG(u_status_contains(&driver.model, L"手动"), "Manual stop reason displayed");
    u_driver_drain(&driver);
    CHECK_MSG(u_notification_count(&driver) == 0, "Normal stop is silent");

    unsleep_model_stop(&driver.model, UNSLEEP_STOP_MANUAL);
    CHECK_MSG(unsleep_model_take_actions(&driver.model, actions,
                                         UNSLEEP_ACTION_QUEUE_CAPACITY) == 0,
              "Repeated stop is idempotent");
    u_driver_drain(&driver);
    CHECK_MSG(u_notification_count(&driver) == 0, "Repeated stop does not notify");

    CHECK_MSG(unsleep_model_start(&driver.model), "Restart after stop succeeds");
    CHECK_MSG(!unsleep_model_request_confirmed(&driver.model),
              "Restart requires a fresh confirmation");
    count = unsleep_model_take_actions(&driver.model, actions,
                                       UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(count == 1 && actions[0] == UNSLEEP_ACTION_APPLY_SYSTEM,
              "Restart queues one system request");
    unsleep_model_on_request_result(&driver.model, 1, 0);
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model), "Restart confirmed");

    CHECK_MSG(unsleep_model_start(&driver.model), "Repeated start keeps the running session");
    CHECK_MSG(unsleep_model_take_actions(&driver.model, actions,
                                         UNSLEEP_ACTION_QUEUE_CAPACITY) == 0,
              "Repeated start does not duplicate the request");

    toggle_off = unsleep_model_toggle(&driver.model);
    CHECK_MSG(!toggle_off && !unsleep_model_running(&driver.model),
              "Toggle stops a running session");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_MANUAL,
              "Toggle stop is manual");
    toggle_on = unsleep_model_toggle(&driver.model);
    CHECK_MSG(toggle_on && unsleep_model_running(&driver.model),
              "Toggle starts a stopped session");
}

/* --- display defaults, toggle, lock and stop paths ------------------------ */

static void display_defaults_and_toggle(void)
{
    u_driver driver;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int action_count;

    u_driver_init(&driver, 20);
    u_observe_battery(&driver, u_no_battery());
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

static void display_stop_paths(void)
{
    /* Manual and sleep stops clear the option; the next start is display-off. */
    {
        u_driver driver;
        unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
        int action_count;

        u_driver_init(&driver, 20);
        u_observe_battery(&driver, u_no_battery());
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
        u_observe_battery(&driver, u_no_battery());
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
        u_observe_battery(&driver, u_battery(UNSLEEP_AC_UNPLUGGED, 1, 50));
        unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
        CHECK_MSG(unsleep_model_start(&driver.model), "Battery stop path starts");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
                  "Enable before low battery");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_display_confirmed(&driver.model), "Display confirmed before low battery");
        u_observe_battery(&driver, u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20));
        CHECK_MSG(!unsleep_model_running(&driver.model),
                  "Low battery stops the session with display enabled");
        CHECK_MSG(!unsleep_model_display_selected(&driver.model), "Low battery clears the display option");
        action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
                  "Low battery releases both requests");
        (void)u_collect_notifications(&driver);
        CHECK_MSG(u_contains(&driver, L"电量低"), "Low battery notifies once");
        u_observe_battery(&driver, u_battery(UNSLEEP_AC_PLUGGED, 1, 100));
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
        u_observe_battery(&driver, u_battery(UNSLEEP_AC_UNPLUGGED, 1, 25));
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

static void manual_start_after_stopped_data_change(void)
{
    u_driver driver;
    unsleep_battery_sample sample;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];

    u_driver_init(&driver, 20);
    sample = u_battery(UNSLEEP_AC_PLUGGED, 1, 80);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_start(&driver.model), "Initial start on AC");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model), "Initial start confirmed");
    CHECK_MSG(driver.applies == 1, "Initial start applied once");

    unsleep_model_stop(&driver.model, UNSLEEP_STOP_MANUAL);
    u_driver_drain(&driver);
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "Stopped before changing battery data");
    CHECK_MSG(driver.releases == 1, "Manual stop released the request");

    /* The periodic sample changes while stopped. The next manual start must
     * be gated by that latest data rather than a stale pre-stop sample. */
    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 5);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(!unsleep_model_start(&driver.model),
              "Stopped-state low battery refuses the next manual start");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_LOW_BATTERY,
              "Refusal uses the latest low battery sample");
    CHECK_MSG(driver.applies == 1, "Refused manual start applies nothing");
    CHECK_MSG(unsleep_model_take_actions(&driver.model, actions,
                                         UNSLEEP_ACTION_QUEUE_CAPACITY) == 0,
              "Refused manual start queues no request");

    sample = u_unknown_battery();
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(!unsleep_model_start(&driver.model),
              "Stopped-state unknown battery refuses the next manual start");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_BATTERY_UNKNOWN,
              "Refusal uses the latest unknown sample");
    CHECK_MSG(driver.applies == 1, "Unknown refusal applies nothing");

    /* Plugging in after the stopped-state change allows a manual start again. */
    sample = u_battery(UNSLEEP_AC_PLUGGED, 1, 5);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_start(&driver.model),
              "Manual start after plugging in succeeds");
    u_driver_drain(&driver);
    CHECK_MSG(driver.applies == 2, "Manual restart applies the request again");
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model),
              "Manual restart confirmed");
}

int main(void)
{
    defaults_and_lifecycle();
    display_defaults_and_toggle();
    display_stop_paths();
    manual_start_after_stopped_data_change();
    return u_report("c1_lifecycle");
}
