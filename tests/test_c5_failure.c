#include "test_harness.h"
#include "test_support.h"

#include <wchar.h>

/* C5 failure: request and release failures, late callbacks, notification de-duplication.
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
    u_observe_battery(&driver, u_no_battery());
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
    CHECK_MSG(u_collect_notifications(&driver) == 0, "Repeated display failure callbacks do not notify");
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
    u_observe_battery(&release, u_no_battery());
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
    CHECK_MSG(u_collect_notifications(&release) == 0,
              "Repeated display release failures do not notify again");
    action_count = unsleep_model_take_actions(&release.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "Repeated display release failures do not queue retries");
    CHECK_MSG(unsleep_model_start(&release.model), "Restart after a failed display release");
    u_driver_drain(&release);
    CHECK_MSG(!unsleep_model_display_selected(&release.model),
              "Restart after a failed display release defaults to display-off");

    /* The same failure while manually turning the option off stops the session. */
    u_driver_init(&manual, 20);
    u_observe_battery(&manual, u_no_battery());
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
    u_observe_battery(&release_full, u_no_battery());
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
    u_observe_battery(&late, u_no_battery());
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
    u_observe_battery(&driver, u_no_battery());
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
    CHECK_MSG(u_collect_notifications(&driver) == 0,
              "A late display release failure after stop does not notify");
    action_count = unsleep_model_take_actions(&driver.model, actions, UNSLEEP_ACTION_QUEUE_CAPACITY);
    CHECK_MSG(action_count == 0, "A late display release failure after stop queues no retry");
    CHECK_MSG(!unsleep_model_display_release_unconfirmed(&driver.model),
              "A late display release failure after stop does not invent a second release state");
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
    request_feedback();
    late_callbacks_and_idempotency();
    display_failures();
    stale_action_targets();
    events_failure_and_late_results();
    return u_report("c5_failure");
}
