// seagrass — the break / pomodoro / late-night timer engine.
//
// Runs on the WORKER (window) thread via tick(). Mutates the plain (non-atomic)
// fields of `g` and sets a couple of atomics to ask the window loop to show or
// hide the break overlay.
#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <GLFW/glfw3.h>

namespace sg {

// A real break is starting — cancel any snooze state and arm the overlay.
// The overlay stays until the user dismisses it (or the break phase ends).
void begin_break_overlay() {
    g.snoozed.store(false, std::memory_order_relaxed);
    g.snooze_until = 0.0;
    g.overlay_is_late = false; // a real break overlay -> show its countdown
    std::string m = pick_random_message(g.cfg.work_msg);
    snprintf(g.active_overlay_msg, sizeof g.active_overlay_msg, "%s",
             m.c_str());
    g.show_overlay.store(true, std::memory_order_relaxed);
    sg_log("overlay: %s", g.active_overlay_msg);
}

// Explicitly start a real break right now (tray "Break now" / settings
// "Break now"). Mirrors on_phase_end's work-ended branch: counts as a completed
// work session into the daily stats, advances the pomodoro cycle, and enters
// the real break phase (full-length countdown, no auto-dismiss).
void start_real_break() {
    g.snoozed.store(false, std::memory_order_relaxed);
    g.snooze_until = 0.0;
    bool long_break = (++g.short_count % g.cfg.short_per_long) == 0;
    ++g.cfg.stats_work; // counts as a completed work session today
    enter_phase(long_break ? App::Phase::LongBreak : App::Phase::ShortBreak);
    if (g.cfg.use_fullscreen_overlay)
        begin_break_overlay();
    else {
        std::string body = pick_random_message(g.cfg.work_msg);
        request_notify("Seagrass", body.c_str());
    }
}

// Daily stats: reset when the calendar date changes.
static int today_key() {
    time_t t = time(nullptr);
    struct tm tt;
    localtime_r(&t, &tt);
    return (tt.tm_year + 1900) * 10000 + (tt.tm_mon + 1) * 100 + tt.tm_mday;
}
static void stats_roll_day(double now) {
    // day only changes ~once/day; skip the localtime_r() cost unless >=1s
    // have passed since our last check (avoid burning CPU in the visible hot
    // loop — localtime_r -> __tz_convert was ~16% self CPU when run every
    // frame)
    if (now - g.last_stats_roll < 1.0)
        return;
    g.last_stats_roll = now;
    int key = today_key();
    if (g.cfg.stats_day != key) {
        bool first_run = (g.cfg.stats_day == 0);
        g.cfg.stats_day = key;
        if (!first_run) { // a previous day was stored -> start fresh
            g.cfg.stats_work = 0;
            g.cfg.stats_short = 0;
            g.cfg.stats_long = 0;
        }
    }
}

void enter_phase(App::Phase p) {
    g.phase = p;
    if (p != App::Phase::Work) {
        g.snoozed.store(false, std::memory_order_relaxed); // break no longer snoozed
        g.snooze_until = 0.0;
    }
    g.remaining_s = (p == App::Phase::Work)         ? g.work_minutes() * 60.0
                    : (p == App::Phase::ShortBreak) ? g.short_break_s()
                                                    : g.long_break_s();
    // Guard: a zero-length phase would let tick()->on_phase_end() re-fire every
    // frame (busy-loop + notification spam). Clamp to a sane minimum.
    if (g.remaining_s < 1.0)
        g.remaining_s = 1.0;
}

void on_phase_end() {
    bool overlay = g.cfg.use_fullscreen_overlay;
    if (g.phase == App::Phase::Work) {
        bool long_break = (++g.short_count % g.cfg.short_per_long) == 0;
        enter_phase(long_break ? App::Phase::LongBreak
                               : App::Phase::ShortBreak);
        ++g.cfg.stats_work; // one work session completed
        std::string body = pick_random_message(g.cfg.work_msg);
        if (overlay)
            begin_break_overlay();
        else
            request_notify("Seagrass", body.c_str());
    } else {
        if (g.phase == App::Phase::ShortBreak) {
            ++g.cfg.stats_short;
            ++g.cfg.stats_short_total; // lifetime
        } else {
            ++g.cfg.stats_long;
            ++g.cfg.stats_long_total; // lifetime
        }
        enter_phase(App::Phase::Work);
        if (overlay)
            g.show_overlay.store(false, std::memory_order_relaxed); // dismiss
        else
            request_notify("Seagrass", "Break over. Back to work.");
    }
}

void tick(double dt) {
    double now = glfwGetTime();
    // Seed the late-warning timer on the very first tick (-1e9 sentinel) so a
    // late-night overlay does NOT pop up the instant the app launches (start in
    // tray silently); a warning only fires once we've been in late hours for a
    // full warn_interval. (On later ticks this is a no-op.)
    if (g.last_late_ping_at < 0.0)
        g.last_late_ping_at = now;
    stats_roll_day(now); // daily stats: reset on a new calendar day (throttled)
    bool breaks_allowed = g.cfg.breaks_enabled &&
                          (now >= g.pause_until || g.pause_until == 0.0);
    if (g.cfg.pomodoro_enabled && breaks_allowed) {
        g.remaining_s -= dt;
        // Defensive: never let a corrupt/NaN remaining_s idle forever (NaN <= 0
        // is false, so on_phase_end would never fire). Reset instead.
        if (g.remaining_s != g.remaining_s) // NaN check
            g.remaining_s = 0.001;
        if (g.remaining_s <= 0)
            on_phase_end();
    }
    if (g.cfg.late_night_warnings) {
        // Paused breaks also pause the late-night reminders: don't fire while
        // a pause is active, and recenter the interval so one doesn't pop up
        // the instant the pause ends.
        bool paused = (g.pause_until > 0.0 && now < g.pause_until);
        if (paused) {
            g.last_late_ping_at = now;
        } else {
            time_t t = time(nullptr);
            struct tm tt;
            localtime_r(&t, &tt);
            int hour = tt.tm_hour;
            int minute = tt.tm_min;
            // "late" starts at late_hour_start:late_hour_min and runs through
            // the small hours (the hour < 6 tail covers after-midnight).
            bool late =
                (hour > g.cfg.late_hour_start ||
                 (hour == g.cfg.late_hour_start &&
                  minute >= g.cfg.late_hour_min) ||
                 hour < 6);
            if (late &&
                now - g.last_late_ping_at >
                    std::max(g.cfg.warn_interval_min, 1) * 60.0) {
                g.last_late_ping_at = now;
                std::string lm = pick_random_message(g.cfg.late_msg);
                if (g.cfg.use_late_fullscreen) {
                    // show a fullscreen overlay with the late-night message
                    g.overlay_is_late = true; // suppress the break countdown
                    snprintf(g.active_overlay_msg, sizeof g.active_overlay_msg,
                             "%s", lm.c_str());
                    g.show_overlay.store(true, std::memory_order_relaxed);
                } else {
                    request_notify("Seagrass", lm.c_str());
                }
            } else if (!late) {
                g.last_late_ping_at = now;
            }
        }
    }
}

} // namespace sg
