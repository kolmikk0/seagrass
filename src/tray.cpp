// seagrass — the tray icon + menu (runs on the MAIN thread).
#include "app.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>

#include <unistd.h>

#define TRAY_APPINDICATOR 1
#include "tray.h"

#include <GLFW/glfw3.h>

namespace sg {

static struct tray tray_instance = {};
// index constants so we can update `checked` state reliably
enum {
    T_BREAK_NOW = 0,
    T_SETTINGS = 1,
    T_PAUSE = 3, // single toggle: "Pause breaks" / "Breaks paused: MM:SS"
    T_SNOOZE = 4, // "Stop snooze" (greyed out unless a break is snoozed)
    T_BREAKS = 5,
    T_LATE = 6,
    T_QUIT = 8
};

static struct tray_menu tray_menu[] = {
    {const_cast<char *>("Break now"), 0, 0,
     [](struct tray_menu *) { start_real_break(); }, nullptr, nullptr},
    {const_cast<char *>("Settings"), 0, 0,
     [](struct tray_menu *) { g.show_settings = true; }, nullptr, nullptr},
    {const_cast<char *>("-"), 0, 0, nullptr, nullptr, nullptr},
    {const_cast<char *>("Pause breaks"), 0, 0,
     [](struct tray_menu *m) {
         if (g.pause_until > 0.0 && glfwGetTime() < g.pause_until) {
             // currently paused -> unpause
             g.pause_until = 0.0;
             m->text = const_cast<char *>("Pause breaks");
             request_notify("Seagrass", "Breaks unpaused.");
         } else {
             double secs = pause_total_seconds();
             if (secs <= 0) {
                 m->disabled = 1;
                 if (tray_instance.menu)
                     tray_update(&tray_instance);
                 return;
             }
             g.pause_until = glfwGetTime() + secs;
             char msg[96];
             if (g.cfg.pause_seconds > 0)
                 snprintf(msg, sizeof msg, "Breaks paused for %dh %dm %ds.",
                          g.cfg.pause_hours, g.cfg.pause_minutes,
                          g.cfg.pause_seconds);
             else
                 snprintf(msg, sizeof msg, "Breaks paused for %dh %dm.",
                          g.cfg.pause_hours, g.cfg.pause_minutes);
             request_notify("Seagrass", msg);
         }
         if (tray_instance.menu)
             tray_update(&tray_instance);
     },
     nullptr, nullptr},
    {const_cast<char *>("Stop snooze"), 0, 1 /*greyed out unless snoozed*/,
     [](struct tray_menu *) {
         // cancel the snooze: go back to a full work stretch before the next
         // break
         g.snoozed.store(false, std::memory_order_relaxed);
         g.snooze_until = 0.0;
         g.remaining_s = g.work_minutes() * 60.0;
         request_notify("Seagrass", "Snooze stopped.");
     },
     nullptr, nullptr},
    {const_cast<char *>("Breaks: enabled"), 0, 0,
     [](struct tray_menu *m) {
         g.cfg.breaks_enabled = !g.cfg.breaks_enabled;
         m->text = const_cast<char *>(
             g.cfg.breaks_enabled ? "Breaks: enabled" : "Breaks: disabled");
         m->checked = g.cfg.breaks_enabled;
         if (tray_instance.menu)
             tray_update(&tray_instance);
     },
     nullptr, nullptr},
    {const_cast<char *>("Late-night: enabled"), 0, 0,
     [](struct tray_menu *m) {
         g.cfg.late_night_warnings = !g.cfg.late_night_warnings;
         m->text = const_cast<char *>(g.cfg.late_night_warnings
                                          ? "Late-night: enabled"
                                          : "Late-night: disabled");
         m->checked = g.cfg.late_night_warnings;
         if (tray_instance.menu)
             tray_update(&tray_instance);
     },
     nullptr, nullptr},
    {const_cast<char *>("-"), 0, 0, nullptr, nullptr, nullptr},
    {const_cast<char *>("Quit"), 0, 0,
     [](struct tray_menu *) {
         g.quit = true;
         tray_exit(); // unblock the main-thread GTK loop so main() can finish
     },
     nullptr, nullptr},
    {nullptr, 0, 0, nullptr, nullptr, nullptr},
};

// Resolve the tray icon next to the running executable, so the app works no
// matter what the current working directory is (the old code used a bare
// relative name, which only resolved when launched from the repo root).
//
// PNG first: the tray goes through GTK/appindicator, and the gdk-pixbuf
// loaders in a plain nix shell have no SVG support, so an .svg here renders as
// nothing at all. icon.png is the rasterised copy of icon.svg; the SVG stays as
// the editable source and is only tried as a fallback.
static const char *tray_icon_path() {
    static char path[512] = {0};
    static const char *candidates[] = {"icon.png", "icon.svg"};
    if (path[0])
        return path;
    char exe[480]; // smaller than `path` so exe + "/icon.png" always fits
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
        exe[n] = 0;
        char *slash = strrchr(exe, '/');
        if (slash) {
            *slash = 0;
            for (size_t i = 0; i < sizeof candidates / sizeof candidates[0];
                 i++) {
                snprintf(path, sizeof path, "%s/%s", exe, candidates[i]);
                if (access(path, R_OK) == 0)
                    return path;
            }
        }
    }
    snprintf(path, sizeof path, "%s", candidates[0]);
    return path;
}

void run_main_loop() {
    notify_init_main(); // GTK libnotify, main thread

    tray_menu[T_BREAKS].text = const_cast<char *>(
        g.cfg.breaks_enabled ? "Breaks: enabled" : "Breaks: disabled");
    tray_menu[T_BREAKS].checked = g.cfg.breaks_enabled;
    tray_menu[T_LATE].text =
        const_cast<char *>(g.cfg.late_night_warnings ? "Late-night: enabled"
                                                     : "Late-night: disabled");
    tray_menu[T_LATE].checked = g.cfg.late_night_warnings;
    tray_instance.icon = const_cast<char *>(tray_icon_path());
    tray_instance.menu = tray_menu;
    char pause_label[48] = "Pause breaks"; // last label shown (throttle updates)
    uint64_t last_heartbeat = 0;
    double last_stall_report = 0.0;
    if (tray_init(&tray_instance) == 0) {
        while (!g.quit.load()) {
            // Watchdog: if the worker (window/GLFW) thread stops advancing its
            // heartbeat, a freeze has happened. Report where it was stuck.
            uint64_t hb = g.heartbeat.load(std::memory_order_relaxed);
            double tnow = glfwGetTime();
            if (hb == last_heartbeat && tnow - last_stall_report > 5.0) {
                last_stall_report = tnow;
                static const char *phases[] = {"?", "glfwPollEvents", "tick",
                                               "glfwSwapBuffers"};
                int pt = g.phase_tag.load(std::memory_order_relaxed);
                const char *phase = (pt >= 0 && pt < 4) ? phases[pt] : "?";
                sg_log("[freeze-watchdog] worker thread stuck in: %s "
                       "(phase_tag=%d, heartbeat=%llu)",
                       phase, pt, (unsigned long long)hb);
            }
            last_heartbeat = hb;
            // "Stop snooze" tray item: always visible, greyed out unless a
            // break is snoozed; when snoozed its label shows the minutes
            // remaining.
            bool sz = g.snoozed.load(std::memory_order_relaxed);
            int dis = sz ? 0 : 1;
            char slog[32];
            int mins = 0;
            if (sz && g.snooze_until > 0.0) {
                mins = (int)std::ceil((g.snooze_until - glfwGetTime()) / 60.0);
                if (mins < 1) mins = 1;
                snprintf(slog, sizeof slog, "Stop snooze (%d min)", mins);
            } else {
                snprintf(slog, sizeof slog, "Stop snooze");
            }
            if (dis != tray_menu[T_SNOOZE].disabled ||
                strcmp(slog, tray_menu[T_SNOOZE].text) != 0) {
                static char snooze_label[32];
                strcpy(snooze_label, slog);
                tray_menu[T_SNOOZE].text = snooze_label;
                tray_menu[T_SNOOZE].disabled = dis;
                if (tray_instance.menu)
                    tray_update(&tray_instance);
            }
            notify_drain_ui(); // send queued notifications on the GTK thread
            // single toggle button: live label ("Pause breaks" vs
            // "Breaks paused: MM:SS" with remaining time). Rebuild/compare so
            // tray_update only fires when the label actually changes (~1/s).
            char next[48];
            double until = g.pause_until;
            double now_g = glfwGetTime();
            bool paused = (until > 0.0 && now_g < until);
            if (!paused) {
                snprintf(next, sizeof next, "Pause breaks");
            } else {
                // show only whole minutes remaining: label changes once/min,
                // which drastically cuts tray redraws vs a per-second countdown
                int min = (int)std::ceil((until - now_g) / 60.0);
                if (min >= 60)
                    snprintf(next, sizeof next, "Breaks paused: %d:%02d",
                             min / 60, min % 60);
                else
                    snprintf(next, sizeof next, "Breaks paused: %d min", min);
            }
            if (strcmp(next, pause_label) != 0) {
                strcpy(pause_label, next);
                tray_menu[T_PAUSE].text = pause_label;
                if (tray_instance.menu)
                    tray_update(&tray_instance);
            }
            if (tray_loop(0) != 0)
                break; // non-blocking GTK iteration
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    if (tray_instance.menu)
        tray_exit();
}

} // namespace sg
