#include "test_harness.h"
#include "test_support.h"

#include <wchar.h>

/* Lifecycle suite: defaults, battery gates at start and while running, unknown
 * data, request feedback, late callbacks and idempotency, the threshold matrix
 * and its fallback. The driver fixture plays the adapter and owns the
 * controllable clock. */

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

static void battery_gate_at_start(void)
{
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample = u_battery(UNSLEEP_AC_PLUGGED, 1, 5);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(unsleep_model_start(&driver.model), "Plugged-in low charge may run");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_request_confirmed(&driver.model) &&
                      u_notification_count(&driver) == 0,
                  "Plugged-in start is silent");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;
        unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];

        u_driver_init(&driver, 20);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_start(&driver.model),
                  "Unplugged at threshold refuses to start");
        CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_LOW_BATTERY,
                  "Refusal reason is low battery");
        CHECK_MSG(unsleep_model_take_actions(&driver.model, actions,
                                             UNSLEEP_ACTION_QUEUE_CAPACITY) == 0,
                  "Refusal does not request the system");
        u_driver_drain(&driver);
        CHECK_MSG(u_contains(&driver, L"电量低"), "Refusal notifies low battery once");
        CHECK_MSG(u_status_contains(&driver.model, L"20%"), "Status shows the threshold");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 21);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(unsleep_model_start(&driver.model), "Unplugged above threshold may run");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_request_confirmed(&driver.model),
                  "Above-threshold start confirmed");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 19);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_start(&driver.model),
                  "Unplugged below threshold refuses to start");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 10);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 10);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_start(&driver.model),
                  "Custom threshold equal value refuses");
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 11);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(unsleep_model_start(&driver.model),
                  "Custom threshold above value allows");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 30);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 30);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_start(&driver.model),
                  "Thirty percent threshold equal value refuses");
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 31);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(unsleep_model_start(&driver.model),
                  "Thirty percent threshold above value allows");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample = u_unknown_battery();
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_start(&driver.model),
                  "Unknown power source refuses to start");
        CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_BATTERY_UNKNOWN,
                  "Unknown source reason recorded");
        u_driver_drain(&driver);
        CHECK_MSG(u_contains(&driver, L"电池状态未知"), "Unknown source notifies once");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample = u_battery(UNSLEEP_AC_UNKNOWN, 1, 80);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_start(&driver.model),
                  "Unknown AC state refuses even with known charge");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample.presence = UNSLEEP_BATTERY_UNKNOWN;
        sample.ac = UNSLEEP_AC_PLUGGED;
        sample.percent_known = 0;
        sample.percent = 0;
        sample.read_failed = 0;
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(unsleep_model_start(&driver.model),
                  "Confirmed AC allows start despite unknown battery presence");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_request_confirmed(&driver.model),
                  "Unknown presence on AC is confirmed");
        CHECK_MSG(u_notification_count(&driver) == 0,
                  "Unknown presence on AC stays silent");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample.presence = UNSLEEP_BATTERY_UNKNOWN;
        sample.ac = UNSLEEP_AC_PLUGGED;
        sample.percent_known = 0;
        sample.percent = 0;
        sample.read_failed = 1;
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_start(&driver.model),
                  "Read failure still refuses even with plugged AC flag");
        CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_BATTERY_UNKNOWN,
                  "Read failure keeps unknown reason");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 0, 0);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_start(&driver.model),
                  "Unknown charge while unplugged refuses");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample = u_read_failure();
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_start(&driver.model), "Power read failure refuses to start");
        u_driver_drain(&driver);
        CHECK_MSG(u_contains(&driver, L"电池状态未知"),
                  "Read failure notifies as unknown");
        sample = u_read_failure();
        unsleep_model_observe(&driver.model, &sample);
        u_driver_drain(&driver);
        CHECK_MSG(u_notification_count(&driver) == 1,
                  "Repeated unknown samples do not notify again");
    }
    {
        u_driver driver;
        unsleep_battery_sample sample;

        u_driver_init(&driver, 20);
        sample = u_no_battery();
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(unsleep_model_start(&driver.model), "Absent battery may run");
    }
}

static void battery_gate_while_running(void)
{
    u_driver driver;
    unsleep_battery_sample sample;

    u_driver_init(&driver, 20);
    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 25);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_start(&driver.model), "Start at 25 percent");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model), "25 percent session confirmed");

    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "Reaching the threshold stops the session");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_LOW_BATTERY,
              "Runtime low battery reason");
    CHECK_MSG(driver.releases == 0, "Release waits for the adapter");
    u_driver_drain(&driver);
    CHECK_MSG(driver.releases == 1, "Low battery stop releases the system request");
    CHECK_MSG(u_notification_count(&driver) == 1,
              "Low battery stop notifies exactly once");

    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 19);
    unsleep_model_observe(&driver.model, &sample);
    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 18);
    unsleep_model_observe(&driver.model, &sample);
    u_driver_drain(&driver);
    CHECK_MSG(u_notification_count(&driver) == 1,
              "Further low samples do not notify again");
    CHECK_MSG(driver.applies == 1, "Further samples never re-request the system");

    sample = u_battery(UNSLEEP_AC_PLUGGED, 1, 100);
    unsleep_model_observe(&driver.model, &sample);
    sample = u_no_battery();
    unsleep_model_observe(&driver.model, &sample);
    u_driver_drain(&driver);
    CHECK_MSG(!unsleep_model_running(&driver.model), "Plugging in does not auto-restart");
    CHECK_MSG(driver.applies == 1, "No automatic system request after recovery");

    CHECK_MSG(unsleep_model_start(&driver.model), "Manual restart after recovery is allowed");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model), "Manual restart confirmed");
    CHECK_MSG(u_notification_count(&driver) == 1, "Manual restart is silent");

    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 10);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "Second session also stops on low battery");
    u_driver_drain(&driver);
    CHECK_MSG(u_notification_count(&driver) == 2,
              "Low battery notifies once per session");

    sample = u_unknown_battery();
    unsleep_model_observe(&driver.model, &sample);
    u_driver_drain(&driver);
    CHECK_MSG(u_notification_count(&driver) == 2,
              "Unknown sample while stopped stays silent");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_LOW_BATTERY,
              "Stopped state keeps the first reason");
}

static void unknown_during_run(void)
{
    u_driver driver;
    unsleep_battery_sample sample;

    u_driver_init(&driver, 20);
    sample = u_battery(UNSLEEP_AC_PLUGGED, 1, 50);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_start(&driver.model), "Start on AC");
    u_driver_drain(&driver);
    sample = u_unknown_battery();
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "Unknown data stops the running session");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_BATTERY_UNKNOWN,
              "Unknown stop reason");
    u_driver_drain(&driver);
    CHECK_MSG(driver.releases == 1, "Unknown stop releases");
    CHECK_MSG(u_notification_count(&driver) == 1 &&
                  u_contains(&driver, L"电池状态未知"),
              "Unknown stop notifies once");
    sample = u_unknown_battery();
    unsleep_model_observe(&driver.model, &sample);
    sample = u_read_failure();
    unsleep_model_observe(&driver.model, &sample);
    u_driver_drain(&driver);
    CHECK_MSG(u_notification_count(&driver) == 1,
              "Repeated unknown events do not notify again");
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "Repeated unknown events do not restart");
}

static void request_feedback(void)
{
    u_driver driver;
    unsleep_battery_sample sample;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];

    u_driver_init(&driver, 20);
    driver.apply_ok = 0;
    sample = u_no_battery();
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_start(&driver.model), "Start is requested");
    u_driver_drain(&driver);
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "Failed system request stops the session");
    CHECK_MSG(!unsleep_model_request_confirmed(&driver.model),
              "Failed request is never reported as confirmed");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_REQUEST_FAILED,
              "Request failure reason recorded");
    CHECK_MSG(driver.releases == 1, "Failed request is reverted");
    CHECK_MSG(u_notification_count(&driver) == 1 &&
                  u_contains(&driver, L"系统请求失败"),
              "Request failure notifies once");
    CHECK_MSG(u_status_contains(&driver.model, L"系统请求失败"),
              "Request failure displayed");

    unsleep_model_on_request_result(&driver.model, 0, 5);
    u_driver_drain(&driver);
    CHECK_MSG(u_notification_count(&driver) == 1,
              "Repeated failure callbacks do not notify");
    CHECK_MSG(unsleep_model_take_actions(&driver.model, actions,
                                         UNSLEEP_ACTION_QUEUE_CAPACITY) == 0,
              "Repeated failure callbacks do not queue work");

    driver.apply_ok = 1;
    CHECK_MSG(unsleep_model_start(&driver.model), "Start after failure is allowed");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model),
              "Start after failure confirmed");

    driver.release_ok = 0;
    unsleep_model_stop(&driver.model, UNSLEEP_STOP_SLEEP);
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_release_unconfirmed(&driver.model),
              "Failed release is reported as unconfirmed");
    CHECK_MSG(u_status_contains(&driver.model, L"释放未确认"),
              "Unconfirmed release displayed");
    CHECK_MSG(u_status_contains(&driver.model, L"系统睡眠"),
              "Sleep stop reason displayed");
}

static void late_callbacks_and_idempotency(void)
{
    u_driver driver;
    unsleep_battery_sample sample;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int count;

    u_driver_init(&driver, 20);
    sample = u_no_battery();
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_start(&driver.model), "Start before late result");
    unsleep_model_stop(&driver.model, UNSLEEP_STOP_MANUAL);
    count = unsleep_model_take_actions(&driver.model, actions,
                                       UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
              "Stop before result queues release");
    unsleep_model_on_request_result(&driver.model, 1, 0);
    count = unsleep_model_take_actions(&driver.model, actions,
                                       UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
              "Late success after stop queues another release");
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "Late success does not revive the session");
    unsleep_model_on_release_result(&driver.model, 1);
    unsleep_model_on_release_result(&driver.model, 1);
    CHECK_MSG(unsleep_model_take_actions(&driver.model, actions,
                                         UNSLEEP_ACTION_QUEUE_CAPACITY) == 0,
              "Repeated release results queue nothing");
    CHECK_MSG(!unsleep_model_release_unconfirmed(&driver.model),
              "Repeated successful releases stay confirmed");

    sample = u_no_battery();
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_take_actions(&driver.model, actions,
                                         UNSLEEP_ACTION_QUEUE_CAPACITY) == 0,
              "Observation while stopped queues nothing");
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "Observation while stopped never starts");
}

static void unknown_presence_on_ac_while_running(void)
{
    u_driver driver;
    unsleep_battery_sample sample;

    u_driver_init(&driver, 20);
    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 60);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_start(&driver.model), "Start on battery above threshold");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_request_confirmed(&driver.model), "Battery session confirmed");

    sample.presence = UNSLEEP_BATTERY_UNKNOWN;
    sample.ac = UNSLEEP_AC_PLUGGED;
    sample.percent_known = 0;
    sample.percent = 0;
    sample.read_failed = 0;
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_running(&driver.model),
              "Unknown battery presence does not stop a confirmed-AC session");
    u_driver_drain(&driver);
    CHECK_MSG(driver.releases == 0,
              "Unknown presence on AC does not release the request");
    CHECK_MSG(u_notification_count(&driver) == 0,
              "Unknown presence on AC does not notify");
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

static void threshold_matrix(void)
{
    int index;
    int threshold;

    for (index = 0; index < unsleep_battery_threshold_count(); index++) {
        threshold = unsleep_battery_thresholds()[index];
        {
            u_driver driver;
            unsleep_battery_sample sample;
            unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];

            u_driver_init(&driver, threshold);
            CHECK_MSG(unsleep_model_threshold(&driver.model) == threshold,
                      "Threshold accepted");
            sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, threshold - 1);
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(!unsleep_model_start(&driver.model),
                      "Below threshold refuses start");
            CHECK_MSG(unsleep_model_stop_reason(&driver.model) ==
                          UNSLEEP_STOP_LOW_BATTERY,
                      "Below threshold reason");
            CHECK_MSG(unsleep_model_take_actions(&driver.model, actions,
                                                 UNSLEEP_ACTION_QUEUE_CAPACITY) == 0,
                      "Below threshold applies nothing");
            u_driver_drain(&driver);
            CHECK_MSG(u_contains(&driver, L"电量低"),
                      "Below threshold notifies once");
        }
        {
            u_driver driver;
            unsleep_battery_sample sample;

            u_driver_init(&driver, threshold);
            sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, threshold);
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(!unsleep_model_start(&driver.model),
                      "At threshold refuses start");
            CHECK_MSG(unsleep_model_stop_reason(&driver.model) ==
                          UNSLEEP_STOP_LOW_BATTERY,
                      "At threshold reason");
        }
        {
            u_driver driver;
            unsleep_battery_sample sample;

            u_driver_init(&driver, threshold);
            sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, threshold + 1);
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(unsleep_model_start(&driver.model), "Above threshold starts");
            u_driver_drain(&driver);
            CHECK_MSG(unsleep_model_request_confirmed(&driver.model),
                      "Above threshold confirmed");
        }
        {
            u_driver driver;
            unsleep_battery_sample sample;

            u_driver_init(&driver, threshold);
            sample = u_battery(UNSLEEP_AC_PLUGGED, 1, 0);
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(unsleep_model_start(&driver.model),
                      "Plugged in at zero charge starts");
            u_driver_drain(&driver);
            CHECK_MSG(unsleep_model_request_confirmed(&driver.model),
                      "Plugged in start confirmed");
        }
        {
            u_driver driver;
            unsleep_battery_sample sample;

            u_driver_init(&driver, threshold);
            sample = u_no_battery();
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(unsleep_model_start(&driver.model), "No battery starts");
        }
        {
            u_driver driver;
            unsleep_battery_sample sample;

            u_driver_init(&driver, threshold);
            sample = u_battery(UNSLEEP_AC_UNKNOWN, 1, 80);
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(!unsleep_model_start(&driver.model), "Unknown source refuses");
            CHECK_MSG(unsleep_model_stop_reason(&driver.model) ==
                          UNSLEEP_STOP_BATTERY_UNKNOWN,
                      "Unknown source reason");
            u_driver_drain(&driver);
            CHECK_MSG(u_contains(&driver, L"电池状态未知"),
                      "Unknown source notifies");
        }
        {
            u_driver driver;
            unsleep_battery_sample sample;

            u_driver_init(&driver, threshold);
            sample = u_battery(UNSLEEP_AC_UNPLUGGED, 0, 0);
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(!unsleep_model_start(&driver.model), "Unknown charge refuses");
            CHECK_MSG(unsleep_model_stop_reason(&driver.model) ==
                          UNSLEEP_STOP_BATTERY_UNKNOWN,
                      "Unknown charge reason");
        }
        {
            u_driver driver;
            unsleep_battery_sample sample;

            u_driver_init(&driver, threshold);
            sample = u_read_failure();
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(!unsleep_model_start(&driver.model), "Read failure refuses");
            CHECK_MSG(unsleep_model_stop_reason(&driver.model) ==
                          UNSLEEP_STOP_BATTERY_UNKNOWN,
                      "Read failure reason");
        }
        {
            u_driver driver;
            unsleep_battery_sample sample;

            u_driver_init(&driver, threshold);
            sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, threshold + 5);
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(unsleep_model_start(&driver.model), "Runtime session starts");
            u_driver_drain(&driver);
            CHECK_MSG(unsleep_model_request_confirmed(&driver.model),
                      "Runtime session confirmed");
            sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, threshold);
            unsleep_model_observe(&driver.model, &sample);
            CHECK_MSG(!unsleep_model_running(&driver.model),
                      "Runtime at threshold stops");
            CHECK_MSG(unsleep_model_stop_reason(&driver.model) ==
                          UNSLEEP_STOP_LOW_BATTERY,
                      "Runtime threshold reason");
            u_driver_drain(&driver);
            CHECK_MSG(driver.releases == 1, "Runtime threshold stop releases");
            CHECK_MSG(u_notification_count(&driver) == 1,
                      "Runtime threshold stop notifies once");
            sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, threshold - 3);
            unsleep_model_observe(&driver.model, &sample);
            sample = u_battery(UNSLEEP_AC_PLUGGED, 1, 100);
            unsleep_model_observe(&driver.model, &sample);
            sample = u_no_battery();
            unsleep_model_observe(&driver.model, &sample);
            u_driver_drain(&driver);
            CHECK_MSG(!unsleep_model_running(&driver.model),
                      "Recovery does not auto restart");
            CHECK_MSG(driver.applies == 1, "Recovery applies no new request");
            CHECK_MSG(u_notification_count(&driver) == 1, "Recovery stays silent");
            CHECK_MSG(unsleep_model_start(&driver.model),
                      "Manual restart after recovery");
        }
    }
}

static void threshold_change_behavior(void)
{
    u_driver driver;
    u_driver gated;
    u_driver lowered;
    u_driver invalid;
    u_driver saved;
    unsleep_battery_sample sample;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int count;

    /* Raising the threshold above the current charge stops the running session
     * immediately, using the freshly observed sample. */
    u_driver_init(&driver, 20);
    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 25);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_start(&driver.model), "Running at 25% with a 20% threshold");
    u_driver_drain(&driver);
    CHECK_MSG(unsleep_model_set_threshold(&driver.model, 30) ==
                  UNSLEEP_THRESHOLD_CHANGE_STOPPED,
              "Raising the threshold to 30% stops the session");
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "New threshold stopped the session");
    CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_LOW_BATTERY,
              "New threshold stop reason");
    count = unsleep_model_take_actions(&driver.model, actions,
                                       UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
              "New threshold stop queues one release");
    u_driver_drain(&driver);
    CHECK_MSG(u_notification_count(&driver) == 1,
              "New threshold stop notifies once");
    CHECK_MSG(unsleep_model_threshold(&driver.model) == 30,
              "Selected threshold is kept");
    CHECK_MSG(u_status_contains(&driver.model, L"30%"),
              "Status shows the new threshold");

    /* Threshold changes while stopped apply but never restart or notify. */
    sample = u_battery(UNSLEEP_AC_PLUGGED, 1, 100);
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_set_threshold(&driver.model, 20) ==
                  UNSLEEP_THRESHOLD_CHANGE_UPDATED,
              "Stopped threshold change applies");
    CHECK_MSG(unsleep_model_set_threshold(&driver.model, 10) ==
                  UNSLEEP_THRESHOLD_CHANGE_UPDATED,
              "Second stopped threshold change applies");
    u_driver_drain(&driver);
    CHECK_MSG(!unsleep_model_running(&driver.model),
              "Stopped threshold changes do not restart");
    CHECK_MSG(u_notification_count(&driver) == 1,
              "Stopped threshold changes stay silent");

    /* A raised threshold gates the next manual start. */
    u_driver_init(&gated, 30);
    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 25);
    unsleep_model_observe(&gated.model, &sample);
    CHECK_MSG(!unsleep_model_start(&gated.model),
              "Raised threshold gates the next manual start");
    CHECK_MSG(unsleep_model_stop_reason(&gated.model) == UNSLEEP_STOP_LOW_BATTERY,
              "Gated start reason is low battery");

    /* Lowering the threshold keeps a running session alive. */
    u_driver_init(&lowered, 20);
    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 25);
    unsleep_model_observe(&lowered.model, &sample);
    CHECK_MSG(unsleep_model_start(&lowered.model),
              "Running at 25% before lowering the threshold");
    u_driver_drain(&lowered);
    CHECK_MSG(unsleep_model_set_threshold(&lowered.model, 10) ==
                  UNSLEEP_THRESHOLD_CHANGE_UPDATED,
              "Lowering the threshold reports an update");
    CHECK_MSG(unsleep_model_running(&lowered.model),
              "Lowering the threshold keeps the session");
    u_driver_drain(&lowered);
    CHECK_MSG(lowered.releases == 0, "Lowering the threshold releases nothing");
    CHECK_MSG(u_notification_count(&lowered) == 0,
              "Lowering the threshold stays silent");

    /* Unsupported and repeated selections never change the model. */
    u_driver_init(&invalid, 20);
    sample = u_no_battery();
    unsleep_model_observe(&invalid.model, &sample);
    CHECK_MSG(unsleep_model_start(&invalid.model),
              "Session for invalid selection checks");
    u_driver_drain(&invalid);
    CHECK_MSG(unsleep_model_set_threshold(&invalid.model, 25) ==
                  UNSLEEP_THRESHOLD_CHANGE_REJECTED,
              "Unsupported threshold rejected");
    CHECK_MSG(unsleep_model_threshold(&invalid.model) == 20,
              "Rejected threshold keeps the current value");
    CHECK_MSG(unsleep_model_set_threshold(&invalid.model, 20) ==
                  UNSLEEP_THRESHOLD_CHANGE_UNCHANGED,
              "Selecting the current threshold is unchanged");
    CHECK_MSG(unsleep_model_running(&invalid.model),
              "Rejected selections leave the session running");

    /* Save failure keeps the in-memory value and shows it only in the tooltip.
     * core.h has no threshold-persisted getter, so the public model field is
     * read directly for the two flag assertions. */
    u_driver_init(&saved, 20);
    sample = u_no_battery();
    unsleep_model_observe(&saved.model, &sample);
    CHECK_MSG(saved.model.threshold_persisted, "Threshold starts as persisted");
    CHECK_MSG(!u_status_contains(&saved.model, L"未保存"),
              "Persisted threshold has no unsaved note");
    unsleep_model_set_threshold_persisted(&saved.model, 0);
    CHECK_MSG(!saved.model.threshold_persisted, "Failed save recorded");
    CHECK_MSG(u_status_contains(&saved.model, L"电池阈值设置未保存"),
              "Unsaved note appears in the tooltip text");
    u_driver_drain(&saved);
    CHECK_MSG(u_notification_count(&saved) == 0,
              "Unsaved note creates no popup notification");
    unsleep_model_set_threshold_persisted(&saved.model, 1);
    CHECK_MSG(!u_status_contains(&saved.model, L"未保存"),
              "Successful save clears the unsaved note");
}

static void invalid_threshold_falls_back(void)
{
    u_driver low;
    u_driver high;
    u_driver zero;
    u_driver negative;
    unsleep_battery_sample sample;

    u_driver_init(&low, 5);
    CHECK_MSG(unsleep_model_threshold(&low.model) == 20,
              "Unsupported threshold 5 falls back to 20");
    u_driver_init(&high, 100);
    CHECK_MSG(unsleep_model_threshold(&high.model) == 20,
              "Unsupported threshold 100 falls back to 20");
    u_driver_init(&zero, 0);
    CHECK_MSG(unsleep_model_threshold(&zero.model) == 20,
              "Unsupported threshold 0 falls back to 20");
    u_driver_init(&negative, -10);
    CHECK_MSG(unsleep_model_threshold(&negative.model) == 20,
              "Negative threshold falls back to 20");
    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 19);
    unsleep_model_observe(&zero.model, &sample);
    CHECK_MSG(!unsleep_model_start(&zero.model), "Fallback threshold still gates 19%");
    sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 21);
    unsleep_model_observe(&zero.model, &sample);
    CHECK_MSG(unsleep_model_start(&zero.model), "Fallback threshold allows 21%");
}

int main(void)
{
    defaults_and_lifecycle();
    battery_gate_at_start();
    battery_gate_while_running();
    unknown_during_run();
    request_feedback();
    late_callbacks_and_idempotency();
    unknown_presence_on_ac_while_running();
    manual_start_after_stopped_data_change();
    threshold_matrix();
    threshold_change_behavior();
    invalid_threshold_falls_back();
    return u_report("lifecycle");
}
