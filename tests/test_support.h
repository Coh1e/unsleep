#ifndef UNSLEEP_TEST_SUPPORT_H
#define UNSLEEP_TEST_SUPPORT_H

/* Shared fixtures for the core model suites.
 *
 * The driver plays the adapter: it executes queued actions and feeds the results
 * back, and it owns the controllable monotonic clock. Each test executable links
 * test_support.c, so the helpers have one definition and no unused-function
 * warnings.
 */

#include <string.h>
#include <wchar.h>

#include "unsleep/core.h"
#include "unsleep/text.h"

#define U_DRIVER_NOTIFICATIONS 8

typedef struct u_driver {
    unsigned long clock_ms;
    unsleep_model model;
    int applies;
    int releases;
    int display_applies;
    int display_releases;
    int apply_ok;
    int release_ok;
    int display_apply_ok;
    int display_release_ok;
    wchar_t notifications[U_DRIVER_NOTIFICATIONS][UNSLEEP_NOTIFICATION_CAPACITY];
    int notification_count;
} u_driver;

/* no_battery: absent battery, unplugged, no reading. */
unsleep_battery_sample u_no_battery(void);
/* unknown_battery: presence and AC power unknown, no reading. */
unsleep_battery_sample u_unknown_battery(void);
/* read_failure: the sample query itself failed. */
unsleep_battery_sample u_read_failure(void);
/* battery: present battery with the given AC state and optional reading. */
unsleep_battery_sample u_battery(unsleep_ac_state ac, int percent_known, int percent);

void u_driver_init(u_driver *driver, int threshold);
/* Advances the clock without touching the model, like real time passing. */
void u_driver_advance(u_driver *driver, unsigned long seconds);
/* Overwrites the clock, for stale or out-of-order readings. */
void u_driver_set_clock(u_driver *driver, unsigned long milliseconds);
/* Executes queued actions, feeds results back, and collects notifications. */
void u_driver_drain(u_driver *driver);

int u_has(const wchar_t *text, const wchar_t *needle);
int u_contains(const u_driver *driver, const wchar_t *needle);
int u_notification_count(const u_driver *driver);

/* Runs the tooltip text through the model and searches it. */
int u_status_contains(const unsleep_model *model, const wchar_t *needle);
/* Copies the tooltip text; the buffer must hold UNSLEEP_STATUS_CAPACITY. */
void u_status_text(const unsleep_model *model, wchar_t *out);

/* Records a battery sample without draining the action queue. */
void u_observe_battery(u_driver *driver, unsleep_battery_sample sample);
/* Moves queued notifications into the driver without executing actions:
 * draining would hide a queued action from a following take_actions() check. */
int u_collect_notifications(u_driver *driver);

#endif /* UNSLEEP_TEST_SUPPORT_H */
