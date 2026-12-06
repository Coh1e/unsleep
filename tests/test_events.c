#include "test_harness.h"
#include "test_support.h"

/* C89 port of the event-interlacing suites:
 * events_sleep_and_resume, events_lock_expiry_and_battery and
 * events_failure_and_late_results from tests/core_tests.cpp.
 *
 * The Interleave fixture from the C++ suite is a static helper here: it starts
 * a confirmed session (optionally with the display request) so each block reads
 * the same way as the original.
 */

/* --- fixtures ------------------------------------------------------------ */

typedef struct interleave {
    u_driver driver;
} interleave;

static void interleave_init(interleave *fixture)
{
    unsleep_battery_sample sample;

    u_driver_init(&fixture->driver, 20);
    sample = u_no_battery();
    unsleep_model_observe(&fixture->driver.model, &sample);
    unsleep_model_observe_session(&fixture->driver.model, UNSLEEP_SESSION_UNLOCKED);
}

static void interleave_run(interleave *fixture)
{
    CHECK_MSG(unsleep_model_start(&fixture->driver.model), "Interleave fixture starts");
    u_driver_drain(&fixture->driver);
    CHECK_MSG(unsleep_model_request_confirmed(&fixture->driver.model),
              "Interleave fixture confirmed");
}

/* Starts a confirmed session and selects the display option for it. */
static void interleave_run_with_display(interleave *fixture)
{
    interleave_run(fixture);
    CHECK_MSG(unsleep_model_toggle_display(&fixture->driver.model) == UNSLEEP_DISPLAY_ENABLED,
              "Interleave fixture requests the display");
    u_driver_drain(&fixture->driver);
    CHECK_MSG(unsleep_model_display_confirmed(&fixture->driver.model),
              "Interleave fixture display confirmed");
}

/* Matches the C++ "!actions.empty() && all release_request" assertion. */
static int all_full_release(const unsleep_action *actions, int count)
{
    int i;

    if (count <= 0) return 0;
    for (i = 0; i < count; i++) {
        if (actions[i] != UNSLEEP_ACTION_RELEASE) return 0;
    }
    return 1;
}

/* --- C4: sleep and resume ------------------------------------------------ */

static void events_sleep_and_resume(void)
{
    /* Suspend stops the session and releases both requests. */
    {
        interleave fixture;
        unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
        unsigned long seconds;
        int action_count;

        interleave_init(&fixture);
        interleave_run_with_display(&fixture);
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "Suspend stops the running session");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_SLEEP,
                  "Suspend stop reason is sleep");
        CHECK_MSG(!unsleep_model_display_selected(&fixture.driver.model),
                  "Suspend clears the this-session display option");
        CHECK_MSG(!unsleep_model_remaining_time(&fixture.driver.model, &seconds),
                  "Suspend clears any countdown");
        action_count = unsleep_model_take_actions(&fixture.driver.model, actions,
                                                  UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
                  "Suspend queues one full release");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(u_notification_count(&fixture.driver) == 0, "Suspend is not announced");
        CHECK_MSG(u_status_contains(&fixture.driver.model, L"系统睡眠"),
                  "Suspend reason is displayed");
    }

    /* Resume after a suspend: still stopped, release already confirmed, silent. */
    {
        interleave fixture;
        int applies;
        int releases;

        interleave_init(&fixture);
        interleave_run(&fixture);
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        u_driver_drain(&fixture.driver);
        applies = fixture.driver.applies;
        releases = fixture.driver.releases;
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        u_driver_drain(&fixture.driver);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "Automatic resume does not restart the session");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_SLEEP,
                  "Resume keeps the sleep reason");
        CHECK_MSG(fixture.driver.applies == applies, "Resume re-applies no system request");
        CHECK_MSG(fixture.driver.releases == releases, "Resume queues no second release");
        CHECK_MSG(u_notification_count(&fixture.driver) == 0, "Resume is silent");
        CHECK_MSG(!unsleep_model_release_unconfirmed(&fixture.driver.model),
                  "Resume invents no release state");
    }

    /* Resume with no earlier suspend notification (the pre-sleep event was
     * missed) must still stop a running session. */
    {
        interleave fixture;

        interleave_init(&fixture);
        interleave_run(&fixture);
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "A resume-only event stops a running session");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_SLEEP,
                  "Resume-only stop reason is sleep");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(fixture.driver.releases == 1, "Resume-only stop releases both requests");
        CHECK_MSG(fixture.driver.applies == 1, "Resume-only stop never re-applies the request");
    }

    /* Repeated resume notifications while stopped change nothing at all. */
    {
        interleave fixture;
        int index;

        interleave_init(&fixture);
        interleave_run(&fixture);
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        u_driver_drain(&fixture.driver);
        for (index = 0; index < 3; index++) {
            unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        }
        u_driver_drain(&fixture.driver);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model), "Repeated resumes never restart");
        CHECK_MSG(fixture.driver.applies == 1 && fixture.driver.releases == 1,
                  "Repeated resumes queue no extra API work");
        CHECK_MSG(u_notification_count(&fixture.driver) == 0, "Repeated resumes stay silent");
    }

    /* Explicit start after a sleep stop is a fresh, silent, default session. */
    {
        interleave fixture;

        interleave_init(&fixture);
        interleave_run(&fixture);
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        u_driver_drain(&fixture.driver);
        CHECK_MSG(unsleep_model_start(&fixture.driver.model),
                  "An explicit start after sleep is allowed");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(unsleep_model_running(&fixture.driver.model) &&
                      unsleep_model_request_confirmed(&fixture.driver.model),
                  "The explicit start after sleep is confirmed");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_NONE,
                  "A new session clears the stop reason");
        CHECK_MSG(unsleep_model_duration(&fixture.driver.model) == UNSLEEP_DURATION_UNLIMITED,
                  "The explicit start after sleep defaults to unlimited");
        CHECK_MSG(!unsleep_model_display_selected(&fixture.driver.model),
                  "The explicit start after sleep defaults to display-off");
        CHECK_MSG(u_notification_count(&fixture.driver) == 0,
                  "The explicit start after sleep is silent");
        CHECK_MSG(fixture.driver.applies == 2,
                  "The explicit start after sleep applies one request");
    }

    /* Sleep beats every other reason observed in the same cycle. */
    {
        interleave fixture;
        unsleep_battery_sample sample;

        interleave_init(&fixture);
        interleave_run(&fixture);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20);
        unsleep_model_observe(&fixture.driver.model, &sample);
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_SLEEP,
                  "Sleep outranks low battery in the same cycle");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(fixture.driver.releases == 1, "The combined sleep cycle releases once");
    }

    /* A pending display request plus a sleep stop releases everything; the
     * late display success must not hold anything awake. */
    {
        interleave fixture;
        unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
        unsleep_action late[UNSLEEP_ACTION_QUEUE_CAPACITY];
        int action_count;
        int late_count;

        interleave_init(&fixture);
        interleave_run(&fixture);
        CHECK_MSG(unsleep_model_toggle_display(&fixture.driver.model) == UNSLEEP_DISPLAY_ENABLED,
                  "Sleep-during-pending fixture requests the display");
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        action_count = unsleep_model_take_actions(&fixture.driver.model, actions,
                                                  UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(action_count == 1 && actions[0] == UNSLEEP_ACTION_RELEASE,
                  "A sleep stop during a pending display apply releases everything");
        unsleep_model_on_display_result(&fixture.driver.model, 1, 0);
        late_count = unsleep_model_take_actions(&fixture.driver.model, late,
                                                UNSLEEP_ACTION_QUEUE_CAPACITY);
        CHECK_MSG(all_full_release(late, late_count),
                  "A late display success after sleep only releases");
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model) &&
                      !unsleep_model_display_confirmed(&fixture.driver.model),
                  "A late display success after sleep revives nothing");
    }
}

/* --- C4: lock, expiry and battery ---------------------------------------- */

static void events_lock_expiry_and_battery(void)
{
    /* Lock, then the deadline passes, then unlock: nothing is restored. */
    {
        interleave fixture;

        interleave_init(&fixture);
        interleave_run_with_display(&fixture);
        CHECK_MSG(unsleep_model_set_duration(&fixture.driver.model,
                                             UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Lock-expiry selects 30 minutes");
        u_driver_drain(&fixture.driver);
        u_driver_advance(&fixture.driver, 600);
        unsleep_model_observe_session(&fixture.driver.model, UNSLEEP_SESSION_LOCKED);
        CHECK_MSG(unsleep_model_running(&fixture.driver.model),
                  "Lock keeps the system request running");
        CHECK_MSG(!unsleep_model_display_confirmed(&fixture.driver.model),
                  "Lock releases the display request");
        u_driver_drain(&fixture.driver);
        u_driver_advance(&fixture.driver, 1500);
        unsleep_model_observe_session(&fixture.driver.model, UNSLEEP_SESSION_UNLOCKED);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "Unlock after the deadline does not revive the session");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_EXPIRED,
                  "Unlock after the deadline reports expiry");
        CHECK_MSG(!unsleep_model_display_selected(&fixture.driver.model),
                  "Unlock after the deadline restores no display option");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(fixture.driver.display_applies == 1,
                  "Unlock after the deadline applies no display request");
        CHECK_MSG(u_notification_count(&fixture.driver) == 0, "The lock-expiry route is silent");
    }

    /* Battery observation in the same cycle as the deadline: battery wins. */
    {
        interleave fixture;
        unsleep_battery_sample sample;

        interleave_init(&fixture);
        interleave_run(&fixture);
        CHECK_MSG(unsleep_model_set_duration(&fixture.driver.model,
                                             UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Battery-expiry selects 30 minutes");
        u_driver_drain(&fixture.driver);
        u_driver_advance(&fixture.driver, 1800);
        sample = u_no_battery();
        unsleep_model_observe(&fixture.driver.model, &sample);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "The deadline alone stops the session");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_EXPIRED,
                  "The deadline alone reports expiry");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(u_notification_count(&fixture.driver) == 0, "Expiry itself is silent");
        /* A low battery that only becomes visible once the sample arrives is
         * the conservative stop for that sample: it notifies once and never
         * restarts. The already-recorded expiry keeps its reason because the
         * session had already ended; no second release is requested. */
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20);
        unsleep_model_observe(&fixture.driver.model, &sample);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "A later low battery never restarts the session");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_EXPIRED,
                  "A completed stop keeps its recorded expiry reason");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(u_notification_count(&fixture.driver) == 0,
                  "A low battery after the stop is already recorded is not re-announced");
        CHECK_MSG(fixture.driver.releases == 1,
                  "The later low battery asks for no second release");
    }

    /* Low battery and the deadline in the true same cycle: one notification. */
    {
        interleave fixture;
        unsleep_battery_sample sample;

        interleave_init(&fixture);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 50);
        unsleep_model_observe(&fixture.driver.model, &sample);
        CHECK_MSG(unsleep_model_start(&fixture.driver.model),
                  "Battery-deadline fixture starts on battery");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(unsleep_model_set_duration(&fixture.driver.model,
                                             UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Battery-deadline fixture selects 30 minutes");
        u_driver_drain(&fixture.driver);
        u_driver_advance(&fixture.driver, 1800);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20);
        unsleep_model_observe(&fixture.driver.model, &sample);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "Same-cycle low battery and deadline stop the session");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_LOW_BATTERY,
                  "Same-cycle low battery wins over the deadline");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(fixture.driver.releases == 1 && u_notification_count(&fixture.driver) == 1,
                  "Same-cycle stop releases once and notifies once");
        CHECK_MSG(u_status_contains(&fixture.driver.model, L"20%"),
                  "Same-cycle stop shows the battery threshold");
    }

    /* Low battery then sleep: sleep keeps priority for the reason, but the
     * single low-battery notice has already been delivered and is not repeated. */
    {
        interleave fixture;
        unsleep_battery_sample sample;

        interleave_init(&fixture);
        interleave_run(&fixture);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20);
        unsleep_model_observe(&fixture.driver.model, &sample);
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_LOW_BATTERY,
                  "Low battery stops first");
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_SLEEP,
                  "Sleep then takes the reason priority");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(u_notification_count(&fixture.driver) == 1,
                  "Only one battery notice is delivered");
        CHECK_MSG(fixture.driver.releases == 1, "One release covers both stop causes");
    }

    /* Battery and sleep in the same cycle through the model's stop path. */
    {
        interleave fixture;
        unsleep_battery_sample sample;

        interleave_init(&fixture);
        interleave_run(&fixture);
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        sample = u_battery(UNSLEEP_AC_UNPLUGGED, 1, 20);
        unsleep_model_observe(&fixture.driver.model, &sample);
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_SLEEP,
                  "Battery observed after sleep does not replace the sleep reason");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(fixture.driver.releases == 1 && u_notification_count(&fixture.driver) == 0,
                  "The sleep stop stays silent and releases once");
    }
}

/* --- C4: failure and late results ---------------------------------------- */

static void events_failure_and_late_results(void)
{
    /* A request failure stops; a following resume can only change the reason,
     * never restart, and the single fault notice is not repeated. */
    {
        interleave fixture;

        interleave_init(&fixture);
        fixture.driver.apply_ok = 0;
        CHECK_MSG(unsleep_model_start(&fixture.driver.model),
                  "Failure fixture requests the system");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "A failed request stops the session");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) ==
                      UNSLEEP_STOP_REQUEST_FAILED,
                  "A failed request records the failure reason");
        CHECK_MSG(u_notification_count(&fixture.driver) == 1, "A failed request notifies once");
        fixture.driver.applies = 0;
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_SLEEP);
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_SLEEP,
                  "Sleep outranks a recorded request failure");
        u_driver_drain(&fixture.driver);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model) && fixture.driver.applies == 0,
                  "A resume after a failure applies nothing");
        CHECK_MSG(u_notification_count(&fixture.driver) == 1,
                  "A resume after a failure does not re-notify");
    }

    /* Manual stop then a late success and a late failure: silent, no revival. */
    {
        interleave fixture;
        int applies;

        interleave_init(&fixture);
        interleave_run(&fixture);
        unsleep_model_stop(&fixture.driver.model, UNSLEEP_STOP_MANUAL);
        unsleep_model_on_request_result(&fixture.driver.model, 1, 0);
        unsleep_model_on_display_result(&fixture.driver.model, 1, 0);
        u_driver_drain(&fixture.driver);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "Late successes after a manual stop revive nothing");
        CHECK_MSG(!unsleep_model_request_confirmed(&fixture.driver.model) &&
                      !unsleep_model_display_confirmed(&fixture.driver.model),
                  "Late successes after a manual stop confirm nothing");
        CHECK_MSG(u_notification_count(&fixture.driver) == 0,
                  "Late successes after a manual stop are silent");
        applies = fixture.driver.applies;
        unsleep_model_on_display_release_result(&fixture.driver.model, 0, 7);
        u_driver_drain(&fixture.driver);
        CHECK_MSG(u_notification_count(&fixture.driver) == 0,
                  "A late release failure does not notify");
        CHECK_MSG(fixture.driver.applies == applies,
                  "A late release failure applies nothing");
        CHECK_MSG(unsleep_model_stop_reason(&fixture.driver.model) == UNSLEEP_STOP_MANUAL,
                  "Late results keep the manual stop reason");
    }

    /* An expired session with a late success stays expired and stopped. */
    {
        interleave fixture;
        unsleep_battery_sample sample;
        unsigned long seconds;

        interleave_init(&fixture);
        interleave_run(&fixture);
        CHECK_MSG(unsleep_model_set_duration(&fixture.driver.model,
                                             UNSLEEP_DURATION_MINUTES_30) ==
                      UNSLEEP_DURATION_UPDATED,
                  "Late-result fixture selects 30 minutes");
        u_driver_drain(&fixture.driver);
        u_driver_advance(&fixture.driver, 1860);
        sample = u_no_battery();
        unsleep_model_observe(&fixture.driver.model, &sample);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model), "The fixture expires");
        unsleep_model_on_request_result(&fixture.driver.model, 1, 0);
        u_driver_drain(&fixture.driver);
        CHECK_MSG(!unsleep_model_running(&fixture.driver.model),
                  "A late success after expiry revives nothing");
        CHECK_MSG(!unsleep_model_remaining_time(&fixture.driver.model, &seconds),
                  "A late success after expiry re-arms no countdown");
        CHECK_MSG(u_notification_count(&fixture.driver) == 0,
                  "A late success after expiry is silent");
    }
}

int main(void)
{
    events_sleep_and_resume();
    events_lock_expiry_and_battery();
    events_failure_and_late_results();
    return u_report("events");
}
