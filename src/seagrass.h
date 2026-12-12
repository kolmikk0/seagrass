// seagrass — minimal work-breaks / late-night-reminder tray app.
// C++ + ImGui + GLFW (OpenGL3) + zserge/tray (GTK).
//
// Threading: the GLFW/ImGui window lives on worker thread; the GTK tray +
// libnotify live on the MAIN thread (GTK is not thread-safe). They communicate
// only through atomics in `App`.

#pragma once

#include <atomic>

namespace sg {

// ---- Settings (all toggled from the GUI settings panel / tray) ----
struct Settings {
    bool pomodoro_enabled = true;
    bool breaks_enabled = true; // master breaks on/off
    bool late_night_warnings = true;
    bool use_fullscreen_overlay =
        true; // true -> fullscreen overlay (matches saved config)
    bool use_late_fullscreen =
        false; // late-night warnings: fullscreen vs notify
    bool skip_settings_on_startup = false; // checked = don't open settings on
                                           // launch (matches label/comments)
    bool minimize_to_tray =
        true; // close button hides to tray instead of quitting

    int work_minutes = 20;
    int short_break_min = 0; // short break: 0 min 20 sec
    int short_break_sec = 20;
    int long_break_min = 5;
    int long_break_sec = 0;
    int short_per_long = 3; // every N short breaks, take a long break

    int late_hour_start = 23;   // 23:00 -> warn about stopping
    int late_hour_min = 30;     // 23:30 late-hour start (minutes)
    int warn_interval_min = 10; // warn every 10 min late at night

    int pause_hours = 2;   // pause-breaks duration: hours
    int pause_minutes = 0; // pause-breaks duration: minutes
    int pause_seconds = 0; // pause-breaks duration: seconds

    int snooze_minutes = 20; // "Snooze" defers the next break by this much

    // UI appearance
    float font_scale = 1.0f; // global UI font size multiplier
    float overlay_r = 0.0f, overlay_g = 0.164706f, overlay_b = 0.164706f;
    // message pools, separated by three newlines ( \n\n\n ) — a random entry is
    // picked each time. Work vs late-night have their own pools.
    char work_msg[512] =
        "Time to take a break.\n\n\nStand up and stretch — your shoulders "
        "will thank you.\n\n\nLook away from the screen and let your eyes "
        "soften.\n\n\nHave some water — you've been at this a while.\n\n\nTake "
        "a breath of fresh air.";
    char late_msg[512] =
        "It's getting late — worth winding down.\n\n\nSleep will feel better "
        "than one more hour here.\n\n\nWhatever is left can wait until "
        "morning.\n\n\nRest now; tomorrow-you will be glad you did.";

    // Daily statistics (persisted with config, reset each calendar day).
    int stats_work = 0;  // work sessions completed today
    int stats_short = 0; // short breaks taken today
    int stats_long = 0;  // long breaks taken today
    int stats_day = 0;   // day key (yyyymmdd) these counts belong to

    // Lifetime totals (persisted, never reset) — short and long breaks done
    // since the app was first used.
    int stats_short_total = 0;
    int stats_long_total = 0;
};

// ---- App state shared between threads ----
struct App {
    Settings cfg;

    std::atomic<bool> quit{false};
    std::atomic<bool> show_settings{false};
    std::atomic<bool> show_overlay{false}; // force break overlay on demand
    double pause_until = 0.0; // tray "Pause 1h": early 1970/0 = not paused
    char active_overlay_msg[512] =
        "Take a break."; // message currently shown on the overlay
    bool overlay_is_late = false; // true if the shown overlay is a late-night
                                  // warning (suppresses the break countdown)

    // Timer engine state (main thread only)
    enum class Phase { Work, ShortBreak, LongBreak };
    Phase phase = Phase::Work;
    int short_count = 0; // completed short breaks this cycle
    double remaining_s = work_minutes() * 60.0;

    // Set while a break is snoozed (tray shows a "Stop snooze" item then).
    std::atomic<bool> snoozed{false};
    double snooze_until = 0.0; // wall time (glfw) when the snoozed work ends

    // late-night: when the last "reconsider" ping fired
    double last_late_ping_at = -1e9;

    // stats: last time we checked for a calendar-day rollover (avoid calling
    // localtime_r() every frame)
    double last_stats_roll = 0.0;

    double work_minutes() const { return double(cfg.work_minutes); }
    double short_break_s() const {
        return double(cfg.short_break_min * 60 + cfg.short_break_sec);
    }
    double long_break_s() const {
        return double(cfg.long_break_min * 60 + cfg.long_break_sec);
    }

    // Worker-thread watchdog: the window loop stamps its heartbeat and the
    // phase of code it is in just before each call that could block
    // (glfwPollEvents, glfwSwapBuffers, rendering). The main/tray thread checks
    // the heartbeat; if it goes stale the apparent freeze is reported with the
    // last phase, so we can see exactly where the worker is stuck without
    // needing a debugger.
    std::atomic<uint64_t> heartbeat{0};
    std::atomic<int> phase_tag{0}; // which code section the worker is in
};

} // namespace sg
