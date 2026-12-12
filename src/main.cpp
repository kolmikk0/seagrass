// seagrass — minimal work-breaks / late-night-reminder tray app.
//
// Layout: the source is split into focused modules (see README / the files in
// src/), all coordinated through src/app.h and the shared `App g` state
// (state.cpp). This file is just the entry point: config -> single-instance
// guard -> spawn the window worker thread -> run the GTK tray loop on the main
// thread.
//
// ImGui (stock) for UI, zserge/tray (GTK) for the tray, libnotify for
// notifications. Runs on NixOS/Linux. See seagrass.h for the thread model.
#include "app.h"

#include <cstdio>
#include <csignal>
#include <thread>

#include <GLFW/glfw3.h>

using namespace sg;

int main() {
    // Persistent crash/exit logging FIRST (before threads spawn): installs the
    // fatal-signal + shutdown handlers and opens the XDG-data log file. Any
    // crash or kill writes a timestamped reason there, so when seagrass
    // vanishes under a system update / session teardown the log explains why.
    install_crash_logging();
    log_startup();
    load_config(); // load saved settings (XDG) before any thread reads cfg
    if (!single_instance_lock()) {
        fprintf(stderr,
                "seagrass is already running. Refusing to start a second "
                "instance.\n");
        return 0;
    }
    // SIGUSR1 -> request a live state dump (killall -USR1 seagrass). Handler is
    // async-signal-safe: it only sets a flag drained by the worker loop.
    signal(SIGUSR1, [](int) { g_dump_request = 1; });
    if (!glfwInit()) {
        fprintf(stderr, "glfw init failed\n");
        return 1;
    }
    // GLFW swallows backend errors by default. Capture them so compositor /
    // Wayland xdg-surface rejections are visible instead of silently ignored.
    glfwSetErrorCallback([](int code, const char *desc) {
        sg_log("[glfw-error] code=%d: %s", code, desc ? desc : "(null)");
    });

    // spawn the GLFW/ImGui window loop on a worker thread
    std::thread ui(run_window);

    // run the GTK tray + notify loop on the MAIN thread (GTK requires it)
    run_main_loop(); // returns when g.quit set (tray_loop exits)

    g.quit = true; // signal window thread to stop
    if (ui.joinable())
        ui.join();
    save_config(); // persist settings on clean exit
    log_clean_exit(); // final marker: a clean exit reached this line
    return 0;
}
