#include "test_harness.h"
#include "test_support.h"

#include <wchar.h>

/* C4 lock and sleep: the display request across lock and unlock, sleep and resume.
 *
 * One executable per acceptance row: a failing case names the row it belongs to.
 */
/* --- interleaving fixture ------------------------------------------------- */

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

static void display_lock_and_unlock(void)
{
    u_driver driver;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int action_count;
    int releases_before_lock;

    u_driver_init(&driver, 20);
    u_observe_battery(&driver, u_no_battery());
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

static void display_unknown_session_state(void)
{
    u_driver driver;
    u_driver full;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int action_count;

    u_driver_init(&driver, 20);
    u_observe_battery(&driver, u_no_battery());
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
    u_observe_battery(&full, u_no_battery());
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

int main(void)
{
    display_lock_and_unlock();
    display_unknown_session_state();
    events_sleep_and_resume();
    events_lock_expiry_and_battery();
    return u_report("c4_lock_sleep");
}
