/* Duration suite, ported from tests/core_tests.cpp: the four tiers, deadline
 * boundaries, retiming, expiry cross events, clock edges, the deadline-versus-
 * intent boundaries, and restart after every stop reason.
 *
 * C89: block comments only, declarations at the top of each block.
 */

#include "test_harness.h"
#include "test_support.h"

#include "unsleep/core.h"

/* --- fixtures ------------------------------------------------------------ */

/* Reading the countdown is also a check point: the sample carries the
 * controllable clock into the model, so the model's monotonic moment catches up
 * before the remaining time is read. Returns 0 when no finite deadline runs. */
static int remaining_seconds(unsleep_model *model, unsigned long *seconds)
{
    unsleep_battery_sample sample;

    sample = u_no_battery();
    unsleep_model_observe(model, &sample);
    return unsleep_model_remaining_time(model, seconds);
}

/* A confirmed, unlimited session with the default threshold. */
static void running_driver(u_driver *driver)
{
    unsleep_battery_sample sample;

    u_driver_init(driver, 20);
    sample = u_no_battery();
    unsleep_model_observe(&driver->model, &sample);
    unsleep_model_observe_session(&driver->model, UNSLEEP_SESSION_UNLOCKED);
    CHECK_MSG(unsleep_model_start(&driver->model), "Duration fixture starts");
    u_driver_drain(driver);
    CHECK_MSG(unsleep_model_request_confirmed(&driver->model), "Duration fixture confirmed");
}

/* The interleaving fixture: clean power data and an unlocked session; the
 * tests decide when to start and whether to request the display. */
static void interleave_init(u_driver *driver)
{
    unsleep_battery_sample sample;

    u_driver_init(driver, 20);
    sample = u_no_battery();
    unsleep_model_observe(&driver->model, &sample);
    unsleep_model_observe_session(&driver->model, UNSLEEP_SESSION_UNLOCKED);
}

static void interleave_run(u_driver *driver)
{
    CHECK_MSG(unsleep_model_start(&driver->model), "Interleave fixture starts");
    u_driver_drain(driver);
    CHECK_MSG(unsleep_model_request_confirmed(&driver->model), "Interleave fixture confirmed");
}

/* Starts a confirmed session and selects the display option for it. */
static void interleave_run_with_display(u_driver *driver)
{
    interleave_run(driver);
    CHECK_MSG(unsleep_model_toggle_display(&driver->model) == UNSLEEP_DISPLAY_ENABLED,
              "Interleave fixture requests the display");
    u_driver_drain(driver);
    CHECK_MSG(unsleep_model_display_confirmed(&driver->model),
              "Interleave fixture display confirmed");
}

/* --- duration_tiers ------------------------------------------------------ */

static void duration_tiers(void)
{
    static const unsleep_duration tiers[3] = {
        UNSLEEP_DURATION_MINUTES_30,
        UNSLEEP_DURATION_HOURS_1,
        UNSLEEP_DURATION_HOURS_2
    };
    static const unsigned long tier_seconds[3] = { 1800UL, 3600UL, 7200UL };
    u_driver driver;
    unsigned long remaining;
    int has;
    int index;

    CHECK_MSG(unsleep_is_valid_duration(UNSLEEP_DURATION_UNLIMITED) &&
                  unsleep_is_valid_duration(UNSLEEP_DURATION_MINUTES_30) &&
                  unsleep_is_valid_duration(UNSLEEP_DURATION_HOURS_1) &&
                  unsleep_is_valid_duration(UNSLEEP_DURATION_HOURS_2),
              "The four product durations are valid");
    CHECK_MSG(!unsleep_is_valid_duration((unsleep_duration)4) &&
                  !unsleep_is_valid_duration((unsleep_duration)-1),
              "Durations outside the product set are invalid");
    CHECK_MSG(unsleep_duration_length(UNSLEEP_DURATION_UNLIMITED) == 0,
              "Unlimited has zero length");
    CHECK_MSG(unsleep_duration_length(UNSLEEP_DURATION_MINUTES_30) == 1800000UL,
              "30 minutes length");
    CHECK_MSG(unsleep_duration_length(UNSLEEP_DURATION_HOURS_1) == 3600000UL,
              "1 hour length");
    CHECK_MSG(unsleep_duration_length(UNSLEEP_DURATION_HOURS_2) == 7200000UL,
              "2 hours length");

    running_driver(&driver);
    /* Defaults: running, screen may sleep, no time limit. */
    CHECK_MSG(unsleep_model_duration(&driver.model) == UNSLEEP_DURATION_UNLIMITED,
              "Start defaults to unlimited duration");
    CHECK_MSG(!unsleep_model_remaining_time(&driver.model, &remaining),
              "Unlimited session has no remaining time");
    CHECK_MSG(u_status_contains(&driver.model, L"不限时"), "Unlimited tooltip says unlimited");

    for (index = 0; index < 3; index++) {
        CHECK_MSG(unsleep_model_set_duration(&driver.model, tiers[index]) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Selecting a finite duration updates the session");
        CHECK_MSG(unsleep_model_duration(&driver.model) == tiers[index],
                  "Selected duration is reported");
        has = remaining_seconds(&driver.model, &remaining);
        CHECK_MSG(has && remaining == tier_seconds[index],
                  "Finite duration counts down from now");
        CHECK_MSG(u_status_contains(&driver.model, L"剩余"),
                  "Finite duration shows remaining time");
        CHECK_MSG(!u_status_contains(&driver.model, L"不限时"),
                  "Finite duration does not claim unlimited");
        u_driver_drain(&driver);
        CHECK_MSG(driver.applies == 1 && driver.releases == 0,
                  "Switching duration does not re-request or release");
        CHECK_MSG(u_notification_count(&driver) == 0, "Switching duration stays silent");
    }

    CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_UNLIMITED) ==
                  UNSLEEP_DURATION_UPDATED,
              "Switching back to unlimited updates the session");
    CHECK_MSG(!unsleep_model_remaining_time(&driver.model, &remaining),
              "Unlimited clears the remaining time");
    CHECK_MSG(u_status_contains(&driver.model, L"不限时"),
              "Unlimited tooltip after clearing the timer");
    CHECK_MSG(unsleep_model_running(&driver.model) &&
                  unsleep_model_request_confirmed(&driver.model),
              "Clearing the timer keeps the session");
    u_driver_drain(&driver);
    CHECK_MSG(driver.releases == 0, "Clearing the timer releases nothing");

    CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_UNLIMITED) ==
                  UNSLEEP_DURATION_UNCHANGED,
              "Selecting the current duration is unchanged");
    CHECK_MSG(unsleep_model_set_duration(&driver.model, (unsleep_duration)9) ==
                  UNSLEEP_DURATION_REJECTED,
              "An unsupported duration value is rejected");
    CHECK_MSG(unsleep_model_duration(&driver.model) == UNSLEEP_DURATION_UNLIMITED,
              "A rejected duration keeps the current selection");
    CHECK_MSG(!unsleep_model_remaining_time(&driver.model, &remaining),
              "A rejected duration leaves no deadline behind");
}

/* --- duration_deadline_boundaries ---------------------------------------- */

static void duration_deadline_boundaries(void)
{
    static const unsigned long lengths[3] = { 1800UL, 3600UL, 7200UL }; /* seconds */
    static const unsleep_duration tiers[3] = {
        UNSLEEP_DURATION_MINUTES_30,
        UNSLEEP_DURATION_HOURS_1,
        UNSLEEP_DURATION_HOURS_2
    };
    u_driver driver;
    unsleep_battery_sample sample;
    unsigned long remaining;
    int has;
    int index;

    for (index = 0; index < 3; index++) {
        running_driver(&driver);
        CHECK_MSG(unsleep_model_set_duration(&driver.model, tiers[index]) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Deadline fixture selects a finite duration");
        u_driver_drain(&driver);

        /* Just before the deadline the session keeps running. */
        u_driver_advance(&driver, lengths[index] - 1UL);
        CHECK_MSG(unsleep_model_running(&driver.model), "Session survives until the deadline");
        has = remaining_seconds(&driver.model, &remaining);
        CHECK_MSG(has && remaining == 1, "One second remains before the deadline");
        sample = u_no_battery();
        unsleep_model_observe(&driver.model, &sample);
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_running(&driver.model),
                  "A sample before the deadline does not stop");
        CHECK_MSG(driver.releases == 0, "Nothing is released before the deadline");

        /* Exactly at the deadline the session stops. */
        u_driver_advance(&driver, 1);
        sample = u_no_battery();
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_running(&driver.model),
                  "Reaching the deadline stops the session");
        CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_EXPIRED,
                  "Deadline stop reason is expiry");
        CHECK_MSG(!unsleep_model_remaining_time(&driver.model, &remaining),
                  "Stopped session has no remaining time");
        {
            unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
            int count;

            count = unsleep_model_take_actions(&driver.model, actions,
                                               UNSLEEP_ACTION_QUEUE_CAPACITY);
            CHECK_MSG(count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
                      "Expiry queues one full release");
        }
        unsleep_model_on_release_result(&driver.model, 1);
        u_driver_drain(&driver);
        CHECK_MSG(u_notification_count(&driver) == 0, "Expiry is silent");
        CHECK_MSG(u_status_contains(&driver.model, L"已停止"),
                  "Expiry shows a stopped state");
        CHECK_MSG(u_status_contains(&driver.model, L"到期"),
                  "Expiry stop reason is displayed");

        /* The app stays available and a manual start is a new session. */
        CHECK_MSG(unsleep_model_start(&driver.model), "Restart after expiry is allowed");
        CHECK_MSG(unsleep_model_duration(&driver.model) == UNSLEEP_DURATION_UNLIMITED,
                  "Restart after expiry defaults to unlimited");
        CHECK_MSG(!unsleep_model_remaining_time(&driver.model, &remaining),
                  "Restart after expiry has no countdown");
        u_driver_drain(&driver);
    }

    /* Past the deadline is the same outcome, and it must not revive anything. */
    {
        u_driver overshoot;

        running_driver(&overshoot);
        CHECK_MSG(unsleep_model_set_duration(&overshoot.model, UNSLEEP_DURATION_HOURS_2) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Overshoot fixture selects 2 hours");
        u_driver_drain(&overshoot);
        u_driver_advance(&overshoot, 121UL * 60UL);
        sample = u_no_battery();
        unsleep_model_observe(&overshoot.model, &sample);
        CHECK_MSG(!unsleep_model_running(&overshoot.model),
                  "A sample after the deadline stops the session");
        CHECK_MSG(unsleep_model_stop_reason(&overshoot.model) == UNSLEEP_STOP_EXPIRED,
                  "Overshoot stop reason is expiry");
        u_driver_drain(&overshoot);
        CHECK_MSG(overshoot.releases == 1 && overshoot.applies == 1,
                  "Overshoot releases once and never re-requests");
        CHECK_MSG(u_notification_count(&overshoot) == 0, "Overshoot stays silent");

        /* A later ordinary stop request must not rewrite the expiry reason. */
        unsleep_model_stop(&overshoot.model, UNSLEEP_STOP_MANUAL);
        CHECK_MSG(unsleep_model_stop_reason(&overshoot.model) == UNSLEEP_STOP_EXPIRED,
                  "A later ordinary stop does not replace the expiry reason");
        unsleep_model_stop(&overshoot.model, UNSLEEP_STOP_SLEEP);
        CHECK_MSG(unsleep_model_stop_reason(&overshoot.model) == UNSLEEP_STOP_SLEEP,
                  "A concurrent sleep observation still wins over expiry");
    }

    /* A deadline reached through an ordinary action selects nothing. */
    {
        u_driver failed_request;

        running_driver(&failed_request);
        CHECK_MSG(unsleep_model_set_duration(&failed_request.model,
                                             UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Failed-request fixture selects 30 minutes");
        u_driver_drain(&failed_request);
        u_driver_advance(&failed_request, 30UL * 60UL);
        CHECK_MSG(unsleep_model_toggle_display(&failed_request.model) ==
                      UNSLEEP_DISPLAY_REJECTED_STOPPED,
                  "An ordinary action after the deadline selects no display option");
        CHECK_MSG(!unsleep_model_running(&failed_request.model),
                  "An ordinary action at the deadline stops the session");
        CHECK_MSG(unsleep_model_stop_reason(&failed_request.model) == UNSLEEP_STOP_EXPIRED,
                  "Ordinary action cannot extend a reached deadline");
        CHECK_MSG(!unsleep_model_display_selected(&failed_request.model),
                  "A route through the deadline selects nothing");
        u_driver_drain(&failed_request);
        CHECK_MSG(failed_request.display_applies == 0,
                  "No display request escapes after the deadline");
    }
}

/* --- duration_retiming_and_reset ----------------------------------------- */

static void duration_retiming_and_reset(void)
{
    u_driver driver;
    unsleep_battery_sample sample;
    unsigned long remaining;
    int has;

    running_driver(&driver);
    CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_MINUTES_30) ==
                  UNSLEEP_DURATION_UPDATED,
              "Start a 30 minute session");
    u_driver_drain(&driver);
    u_driver_advance(&driver, 10UL * 60UL);
    has = remaining_seconds(&driver.model, &remaining);
    CHECK_MSG(has && remaining == 20UL * 60UL, "The countdown decreases with time");
    CHECK_MSG(u_status_contains(&driver.model, L"剩余 20 分 0 秒"),
              "The tooltip shows the decreasing remainder");

    /* Switching restarts the countdown from the current moment. */
    CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_HOURS_1) ==
                  UNSLEEP_DURATION_UPDATED,
              "Switching to 1 hour updates the session");
    has = remaining_seconds(&driver.model, &remaining);
    CHECK_MSG(has && remaining == 60UL * 60UL,
              "Switching re-times from the current moment");
    u_driver_advance(&driver, 20UL * 60UL);
    has = remaining_seconds(&driver.model, &remaining);
    CHECK_MSG(has && remaining == 40UL * 60UL, "The retimed countdown decreases");
    CHECK_MSG(unsleep_model_running(&driver.model), "Retiming keeps the session running");
    u_driver_drain(&driver);
    CHECK_MSG(driver.applies == 1 && driver.releases == 0,
              "Retiming never re-requests or releases");
    CHECK_MSG(u_notification_count(&driver) == 0, "Retiming stays silent");

    /* Switching to unlimited removes the deadline entirely. */
    CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_UNLIMITED) ==
                  UNSLEEP_DURATION_UPDATED,
              "Switch to unlimited");
    u_driver_advance(&driver, 600UL * 60UL);
    sample = u_no_battery();
    unsleep_model_observe(&driver.model, &sample);
    CHECK_MSG(unsleep_model_running(&driver.model), "An unlimited session never expires");
    CHECK_MSG(!unsleep_model_remaining_time(&driver.model, &remaining),
              "An unlimited session has no deadline");
    u_driver_drain(&driver);
    CHECK_MSG(driver.releases == 0, "Unlimited releases nothing");

    /* A stale (older) reading cannot rewind time or extend the deadline. */
    {
        u_driver stale;
        unsigned long before;

        before = 0;
        running_driver(&stale);
        CHECK_MSG(unsleep_model_set_duration(&stale.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Stale fixture is 30 minutes");
        u_driver_drain(&stale);
        u_driver_advance(&stale, 5UL * 60UL);
        has = remaining_seconds(&stale.model, &before);
        CHECK_MSG(has && before == 25UL * 60UL,
                  "The stale fixture counts down before the out-of-order reading");
        /* An out-of-order moment delivered late must be ignored by the model. */
        u_driver_set_clock(&stale, stale.clock_ms - 10UL * 60UL * 1000UL);
        has = remaining_seconds(&stale.model, &remaining);
        CHECK_MSG(has && remaining == before, "A stale moment does not extend the deadline");
        CHECK_MSG(unsleep_model_running(&stale.model),
                  "A stale moment does not stop the session either");
        u_driver_set_clock(&stale, stale.clock_ms + 10UL * 60UL * 1000UL);
        has = remaining_seconds(&stale.model, &remaining);
        CHECK_MSG(has && remaining == 25UL * 60UL,
                  "Time resumes from the last real reading");
    }

    /* A manual stop and a new start reset the timer; the selection is kept
     * only as the disabled menu state and is never persisted. */
    {
        u_driver reset;

        running_driver(&reset);
        CHECK_MSG(unsleep_model_set_duration(&reset.model, UNSLEEP_DURATION_HOURS_2) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Reset fixture is 2 hours");
        u_driver_drain(&reset);
        unsleep_model_stop(&reset.model, UNSLEEP_STOP_MANUAL);
        CHECK_MSG(!unsleep_model_remaining_time(&reset.model, &remaining),
                  "Manual stop clears the deadline");
        CHECK_MSG(unsleep_model_duration(&reset.model) == UNSLEEP_DURATION_HOURS_2,
                  "Stop keeps the duration as disabled menu state");
        u_driver_drain(&reset);
        CHECK_MSG(reset.releases == 1, "Manual stop releases once");
        CHECK_MSG(unsleep_model_set_duration(&reset.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_REJECTED_STOPPED,
                  "The duration cannot be changed while stopped");
        CHECK_MSG(unsleep_model_duration(&reset.model) == UNSLEEP_DURATION_HOURS_2,
                  "A rejected duration change keeps the selection");
        CHECK_MSG(unsleep_model_start(&reset.model), "Start after a manual stop");
        CHECK_MSG(unsleep_model_duration(&reset.model) == UNSLEEP_DURATION_UNLIMITED,
                  "Restarting defaults to unlimited");
        CHECK_MSG(!unsleep_model_remaining_time(&reset.model, &remaining),
                  "Restarting does not restore the old countdown");
        u_driver_drain(&reset);
        CHECK_MSG(reset.applies == 2, "Restarting applies exactly one system request");
        CHECK_MSG(unsleep_model_set_duration(&reset.model, (unsleep_duration)42) ==
                      UNSLEEP_DURATION_REJECTED,
                  "An illegal duration is rejected while running too");
        CHECK_MSG(unsleep_model_running(&reset.model),
                  "An illegal duration leaves the session running");
    }
}

/* --- duration_expiry_cross_events ---------------------------------------- */

static void duration_expiry_cross_events(void)
{
    unsleep_battery_sample sample;
    unsigned long remaining;

    /* Lock/display cross: a lock just before the deadline still releases the
     * display, and the unlock after the deadline must not restore it. */
    {
        u_driver driver;

        running_driver(&driver);
        CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
                  "Enable display before the deadline");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_display_confirmed(&driver.model),
                  "Display confirmed before the deadline");
        CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Deadline fixture for the lock cross");
        u_driver_drain(&driver);

        u_driver_advance(&driver, 29UL * 60UL);
        unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_LOCKED);
        CHECK_MSG(unsleep_model_running(&driver.model),
                  "Lock before the deadline keeps the system request");
        CHECK_MSG(!unsleep_model_display_confirmed(&driver.model),
                  "Lock before the deadline releases the display");
        u_driver_drain(&driver);

        u_driver_advance(&driver, 2UL * 60UL);
        unsleep_model_observe_session(&driver.model, UNSLEEP_SESSION_UNLOCKED);
        CHECK_MSG(!unsleep_model_running(&driver.model),
                  "Unlock after the deadline does not revive the session");
        CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_EXPIRED,
                  "Unlock after the deadline reports expiry");
        CHECK_MSG(!unsleep_model_display_selected(&driver.model),
                  "Unlock after the deadline restores no display option");
        {
            unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
            int count;

            count = unsleep_model_take_actions(&driver.model, actions,
                                               UNSLEEP_ACTION_QUEUE_CAPACITY);
            CHECK_MSG(count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
                      "Unlock after the deadline releases both requests");
        }
        unsleep_model_on_release_result(&driver.model, 1);
        u_driver_drain(&driver);
        CHECK_MSG(driver.display_applies == 1,
                  "No display request is applied by the unlock");
        CHECK_MSG(u_notification_count(&driver) == 0, "This cross path stays silent");
    }

    /* Battery cross: a low battery and the deadline in the same cycle keep the
     * product priority (low battery wins and notifies once). */
    {
        u_driver driver;

        u_driver_init(&driver, 20);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 50);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_REJECTED_STOPPED,
                  "The duration is not selectable while stopped");
        CHECK_MSG(unsleep_model_start(&driver.model), "Battery cross session starts");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Battery cross selects 30 minutes");
        u_driver_drain(&driver);
        u_driver_advance(&driver, 30UL * 60UL);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20);
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(!unsleep_model_running(&driver.model),
                  "Low battery in the deadline cycle stops the session");
        CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_LOW_BATTERY,
                  "Low battery wins over expiry in the same cycle");
        u_driver_drain(&driver);
        CHECK_MSG(driver.releases == 1, "The combined cycle releases once");
        CHECK_MSG(u_notification_count(&driver) == 1,
                  "The combined cycle notifies once for the battery");
    }

    /* Sleep after the deadline also reports sleep (product priority). */
    {
        u_driver driver;

        running_driver(&driver);
        CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Sleep cross selects 30 minutes");
        u_driver_drain(&driver);
        u_driver_advance(&driver, 45UL * 60UL);
        unsleep_model_stop(&driver.model, UNSLEEP_STOP_SLEEP);
        CHECK_MSG(!unsleep_model_running(&driver.model),
                  "Sleep after the deadline stays stopped");
        CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_SLEEP,
                  "Sleep outranks expiry in the stop reason");
        u_driver_drain(&driver);
        CHECK_MSG(driver.releases == 1, "Sleep after the deadline releases once");
    }

    /* Threshold change after the deadline changes only the threshold. */
    {
        u_driver driver;

        running_driver(&driver);
        CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_HOURS_1) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Threshold cross selects 1 hour");
        u_driver_drain(&driver);
        u_driver_advance(&driver, 61UL * 60UL);
        CHECK_MSG(unsleep_model_set_threshold(&driver.model, 30) ==
                      UNSLEEP_THRESHOLD_CHANGE_UPDATED,
                  "A threshold change after the deadline still applies");
        CHECK_MSG(!unsleep_model_running(&driver.model),
                  "A threshold change after the deadline never restarts");
        CHECK_MSG(unsleep_model_stop_reason(&driver.model) == UNSLEEP_STOP_EXPIRED,
                  "The expiry reason is kept");
        CHECK_MSG(unsleep_model_threshold(&driver.model) == 30,
                  "The new threshold is kept");
        u_driver_drain(&driver);
        CHECK_MSG(driver.applies == 1,
                  "No system request is re-applied by the threshold change");
    }

    /* Late callbacks after expiry never revive or re-arm anything. */
    {
        u_driver driver;
        unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
        int applies_before;
        int count;
        int all_release;
        int index;

        running_driver(&driver);
        CHECK_MSG(unsleep_model_toggle_display(&driver.model) == UNSLEEP_DISPLAY_ENABLED,
                  "Late-callback fixture enables the display");
        u_driver_drain(&driver);
        CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Late-callback fixture selects 30 minutes");
        u_driver_drain(&driver);
        u_driver_advance(&driver, 31UL * 60UL);
        unsleep_model_stop(&driver.model, UNSLEEP_STOP_MANUAL);
        CHECK_MSG(!unsleep_model_running(&driver.model),
                  "Fixture is stopped before the late results");
        u_driver_drain(&driver);
        applies_before = driver.applies;
        unsleep_model_on_request_result(&driver.model, 1, 0);
        unsleep_model_on_display_result(&driver.model, 1, 0);
        CHECK_MSG(!unsleep_model_running(&driver.model),
                  "Late successes after expiry do not revive the session");
        CHECK_MSG(!unsleep_model_remaining_time(&driver.model, &remaining),
                  "Late successes after expiry re-arm no countdown");
        count = unsleep_model_take_actions(&driver.model, actions,
                                           UNSLEEP_ACTION_QUEUE_CAPACITY);
        all_release = 1;
        for (index = 0; index < count; index++) {
            if (actions[index] != UNSLEEP_ACTION_RELEASE) all_release = 0;
        }
        CHECK_MSG(count > 0 && all_release,
                  "Late successes after expiry ask for a full release only");
        u_driver_drain(&driver);
        CHECK_MSG(driver.applies == applies_before,
                  "Late successes after expiry apply nothing new");
        CHECK_MSG(u_notification_count(&driver) == 0,
                  "Late successes after expiry are silent");
    }
}

/* --- duration_clock_and_overflow ----------------------------------------- */

static void duration_clock_and_overflow(void)
{
    u_driver driver;
    unsleep_battery_sample sample;
    unsigned long remaining;
    int has;
    int index;

    /* A wall-clock jump cannot reach the model: the deadline follows monotonic
     * time only, so a session that never advanced monotonically keeps running. */
    running_driver(&driver);
    CHECK_MSG(unsleep_model_set_duration(&driver.model, UNSLEEP_DURATION_HOURS_2) ==
                  UNSLEEP_DURATION_UPDATED,
              "Clock fixture selects 2 hours");
    u_driver_drain(&driver);
    for (index = 0; index < 5; index++) {
        sample = u_no_battery();
        unsleep_model_observe(&driver.model, &sample);
        CHECK_MSG(unsleep_model_running(&driver.model),
                  "Repeated samples at the same moment keep the session");
    }
    has = remaining_seconds(&driver.model, &remaining);
    CHECK_MSG(has && remaining == 120UL * 60UL,
              "The deadline is unchanged without monotonic time");

    /* A clock reading at the top of the 32-bit range must not turn the deadline
     * into a past one: comparisons are wrap-safe, so a wrapped deadline still
     * lies ahead. The model counts from 0, so reach the extreme in two steps;
     * a single jump above half the range would look like a stale reading. */
    {
        u_driver edge;

        u_driver_init(&edge, 20);
        u_driver_set_clock(&edge, 0x7FFFFFFFUL);
        sample = u_no_battery();
        unsleep_model_observe(&edge.model, &sample);
        u_driver_set_clock(&edge, 0xFFFFFFFFUL);
        CHECK_MSG(unsleep_model_start(&edge.model), "An edge-of-range clock still starts");
        u_driver_drain(&edge);
        CHECK_MSG(unsleep_model_set_duration(&edge.model, UNSLEEP_DURATION_HOURS_2) ==
                      UNSLEEP_DURATION_UPDATED,
                  "A 2 hour deadline near the range end is accepted");
        CHECK_MSG(unsleep_model_running(&edge.model),
                  "Wrap-safe arithmetic keeps the session running");
        has = remaining_seconds(&edge.model, &remaining);
        CHECK_MSG(has && remaining == 120UL * 60UL,
                  "The deadline near the range end counts down normally");
        u_driver_advance(&edge, 120UL * 60UL);
        sample = u_no_battery();
        unsleep_model_observe(&edge.model, &sample);
        CHECK_MSG(!unsleep_model_running(&edge.model),
                  "Reaching the deadline near the range end stops the session");
        CHECK_MSG(unsleep_model_stop_reason(&edge.model) == UNSLEEP_STOP_EXPIRED,
                  "The deadline near the range end reports expiry");
    }

    /* Very old clock readings and a fresh start after them stay consistent. */
    {
        u_driver epoch;

        u_driver_init(&epoch, 20);
        sample = u_no_battery();
        unsleep_model_observe(&epoch.model, &sample);
        CHECK_MSG(unsleep_model_start(&epoch.model), "An epoch-zero clock starts normally");
        u_driver_drain(&epoch);
        CHECK_MSG(unsleep_model_set_duration(&epoch.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "An epoch-zero clock accepts a finite duration");
        has = remaining_seconds(&epoch.model, &remaining);
        CHECK_MSG(has && remaining == 30UL * 60UL,
                  "An epoch-zero clock counts down normally");
        u_driver_advance(&epoch, 1);
        sample = u_no_battery();
        unsleep_model_observe(&epoch.model, &sample);
        has = remaining_seconds(&epoch.model, &remaining);
        CHECK_MSG(has && remaining == 30UL * 60UL - 1UL,
                  "The epoch-zero countdown decreases");
    }
}

/* --- toggle_at_deadline_keeps_the_intent --------------------------------- */

static void toggle_at_deadline_keeps_the_intent(void)
{
    u_driver fixture;
    unsleep_battery_sample sample;
    unsigned long remaining;
    int applies;

    /* The decisive case: the running session reaches its deadline in the same
     * cycle as the toggle. The user intent is stop, so it must stop, not turn
     * into a fresh unlimited start. The ordinary toggle is the least urgent
     * event, so a reached deadline keeps its own reason. */
    {
        interleave_init(&fixture);
        interleave_run(&fixture);
        CHECK_MSG(unsleep_model_set_duration(&fixture.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Toggle fixture selects 30 minutes");
        u_driver_drain(&fixture);
        u_driver_advance(&fixture, 30UL * 60UL);
        CHECK_MSG(unsleep_model_running(&fixture.model),
                  "The session is still running before the toggle is handled");
        applies = fixture.applies;
        CHECK_MSG(!unsleep_model_toggle(&fixture.model),
                  "A toggle on a running session reports stopped");
        CHECK_MSG(!unsleep_model_running(&fixture.model),
                  "A toggle at the deadline stops and does not restart");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == UNSLEEP_STOP_EXPIRED,
                  "A toggle exactly at the deadline reports the expiry reason");
        CHECK_MSG(!unsleep_model_remaining_time(&fixture.model, &remaining),
                  "A toggle at the deadline leaves no countdown");
        CHECK_MSG(unsleep_model_duration(&fixture.model) == UNSLEEP_DURATION_MINUTES_30,
                  "A toggle at the deadline keeps the disabled menu selection");
        u_driver_drain(&fixture);
        CHECK_MSG(fixture.applies == applies,
                  "A toggle at the deadline applies no new system request");
        CHECK_MSG(fixture.releases == 1,
                  "A toggle at the deadline releases the request once");
        CHECK_MSG(u_notification_count(&fixture) == 0,
                  "A toggle at the deadline is silent");
    }

    /* The same cycle with an expired-by-ordinary-action session: the model's
     * refresh must not turn the stop intent into a start either. */
    {
        interleave_init(&fixture);
        interleave_run(&fixture);
        CHECK_MSG(unsleep_model_set_duration(&fixture.model, UNSLEEP_DURATION_HOURS_1) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Second toggle fixture selects 1 hour");
        u_driver_drain(&fixture);
        u_driver_advance(&fixture, 61UL * 60UL);
        CHECK_MSG(!unsleep_model_toggle(&fixture.model),
                  "A toggle past the deadline reports stopped");
        CHECK_MSG(!unsleep_model_running(&fixture.model),
                  "A toggle past the deadline stays stopped");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == UNSLEEP_STOP_EXPIRED,
                  "A toggle past the deadline reports the expiry reason");
        u_driver_drain(&fixture);
        CHECK_MSG(fixture.releases == 1 && fixture.applies == 1,
                  "A toggle past the deadline releases once and applies nothing");
    }

    /* A stopped session toggled on is a genuine, explicit start. */
    {
        interleave_init(&fixture);
        CHECK_MSG(unsleep_model_toggle(&fixture.model),
                  "A toggle on a stopped session starts it");
        CHECK_MSG(unsleep_model_running(&fixture.model),
                  "A stopped session toggles into running");
        u_driver_drain(&fixture);
        CHECK_MSG(unsleep_model_request_confirmed(&fixture.model),
                  "The toggled start is confirmed");
        CHECK_MSG(unsleep_model_duration(&fixture.model) == UNSLEEP_DURATION_UNLIMITED,
                  "The toggled start uses the unlimited default");
        CHECK_MSG(!unsleep_model_display_selected(&fixture.model),
                  "The toggled start uses the display-off default");
        CHECK_MSG(u_notification_count(&fixture) == 0, "The toggled start is silent");
        CHECK_MSG(!unsleep_model_toggle(&fixture.model),
                  "Toggling the fresh session stops it again");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == UNSLEEP_STOP_MANUAL,
                  "The second toggle is a manual stop");
    }

    /* A stopped session is started only when the battery gate allows it; a
     * refused start never applies a request and reports the battery reason. */
    {
        interleave_init(&fixture);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20);
        unsleep_model_observe(&fixture.model, &sample);
        CHECK_MSG(!unsleep_model_toggle(&fixture.model),
                  "A toggle start on a low battery is refused");
        CHECK_MSG(!unsleep_model_running(&fixture.model),
                  "A refused toggle start stays stopped");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == UNSLEEP_STOP_LOW_BATTERY,
                  "A refused toggle start reports the battery reason");
        u_driver_drain(&fixture);
        CHECK_MSG(u_notification_count(&fixture) == 1,
                  "A refused toggle start notifies low battery once");
        CHECK_MSG(fixture.applies == 0, "A refused toggle start applies no request");
        CHECK_MSG(fixture.releases == 0, "A refused toggle start releases nothing");
        sample = u_battery(UNSLEEP_AC_PLUGGED, 1, 20);
        unsleep_model_observe(&fixture.model, &sample);
        CHECK_MSG(unsleep_model_toggle(&fixture.model), "A toggle start on AC is allowed");
        u_driver_drain(&fixture);
        CHECK_MSG(fixture.applies == 1 &&
                      unsleep_model_request_confirmed(&fixture.model),
                  "The allowed toggle start applies exactly one request");
        CHECK_MSG(u_notification_count(&fixture) == 1,
                  "The allowed toggle start adds no notice");
    }
}

/* --- stop_at_deadline_keeps_the_expiry_reason ---------------------------- */

static void stop_at_deadline_keeps_the_expiry_reason(void)
{
    static const unsigned long moment_seconds[3] = { 1740UL, 1800UL, 1860UL };
    static const unsleep_stop_reason urgent[4] = {
        UNSLEEP_STOP_SLEEP,
        UNSLEEP_STOP_LOW_BATTERY,
        UNSLEEP_STOP_BATTERY_UNKNOWN,
        UNSLEEP_STOP_REQUEST_FAILED
    };
    u_driver fixture;
    unsleep_battery_sample sample;
    unsleep_stop_reason expected;
    unsigned long remaining;
    int applies;
    int path;
    int moment;
    int index;

    /* Priority boundary: a deadline already reached outranks an ordinary stop.
     * The direct stop and the toggle must agree on this, and neither may start
     * anything. Both are checked before, exactly at and past the deadline. */
    for (path = 0; path < 2; path++) {
        for (moment = 0; moment < 3; moment++) {
            interleave_init(&fixture);
            interleave_run_with_display(&fixture);
            CHECK_MSG(unsleep_model_set_duration(&fixture.model, UNSLEEP_DURATION_MINUTES_30) ==
                          UNSLEEP_DURATION_UPDATED,
                      "Deadline fixture selects 30 minutes");
            u_driver_drain(&fixture);
            u_driver_advance(&fixture, moment_seconds[moment]);
            CHECK_MSG(unsleep_model_running(&fixture.model),
                      "The session is still running before the stop");
            applies = fixture.applies;
            if (path == 1) {
                CHECK_MSG(!unsleep_model_toggle(&fixture.model),
                          "A toggle reports stopped");
            } else {
                unsleep_model_stop(&fixture.model, UNSLEEP_STOP_MANUAL);
            }
            CHECK_MSG(!unsleep_model_running(&fixture.model), "The session is stopped");
            /* The intent is always stop; only the recorded reason depends on
             * whether the deadline had already been reached. */
            expected = moment == 0 ? UNSLEEP_STOP_MANUAL : UNSLEEP_STOP_EXPIRED;
            CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == expected,
                      "Stop reason matches the moment relative to the deadline");
            CHECK_MSG(u_status_contains(&fixture.model, moment == 0 ? L"手动" : L"到期"),
                      "The tooltip explains the stop");
            CHECK_MSG(!unsleep_model_remaining_time(&fixture.model, &remaining),
                      "No countdown is left");
            CHECK_MSG(!unsleep_model_display_selected(&fixture.model),
                      "The display option is cleared");
            CHECK_MSG(unsleep_model_duration(&fixture.model) ==
                          UNSLEEP_DURATION_MINUTES_30,
                      "The disabled duration selection is kept");
            u_driver_drain(&fixture);
            CHECK_MSG(fixture.applies == applies, "No system request is applied");
            CHECK_MSG(fixture.releases == 1, "The request is released exactly once");
            CHECK_MSG(u_notification_count(&fixture) == 0, "The stop is silent");
            /* Time and samples after the stop never restart it. */
            u_driver_advance(&fixture, 200UL * 60UL);
            sample = u_no_battery();
            unsleep_model_observe(&fixture.model, &sample);
            u_driver_drain(&fixture);
            CHECK_MSG(!unsleep_model_running(&fixture.model),
                      "Nothing restarts the stopped session");
            CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == expected,
                      "The reason is not rewritten");
            CHECK_MSG(fixture.applies == applies, "No request appears after the stop");
            /* Only an explicit start brings it back, as a fresh default session. */
            CHECK_MSG(unsleep_model_start(&fixture.model), "An explicit start is allowed");
            u_driver_drain(&fixture);
            CHECK_MSG(unsleep_model_running(&fixture.model) &&
                          unsleep_model_request_confirmed(&fixture.model),
                      "The explicit start is confirmed");
            CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == UNSLEEP_STOP_NONE &&
                          unsleep_model_duration(&fixture.model) ==
                              UNSLEEP_DURATION_UNLIMITED,
                      "The explicit start is a new default session");
            CHECK_MSG(fixture.applies == applies + 1,
                      "The explicit start applies once");
        }
    }

    /* Urgent reasons keep their own reason even at a reached deadline: sleep and
     * battery protection are never demoted to an ordinary expiry. */
    for (index = 0; index < 4; index++) {
        interleave_init(&fixture);
        interleave_run(&fixture);
        CHECK_MSG(unsleep_model_set_duration(&fixture.model, UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Urgent deadline fixture selects 30 minutes");
        u_driver_drain(&fixture);
        u_driver_advance(&fixture, 31UL * 60UL);
        applies = fixture.applies;
        unsleep_model_stop(&fixture.model, urgent[index]);
        CHECK_MSG(!unsleep_model_running(&fixture.model),
                  "The urgent stop stops the session");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == urgent[index],
                  "The urgent reason is kept");
        u_driver_drain(&fixture);
        CHECK_MSG(fixture.applies == applies, "The urgent stop applies no request");
        CHECK_MSG(fixture.releases == 1, "The urgent stop releases once");
    }

    /* A stop on an unlimited session reads no deadline at all; it is manual. */
    {
        u_driver unlimited;

        interleave_init(&unlimited);
        interleave_run(&unlimited);
        u_driver_advance(&unlimited, 500UL * 60UL);
        unsleep_model_stop(&unlimited.model, UNSLEEP_STOP_MANUAL);
        CHECK_MSG(!unsleep_model_running(&unlimited.model),
                  "An unlimited session stops on demand");
        CHECK_MSG(unsleep_model_stop_reason(&unlimited.model) == UNSLEEP_STOP_MANUAL,
                  "An unlimited session has no expiry to report");
        u_driver_drain(&unlimited);
        CHECK_MSG(unlimited.releases == 1, "The unlimited stop releases once");
    }
}

/* --- unlimited_stop_does_not_read_the_clock ------------------------------ */

static void unlimited_stop_does_not_read_the_clock(void)
{
    u_driver fixture;
    u_driver finite;
    unsigned long remaining;
    int applies;

    /* The documented contract for stop(): the monotonic clock is read only
     * when the running session has a deadline. A clock that never advances
     * must not change the outcome of an ordinary stop on an unlimited session,
     * and a deadline that is somehow pending must still win. */
    interleave_init(&fixture);
    interleave_run(&fixture);
    CHECK_MSG(unsleep_model_running(&fixture.model), "The unlimited fixture is running");
    CHECK_MSG(!unsleep_model_remaining_time(&fixture.model, &remaining),
              "The unlimited session has no countdown");
    applies = fixture.applies;
    unsleep_model_stop(&fixture.model, UNSLEEP_STOP_MANUAL);
    CHECK_MSG(!unsleep_model_running(&fixture.model), "An unlimited session stops");
    CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == UNSLEEP_STOP_MANUAL,
              "An unlimited ordinary stop reports manual without reading the clock");
    u_driver_drain(&fixture);
    CHECK_MSG(fixture.applies == applies, "An unlimited stop applies nothing");
    CHECK_MSG(fixture.releases == 1, "An unlimited stop releases once");
    CHECK_MSG(u_notification_count(&fixture) == 0, "An unlimited stop is silent");

    /* Finite sessions keep the expiry boundary; the guard only skips the
     * read when there is no deadline to compare. */
    interleave_init(&finite);
    interleave_run(&finite);
    CHECK_MSG(unsleep_model_set_duration(&finite.model, UNSLEEP_DURATION_HOURS_1) ==
                  UNSLEEP_DURATION_UPDATED,
              "The finite fixture arms one hour");
    u_driver_advance(&finite, 61UL * 60UL);
    unsleep_model_stop(&finite.model, UNSLEEP_STOP_MANUAL);
    CHECK_MSG(unsleep_model_stop_reason(&finite.model) == UNSLEEP_STOP_EXPIRED,
              "A finite session past the deadline still reports expired");
}

/* --- restart_after_every_stop_reason ------------------------------------- */

static void restart_after_every_stop_reason(void)
{
    struct stop_case {
        unsleep_stop_reason reason;
        unsleep_duration duration;
        int expect_notice;
    };
    static const struct stop_case cases[5] = {
        { UNSLEEP_STOP_MANUAL, UNSLEEP_DURATION_MINUTES_30, 0 },
        { UNSLEEP_STOP_EXPIRED, UNSLEEP_DURATION_HOURS_1, 0 },
        { UNSLEEP_STOP_LOW_BATTERY, UNSLEEP_DURATION_HOURS_2, 1 },
        { UNSLEEP_STOP_BATTERY_UNKNOWN, UNSLEEP_DURATION_MINUTES_30, 1 },
        { UNSLEEP_STOP_SLEEP, UNSLEEP_DURATION_HOURS_2, 0 }
    };
    u_driver fixture;
    unsleep_battery_sample sample;
    unsigned long remaining;
    int index;

    /* Every stop reason leaves the app stopped; only an explicit start begins
     * a new default session, and it never inherits the previous session. */
    for (index = 0; index < 5; index++) {
        interleave_init(&fixture);
        interleave_run_with_display(&fixture);
        CHECK_MSG(unsleep_model_set_duration(&fixture.model, cases[index].duration) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Finite duration before the stop");
        u_driver_drain(&fixture);
        unsleep_model_stop(&fixture.model, cases[index].reason);
        CHECK_MSG(!unsleep_model_running(&fixture.model), "The session is stopped");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == cases[index].reason,
                  "The stop reason is recorded");
        CHECK_MSG(!unsleep_model_display_selected(&fixture.model),
                  "The stop clears the display option");
        CHECK_MSG(!unsleep_model_remaining_time(&fixture.model, &remaining),
                  "The stop clears the countdown");
        u_driver_drain(&fixture);
        CHECK_MSG(u_notification_count(&fixture) ==
                      (cases[index].expect_notice ? 1 : 0),
                  "Only the announced reasons notify");
        /* Time passing and observations while stopped never restart. */
        u_driver_advance(&fixture, 200UL * 60UL);
        sample = u_no_battery();
        unsleep_model_observe(&fixture.model, &sample);
        u_driver_drain(&fixture);
        CHECK_MSG(!unsleep_model_running(&fixture.model),
                  "Time and samples never restart");
        CHECK_MSG(fixture.applies == 1, "No automatic request after the stop");
        /* An explicit start is a new default session and is silent about the
         * previous stop; it never replays the old duration or display option. */
        CHECK_MSG(unsleep_model_start(&fixture.model), "An explicit start is allowed");
        u_driver_drain(&fixture);
        CHECK_MSG(unsleep_model_running(&fixture.model) &&
                      unsleep_model_request_confirmed(&fixture.model),
                  "The explicit start is confirmed");
        CHECK_MSG(unsleep_model_duration(&fixture.model) == UNSLEEP_DURATION_UNLIMITED,
                  "The explicit start defaults to unlimited");
        CHECK_MSG(!unsleep_model_display_selected(&fixture.model),
                  "The explicit start defaults to display-off");
        CHECK_MSG(!unsleep_model_remaining_time(&fixture.model, &remaining),
                  "The explicit start has no countdown");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.model) == UNSLEEP_STOP_NONE,
                  "The explicit start clears the stop reason");
        CHECK_MSG(fixture.applies == 2,
                  "The explicit start applies exactly once");
    }

    /* A real request failure goes through the adapter result, not a direct
     * stop call: it stops, revokes the option, notifies once and never restarts. */
    {
        u_driver failure;

        interleave_init(&failure);
        failure.apply_ok = 0;
        CHECK_MSG(unsleep_model_start(&failure.model), "Failure start is requested");
        u_driver_drain(&failure);
        CHECK_MSG(!unsleep_model_running(&failure.model),
                  "The failed request stops the session");
        CHECK_MSG(unsleep_model_stop_reason(&failure.model) == UNSLEEP_STOP_REQUEST_FAILED,
                  "The failed request records the failure reason");
        CHECK_MSG(!unsleep_model_display_selected(&failure.model),
                  "The failed request clears the display option");
        CHECK_MSG(!unsleep_model_remaining_time(&failure.model, &remaining),
                  "The failed request leaves no countdown");
        CHECK_MSG(failure.releases == 1, "The failed request is reverted once");
        CHECK_MSG(u_notification_count(&failure) == 1,
                  "The failed request notifies once");
        failure.apply_ok = 1;
        u_driver_advance(&failure, 200UL * 60UL);
        sample = u_no_battery();
        unsleep_model_observe(&failure.model, &sample);
        u_driver_drain(&failure);
        CHECK_MSG(!unsleep_model_running(&failure.model),
                  "Time and samples never restart after a failure");
        CHECK_MSG(failure.applies == 1, "No automatic request after a failure");
        CHECK_MSG(unsleep_model_start(&failure.model),
                  "An explicit start after a failure is allowed");
        u_driver_drain(&failure);
        CHECK_MSG(unsleep_model_request_confirmed(&failure.model),
                  "The explicit start after a failure is confirmed");
        CHECK_MSG(u_notification_count(&failure) == 1,
                  "The explicit start after a failure adds no notice");
    }

    /* A stopped session is not restarted by observations, but a more urgent
     * cause still upgrades the recorded reason so the tooltip stays accurate. */
    {
        u_driver stopped;

        interleave_init(&stopped);
        unsleep_model_stop(&stopped.model, UNSLEEP_STOP_MANUAL);
        u_driver_drain(&stopped);
        sample = u_unknown_battery();
        unsleep_model_observe(&stopped.model, &sample);
        CHECK_MSG(unsleep_model_stop_reason(&stopped.model) == UNSLEEP_STOP_MANUAL,
                  "A stopped session ignores battery samples until it is running again");
        unsleep_model_stop(&stopped.model, UNSLEEP_STOP_SLEEP);
        CHECK_MSG(unsleep_model_stop_reason(&stopped.model) == UNSLEEP_STOP_SLEEP,
                  "A later sleep takes priority while stopped");
        unsleep_model_stop(&stopped.model, UNSLEEP_STOP_MANUAL);
        CHECK_MSG(unsleep_model_stop_reason(&stopped.model) == UNSLEEP_STOP_SLEEP,
                  "A later manual stop cannot soften the sleep reason");
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 5);
        unsleep_model_observe(&stopped.model, &sample);
        CHECK_MSG(unsleep_model_stop_reason(&stopped.model) == UNSLEEP_STOP_SLEEP,
                  "A low battery sample while stopped adds nothing for a completed stop");
        u_driver_drain(&stopped);
        CHECK_MSG(!unsleep_model_running(&stopped.model),
                  "Stopped reason changes never restart");
        CHECK_MSG(stopped.applies == 0, "Stopped reason changes apply nothing");
        CHECK_MSG(u_notification_count(&stopped) == 0,
                  "Stopped observations stay silent");
    }
}

int main(void)
{
    duration_tiers();
    duration_deadline_boundaries();
    duration_retiming_and_reset();
    duration_expiry_cross_events();
    duration_clock_and_overflow();
    toggle_at_deadline_keeps_the_intent();
    stop_at_deadline_keeps_the_expiry_reason();
    unlimited_stop_does_not_read_the_clock();
    restart_after_every_stop_reason();
    return u_report("duration");
}
