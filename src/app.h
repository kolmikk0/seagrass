// seagrass — shared internal interface.
//
// Breaks the compile-time coupling between the modules that make up the app:
// every module's public functions are declared here, and the shared, mutable
// application state (`g`, `g_dump_request`) lives in one place (state.cpp) so
// anything can read/write it with the same access rules.
//
// Threading model (unchanged): the GLFW/ImGui window loop runs on a WORKER
// thread; the GTK tray + libnotify live on the MAIN thread (GTK is not
// thread-safe). Cross-thread communication is only via the atomics in `App`.

#pragma once

#include <csignal>
#include <string>

#include "seagrass.h"

namespace sg {

// The single, process-wide application state (defined in state.cpp). All
// modules share it; atomics carry the cross-thread fields.
extern App g;

// Set by the SIGUSR1 handler (main thread / signal context), drained by the
// window loop to print a live state dump. volatile + sig_atomic_t so the
// handler can write it async-signal-safe.
extern volatile sig_atomic_t g_dump_request;

// ---- state.cpp : shared globals + pure helpers ----
double pause_total_seconds();                  // cfg pause h/m/s -> seconds
std::string pick_random_message(const char *pool); // random entry from a pool

// ---- logging.cpp : persistent crash/exit diagnostics ----
// sg_log: thread-safe, timestamped append to the XDG-data log + stderr.
void sg_log(const char *fmt, ...)
#ifdef __GNUC__
    __attribute__((format(printf, 1, 2)))
#endif
    ;
void install_crash_logging(); // install fatal-crash + shutdown signal handlers
void log_startup();           // "started: pid=..., home=..."
void log_clean_exit();        // "exited cleanly (phase=..., remaining=...)"

// ---- notify.cpp : desktop notifications (queued, drained on main thread) ----
void request_notify(const char *title, const char *body); // any thread, safe
void notify_init_main(); // main thread: init libnotify (returns nothing)
void notify_drain_ui();  // main thread only: show queued notifications

// ---- config.cpp : XDG config persistence ----
void config_path_init();
void load_config();
void save_config();
bool single_instance_lock(); // false if another instance already runs

// ---- timer.cpp : the break/pomodoro/late-night engine ----
void begin_break_overlay(); // show the (pre-set) break overlay, no auto-dismiss
void start_real_break(); // tray/settings "Break now": a real counted break
void enter_phase(App::Phase p);
void on_phase_end();
void tick(double dt);

// ---- ui.cpp : ImGui panels (settings + fullscreen break overlay) ----
void draw_settings();
void draw_overlay();

// ---- tray.cpp : tray icon/menu (main thread) ----
void run_main_loop();

// ---- window.cpp : GLFW/ImGui window loop (worker thread) ----
void run_window();

} // namespace sg
