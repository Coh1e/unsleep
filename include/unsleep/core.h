#ifndef UNSLEEP_CORE_H
#define UNSLEEP_CORE_H

/* Core state model for Unsleep.
 *
 * The model never calls Windows APIs. It consumes explicit inputs (monotonic
 * time, battery samples, session lock state, power-request results, user
 * intents) and produces observable state plus a queue of actions the platform
 * adapter must perform.
 *
 * Time is an injected monotonic millisecond counter, so wall-clock and
 * timezone changes never reach the model. Comparisons are wrap-safe, so a
 * 32-bit counter is enough: the longest session is 120 minutes, far below the
 * 2^31 millisecond half-range.
 *
 * C89 only: block comments, declarations at the top of a block, no stdint.h,
 * no stdbool.h, no long long. See docs/adr/0005-c89-native-win32-toolchain.md.
 */

#include <stddef.h>

#include "unsleep/settings.h"

typedef enum unsleep_battery_presence {
    UNSLEEP_BATTERY_UNKNOWN,
    UNSLEEP_BATTERY_ABSENT,
    UNSLEEP_BATTERY_PRESENT
} unsleep_battery_presence;

typedef enum unsleep_ac_state {
    UNSLEEP_AC_UNKNOWN,
    UNSLEEP_AC_PLUGGED,
    UNSLEEP_AC_UNPLUGGED
} unsleep_ac_state;

typedef struct unsleep_battery_sample {
    unsleep_battery_presence presence;
    unsleep_ac_state ac;
    int percent_known; /* 1 when percent holds a reading */
    int percent;
    int read_failed; /* the system query itself failed */
} unsleep_battery_sample;

typedef enum unsleep_stop_reason {
    UNSLEEP_STOP_NONE,
    UNSLEEP_STOP_MANUAL,
    UNSLEEP_STOP_EXPIRED,
    UNSLEEP_STOP_REQUEST_FAILED,
    UNSLEEP_STOP_BATTERY_UNKNOWN,
    UNSLEEP_STOP_LOW_BATTERY,
    UNSLEEP_STOP_SLEEP
} unsleep_stop_reason;

/* The four product choices; nothing else is selectable or persisted. */
typedef enum unsleep_duration {
    UNSLEEP_DURATION_UNLIMITED,
    UNSLEEP_DURATION_MINUTES_30,
    UNSLEEP_DURATION_HOURS_1,
    UNSLEEP_DURATION_HOURS_2
} unsleep_duration;

/* The target is explicit so the adapter can report system and display request
 * results independently. UNSLEEP_ACTION_RELEASE releases both requests; the
 * display-only variant keeps the system request in place. */
typedef enum unsleep_action {
    UNSLEEP_ACTION_APPLY_SYSTEM,
    UNSLEEP_ACTION_APPLY_DISPLAY,   /* system + display; needs a confirmed system request */
    UNSLEEP_ACTION_RELEASE_DISPLAY, /* lock or display toggle off; keeps the system request */
    UNSLEEP_ACTION_RELEASE          /* stop/exit; releases system and display requests */
} unsleep_action;

typedef enum unsleep_request_target {
    UNSLEEP_TARGET_SYSTEM,
    UNSLEEP_TARGET_DISPLAY
} unsleep_request_target;

typedef enum unsleep_session_state {
    UNSLEEP_SESSION_UNKNOWN,
    UNSLEEP_SESSION_UNLOCKED,
    UNSLEEP_SESSION_LOCKED
} unsleep_session_state;

typedef enum unsleep_threshold_change {
    UNSLEEP_THRESHOLD_CHANGE_REJECTED,  /* not one of 10/20/30; the current threshold stays */
    UNSLEEP_THRESHOLD_CHANGE_UNCHANGED, /* the requested value is already selected */
    UNSLEEP_THRESHOLD_CHANGE_UPDATED,   /* the new threshold applies to the running session */
    UNSLEEP_THRESHOLD_CHANGE_STOPPED    /* the new threshold ended the running session */
} unsleep_threshold_change;

typedef enum unsleep_duration_change {
    UNSLEEP_DURATION_REJECTED,         /* not one of the four product choices */
    UNSLEEP_DURATION_REJECTED_STOPPED, /* selectable only while running */
    UNSLEEP_DURATION_UNCHANGED,        /* already selected */
    UNSLEEP_DURATION_UPDATED           /* deadline recomputed from the current moment */
} unsleep_duration_change;

typedef enum unsleep_display_toggle {
    UNSLEEP_DISPLAY_REJECTED_STOPPED, /* selectable only while running */
    UNSLEEP_DISPLAY_ENABLED,          /* request queued for an unlocked session */
    UNSLEEP_DISPLAY_DEFERRED_LOCKED,  /* selection remembered; applied after unlock */
    UNSLEEP_DISPLAY_DISABLED          /* selection cleared and the request released */
} unsleep_display_toggle;

/* Monotonic milliseconds since an arbitrary origin. Must not go backwards. */
typedef unsigned long (*unsleep_clock_fn)(void *context);

#define UNSLEEP_ACTION_QUEUE_CAPACITY 8
#define UNSLEEP_NOTIFICATION_COUNT 4
#define UNSLEEP_NOTIFICATION_CAPACITY 160
#define UNSLEEP_STATUS_CAPACITY 256

typedef struct unsleep_model {
    int threshold;
    int threshold_persisted;
    unsleep_clock_fn clock;
    void *clock_context;
    unsigned long now;
    unsleep_duration duration;
    int has_deadline;
    unsigned long deadline;
    unsleep_battery_sample sample;
    unsleep_session_state session_state;
    int running;
    int confirmed;
    int release_unconfirmed;
    int display_selected;
    int display_confirmed;
    int display_pending;
    int display_release_unconfirmed;
    unsleep_stop_reason reason;
    unsleep_request_target failed_request;
    int last_error;
    int low_battery_notified;
    int unknown_notified;
    int fault_notified;
    unsleep_action actions[UNSLEEP_ACTION_QUEUE_CAPACITY];
    int action_count;
    wchar_t notifications[UNSLEEP_NOTIFICATION_COUNT][UNSLEEP_NOTIFICATION_CAPACITY];
    int notification_count;
} unsleep_model;

int unsleep_is_valid_duration(unsleep_duration duration);
/* Length of a finite duration in milliseconds; zero for unlimited. */
unsigned long unsleep_duration_length(unsleep_duration duration);
const wchar_t *unsleep_duration_name(unsleep_duration duration);
const wchar_t *unsleep_stop_reason_name(unsleep_stop_reason reason);

/* Initializes the model. Returns 1 on success and 0 when clock is NULL: a
 * model without a time source would silently never expire, so the caller must
 * supply one. The adapter passes a GetTickCount-based counter; tests pass a
 * controllable one. */
int unsleep_model_init(unsleep_model *model, int low_battery_threshold, unsleep_clock_fn clock,
                       void *clock_context);

/* User intents. Every successful start uses the product defaults: system
 * request, display may turn off, no time limit. */
int unsleep_model_start(unsleep_model *model);
void unsleep_model_stop(unsleep_model *model, unsleep_stop_reason reason);
int unsleep_model_toggle(unsleep_model *model);
unsleep_display_toggle unsleep_model_toggle_display(unsleep_model *model);
unsleep_duration_change unsleep_model_set_duration(unsleep_model *model, unsleep_duration duration);
unsleep_threshold_change unsleep_model_set_threshold(unsleep_model *model, int percent);

void unsleep_model_set_threshold_persisted(unsleep_model *model, int persisted);
int unsleep_model_threshold_persisted(const unsleep_model *model);

/* Platform inputs. */
void unsleep_model_observe(unsleep_model *model, const unsleep_battery_sample *sample);
void unsleep_model_observe_session(unsleep_model *model, unsleep_session_state state);
void unsleep_model_on_request_result(unsleep_model *model, int accepted, int error_code);
void unsleep_model_on_display_result(unsleep_model *model, int accepted, int error_code);
void unsleep_model_on_release_result(unsleep_model *model, int released);
void unsleep_model_on_display_release_result(unsleep_model *model, int released, int error_code);

/* A display-only release that reaches the adapter after the session stopped
 * must release everything; issuing the display-only call would re-apply the
 * system request. */
int unsleep_model_requires_full_release(const unsleep_model *model, unsleep_action action);

/* Observable state. */
int unsleep_model_running(const unsleep_model *model);
int unsleep_model_request_confirmed(const unsleep_model *model);
int unsleep_model_release_unconfirmed(const unsleep_model *model);
int unsleep_model_display_selected(const unsleep_model *model);
int unsleep_model_display_confirmed(const unsleep_model *model);
int unsleep_model_display_release_unconfirmed(const unsleep_model *model);
int unsleep_model_display_suppressed(const unsleep_model *model);
unsleep_session_state unsleep_model_session_state(const unsleep_model *model);
unsleep_stop_reason unsleep_model_stop_reason(const unsleep_model *model);
unsleep_request_target unsleep_model_failed_request(const unsleep_model *model);
int unsleep_model_last_error(const unsleep_model *model);
int unsleep_model_threshold(const unsleep_model *model);
unsleep_duration unsleep_model_duration(const unsleep_model *model);
/* Whole seconds left, rounded up. Returns 1 and writes *seconds when a finite
 * deadline is running; returns 0 when stopped or unlimited. */
int unsleep_model_remaining_time(const unsleep_model *model, unsigned long *seconds);

/* Takes up to capacity queued actions and clears them. Returns the count. */
int unsleep_model_take_actions(unsleep_model *model, unsleep_action *out, int capacity);
/* Takes up to capacity queued notifications into out[][UNSLEEP_NOTIFICATION_CAPACITY]. */
int unsleep_model_take_notifications(unsleep_model *model, wchar_t (*out)[UNSLEEP_NOTIFICATION_CAPACITY],
                                     int capacity);
/* Writes the tooltip text. The buffer is always terminated; a buffer too small
 * for the whole text reports 0. */
int unsleep_model_status_text(const unsleep_model *model, wchar_t *out, size_t capacity);

#endif /* UNSLEEP_CORE_H */
