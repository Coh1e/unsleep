#include "test_support.h"

static unsigned long driver_clock(void *context)
{
    u_driver *driver = (u_driver *)context;
    return driver->clock_ms;
}

unsleep_battery_sample u_no_battery(void)
{
    unsleep_battery_sample sample;

    sample.presence = UNSLEEP_BATTERY_ABSENT;
    sample.ac = UNSLEEP_AC_UNPLUGGED;
    sample.percent_known = 0;
    sample.percent = 0;
    sample.read_failed = 0;
    return sample;
}

unsleep_battery_sample u_unknown_battery(void)
{
    unsleep_battery_sample sample;

    sample.presence = UNSLEEP_BATTERY_UNKNOWN;
    sample.ac = UNSLEEP_AC_UNKNOWN;
    sample.percent_known = 0;
    sample.percent = 0;
    sample.read_failed = 0;
    return sample;
}

unsleep_battery_sample u_read_failure(void)
{
    unsleep_battery_sample sample;

    sample.presence = UNSLEEP_BATTERY_UNKNOWN;
    sample.ac = UNSLEEP_AC_UNKNOWN;
    sample.percent_known = 0;
    sample.percent = 0;
    sample.read_failed = 1;
    return sample;
}

unsleep_battery_sample u_battery(unsleep_ac_state ac, int percent_known, int percent)
{
    unsleep_battery_sample sample;

    sample.presence = UNSLEEP_BATTERY_PRESENT;
    sample.ac = ac;
    sample.percent_known = percent_known;
    sample.percent = percent;
    sample.read_failed = 0;
    return sample;
}

void u_driver_init(u_driver *driver, int threshold)
{
    memset(driver, 0, sizeof *driver);
    driver->apply_ok = 1;
    driver->release_ok = 1;
    driver->display_apply_ok = 1;
    driver->display_release_ok = 1;
    driver->clock_ms = 0;
    (void)unsleep_model_init(&driver->model, threshold, driver_clock, driver);
}

void u_driver_advance(u_driver *driver, unsigned long seconds)
{
    driver->clock_ms += seconds * 1000UL;
}

void u_driver_set_clock(u_driver *driver, unsigned long milliseconds)
{
    driver->clock_ms = milliseconds;
}

void u_driver_drain(u_driver *driver)
{
    unsleep_action batch[UNSLEEP_ACTION_QUEUE_CAPACITY];
    wchar_t texts[UNSLEEP_NOTIFICATION_COUNT][UNSLEEP_NOTIFICATION_CAPACITY];
    int count;
    int taken;
    int i;

    for (;;) {
        count = unsleep_model_take_actions(&driver->model, batch, UNSLEEP_ACTION_QUEUE_CAPACITY);
        if (count <= 0) break;
        for (i = 0; i < count; i++) {
            if (batch[i] == UNSLEEP_ACTION_APPLY_SYSTEM) {
                driver->applies++;
                unsleep_model_on_request_result(&driver->model, driver->apply_ok,
                                                driver->apply_ok ? 0 : 5);
            } else if (batch[i] == UNSLEEP_ACTION_APPLY_DISPLAY) {
                driver->display_applies++;
                unsleep_model_on_display_result(&driver->model, driver->display_apply_ok,
                                                driver->display_apply_ok ? 0 : 6);
            } else if (batch[i] == UNSLEEP_ACTION_RELEASE_DISPLAY) {
                driver->display_releases++;
                unsleep_model_on_display_release_result(&driver->model, driver->display_release_ok,
                                                        driver->display_release_ok ? 0 : 7);
            } else {
                driver->releases++;
                unsleep_model_on_release_result(&driver->model, driver->release_ok);
            }
        }
    }

    taken = unsleep_model_take_notifications(&driver->model, texts, UNSLEEP_NOTIFICATION_COUNT);
    for (i = 0; i < taken; i++) {
        if (driver->notification_count >= U_DRIVER_NOTIFICATIONS) break;
        wcscpy(driver->notifications[driver->notification_count], texts[i]);
        driver->notification_count++;
    }
}

int u_has(const wchar_t *text, const wchar_t *needle)
{
    return wcsstr(text, needle) != NULL;
}

int u_contains(const u_driver *driver, const wchar_t *needle)
{
    int i;

    for (i = 0; i < driver->notification_count; i++) {
        if (u_has(driver->notifications[i], needle)) return 1;
    }
    return 0;
}

int u_notification_count(const u_driver *driver)
{
    return driver->notification_count;
}

void u_status_text(const unsleep_model *model, wchar_t *out)
{
    (void)unsleep_model_status_text(model, out, UNSLEEP_STATUS_CAPACITY);
}

int u_status_contains(const unsleep_model *model, const wchar_t *needle)
{
    wchar_t text[UNSLEEP_STATUS_CAPACITY];

    u_status_text(model, text);
    return u_has(text, needle);
}

void u_observe_battery(u_driver *driver, unsleep_battery_sample sample)
{
    unsleep_model_observe(&driver->model, &sample);
}

int u_collect_notifications(u_driver *driver)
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