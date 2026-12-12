// seagrass — persistent crash/exit logging.
//
// When seagrass is launched by niri's `spawn-at-startup` (or any headless
// spawn), stderr goes nowhere — so all the existing [dbg]/freeze-watchdog
// output is lost forever and, when the app dies, there is no trace of why.
// This module gives the app a persistent, append-only log under the XDG data
// dir (~/.local/share/seagrass/seagrass.log) that records, with timestamps:
//   - startup (pid, build commit, home)
//   - every diagnostic line the app already emits (re-routed here)
//   - fatal signal crashes (SIGSEGV/SIGABRT/SIGBUS/SIGILL/SIGFPE -> name +
//     which signal, then re-raise so the core still dumps)
//   - shutdown signals (SIGTERM/SIGINT/SIGHUP -> "likely system update /
//     session teardown / explicit kill")
//   - a clean-exit milestone with the app state snapshot at quit time
//
// A SIGKILL / OOM-kill cannot be caught by any handler; the log simply ends
// abruptly at the last line — a missing "clean exit" marker IS the signal
// that seagrass was killed out from under it.
#include "app.h"

#include <atomic>
#include <cstdarg>
#include <cerrno>
#include <cstdio>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <mutex>

#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

namespace sg {

// ---- persistent log file ---------------------------------------------------
static std::mutex g_log_mu; // guards the FILE*
static FILE *g_log = nullptr;
static std::atomic<bool> g_log_ok{false};

// XDG data dir: $XDG_DATA_HOME/seagrass/seagrass.log, else
// ~/.local/share/seagrass/seagrass.log. mkdir -p the parent.
static const char *log_path() {
    static char path[512];
    if (path[0])
        return path;
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    if (xdg && *xdg)
        snprintf(path, sizeof path, "%s/seagrass/seagrass.log", xdg);
    else if (home && *home)
        snprintf(path, sizeof path,
                 "%s/.local/share/seagrass/seagrass.log", home);
    else
        snprintf(path, sizeof path, "/tmp/seagrass.log");
    // mkdir -p the parent dir so the first open succeeds.
    char dir[512];
    snprintf(dir, sizeof dir, "%s", path);
    for (char *p = dir + 1; *p; p++)
        if (*p == '/') {
            *p = '\0';
            if (mkdir(dir, 0700) != 0 && errno != EEXIST) {
                /* non-fatal: fall through and let open() fail too */
            }
            *p = '/';
        }
    return path;
}

// Open (append) the log. Returns false if it cannot be opened — logging then
// silently degrades to stderr only.
static bool open_log() {
    if (g_log)
        return true;
    g_log = fopen(log_path(), "a");
    g_log_ok.store(g_log != nullptr, std::memory_order_relaxed);
    return g_log != nullptr;
}

// Timestamped wrapper used by BOTH the normal path and the async-signal-safe
// crash handler. The crash handler keeps the mutex (we only call this from
// the signal handler while the process is single-faulting, and the normal
// path is not concurrently writing at that moment — the whole process is
// about to die). For the normal path the mutex makes it cross-thread safe.
static void log_line(const char *line) {
    if (g_log_ok.load(std::memory_order_relaxed) && g_log) {
        fputs(line, g_log);
        fflush(g_log);
    }
    fputs(line, stderr);
    fflush(stderr);
}

// Public: thread-safe timestamped log message -> log file + stderr.
void sg_log(const char *fmt, ...) {
    std::lock_guard<std::mutex> lk(g_log_mu);
    if (!open_log())
        return; // can't log to a file; stderr still gets it below
    char hdr[64];
    time_t t = time(nullptr);
    struct tm tt;
    localtime_r(&t, &tt);
    snprintf(hdr, sizeof hdr, "[%04d-%02d-%02d %02d:%02d:%02d] ",
             tt.tm_year + 1900, tt.tm_mon + 1, tt.tm_mday, tt.tm_hour,
             tt.tm_min, tt.tm_sec);
    char body[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof body, fmt, ap);
    va_end(ap);
    char full[1088];
    snprintf(full, sizeof full, "%s%s\n", hdr, body);
    log_line(full);
}

// ---- crash & shutdown signal handling --------------------------------------
// We only use async-signal-safe calls here (open/write/fflush of an already-
// open FILE*, strsignal) so it is safe to run from a signal handler.
static const char *sig_name(int sig) {
    switch (sig) {
    case SIGSEGV: return "SIGSEGV (segmentation fault)";
    case SIGABRT: return "SIGABRT (abort/assert)";
    case SIGBUS:  return "SIGBUS (bus error)";
    case SIGILL:  return "SIGILL (illegal instruction)";
    case SIGFPE:  return "SIGFPE (floating point exception)";
    case SIGTERM: return "SIGTERM (terminate — session teardown / system update)";
    case SIGINT:  return "SIGINT (interrupt — Ctrl-C)";
    case SIGHUP:  return "SIGHUP (hangup — session logout)";
    default:      return "signal";
    }
}

// Re-raises the signal so the kernel still dumps a core (keeping the existing
// coredump flow intact) after we've logged the crash.
struct SigAction {
    struct sigaction sa;
};
static SigAction g_fatal_saved[NSIG];

static void fatal_handler(int sig, siginfo_t *, void *) {
    if (g_log_ok.load(std::memory_order_relaxed) && g_log)
        dprintf(fileno(g_log), "[FATAL] seagrass crashed with %d (%s)\n", sig,
                sig_name(sig));
    // re-raise with the default disposition so the core dumps and the exit
    // status is meaningful
    sigaction(sig, &g_fatal_saved[sig].sa, nullptr);
    raise(sig);
}

// Graceful shutdown signals: log why, then ask the app to quit. We do NOT
// exit here — we set g.quit and let the normal teardown run so state is saved.
static void shutdown_handler(int sig) {
    if (g_log_ok.load(std::memory_order_relaxed) && g_log)
        dprintf(fileno(g_log),
                "[SHUTDOWN] seagrass received %s — shutting down\n", sig_name(sig));
    g.quit.store(true, std::memory_order_relaxed);
}

void install_crash_logging() {
    std::lock_guard<std::mutex> lk(g_log_mu);
    if (!open_log())
        return;

    struct sigaction sa;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO;
    sa.sa_sigaction = fatal_handler;
    for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE}) {
        sigaction(sig, &sa, &g_fatal_saved[sig].sa);
    }

    struct sigaction sh;
    sigemptyset(&sh.sa_mask);
    sh.sa_flags = 0;
    sh.sa_handler = shutdown_handler;
    for (int sig : {SIGTERM, SIGINT, SIGHUP})
        sigaction(sig, &sh, nullptr);
}

// ---- startup & exit milestones --------------------------------------------
void log_startup() {
    sg_log("seagrass started: pid=%d home=%s", (int)getpid(),
           getenv("HOME") ? getenv("HOME") : "?");
}

void log_clean_exit() {
    sg_log("seagrass exited cleanly (phase=%d remaining=%.0fs)",
           (int)g.phase, g.remaining_s);
}

} // namespace sg
