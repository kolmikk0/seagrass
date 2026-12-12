// seagrass — GLFW/ImGui window loop (runs on the WORKER thread).
#include "app.h"

#include <chrono>
#include <cstdio>
#include <thread>

// glew first: GLFW is built with GLFW_INCLUDE_NONE, so GL headers come from
// glew.
#include <GL/glew.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#define TRAY_APPINDICATOR 1
#include "tray.h"

#include <GLFW/glfw3.h>

namespace sg {

// Settings-panel window size in pixels (created and restored to when the
// settings mode is shown; the fullscreen break overlay uses its own monitor
// size instead).
static const int SW = 640, SH = 720;

std::atomic<const char *> g_dbg_msg{nullptr}; // last debug line (tray thread)
static void dbg(const char *m) {
    g_dbg_msg.store(m);
    sg_log("[dbg] %s", m);
}

// GLFW/ImGui window loop — worker thread; the tray runs on the main thread.
//
// THE WINDOW IS PERSISTENT: created once at startup and kept alive until the
// app quits. Earlier versions destroyed the window when "hidden to tray" and
// re-created it to show — but destroying a GLFW window on Wayland while a key
// event for it is still queued in the compositor causes a use-after-free in
// GLFW (segfault in _glfwInputKey via _glfwPollEventsWayland). Keeping one
// window means no freed pointers, ever.
//
// "Hidden in tray" = glfwHideWindow; showing settings/overlay = glfwShowWindow
// + resize on view change. The ImGui context + GL context + renderer backend
// are initialized exactly once (no per-window teardown, so the font atlas and
// shaders stay valid — no black-text).
// One ImGui GLFW-window plus its own ImGui context/backends. Settings and the
// fullscreen break overlay are SEPARATE GLFW windows (the break one created
// fullscreen on a monitor), each rendering independently. Both are persistent:
// they are created once and only shown/hidden — never destroyed while running
// (destroying a Wayland window with a queued key event segfaults GLFW).
struct UiWin {
    GLFWwindow *glfw = nullptr;
    ImGuiContext *ctx = nullptr;
    bool shown = false; // currently shown (not trayed)?
};
static UiWin g_settings, g_break;

static void render_win(UiWin &u, bool is_break) {
    glfwMakeContextCurrent(u.glfw);
    ImGui::SetCurrentContext(u.ctx);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    ImGui::GetIO().FontGlobalScale = g.cfg.font_scale;
    if (is_break)
        draw_overlay();
    else
        draw_settings();
    ImGui::Render();
    int w = 0, h = 0;
    glfwGetFramebufferSize(u.glfw, &w, &h);
    glViewport(0, 0, w, h);
    float r = g.cfg.overlay_r, gg = g.cfg.overlay_g, b = g.cfg.overlay_b;
    if (!is_break) { r = 0.12f; gg = 0.12f; b = 0.13f; }
    glClearColor(r, gg, b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    g.phase_tag.store(3, std::memory_order_relaxed); // about to swap (vsync)
    glfwSwapBuffers(u.glfw);
}

void run_window() {
    glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE);
    glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);

    // ---- settings window: windowed, resizable ----
    g_settings.glfw = glfwCreateWindow(SW, SH, "Seagrass", nullptr, nullptr);
    if (!g_settings.glfw) {
        fprintf(stderr, "seagrass: settings window create failed\n");
        g.quit = true; tray_exit(); return;
    }
    // ---- break window: a SEPARATE window, sized to the full monitor ----
    // (windowed, NOT monitor-attached: glfwHideWindow on a Wayland fullscreen
    // monitor window fails to unmap it, but works fine on a windowed one.
    // At full monitor size it visually covers the whole screen as its own
    // window while still hiding/re-showing reliably.)
    GLFWmonitor *mon = glfwGetPrimaryMonitor();
    const GLFWvidmode *vm = mon ? glfwGetVideoMode(mon) : nullptr;
    int bw = vm ? vm->width : SW, bh = vm ? vm->height : SH;
    g_break.glfw = glfwCreateWindow(bw, bh, "Seagrass Break", nullptr, nullptr);
    if (!g_break.glfw) {
        fprintf(stderr, "seagrass: break window create failed\n");
        g.quit = true; tray_exit(); return;
    }

    // ---- one ImGui context + OpenGL3/GLFW backend per window ----
    auto init_ui = [](UiWin &u, GLFWwindow *w) {
        u.glfw = w;
        glfwMakeContextCurrent(w);
        if (glewInit() != GLEW_OK) return false;
        // NO vsync: glfwSwapBuffers on a Wayland window the compositor stops
        // presenting (e.g. the break window after a show/hide cycle) BLOCKS
        // forever on a frame callback, which froze the whole app (confirmed by
        // the watchdog: worker stuck in glfwSwapBuffers). Disable vsync so swap
        // never blocks; the render path bounds its own frame rate with a small
        // sleep instead.
        glfwSwapInterval(0);
        u.ctx = ImGui::CreateContext();
        ImGui::SetCurrentContext(u.ctx);
        ImGui::StyleColorsDark();
        ImGui_ImplGlfw_InitForOpenGL(w, true);
        ImGui_ImplOpenGL3_Init("#version 130");
        ImGui_ImplOpenGL3_CreateDeviceObjects();
        return true;
    };
    bool ok = init_ui(g_settings, g_settings.glfw) &&
              init_ui(g_break, g_break.glfw);
    if (!ok) { g.quit = true; tray_exit(); return; }
    dbg("windows created");

    // "Don't open settings on startup": honor the config — settings shown now
    // unless the user chose to start in the tray.
    g.show_settings.store(!g.cfg.skip_settings_on_startup,
                          std::memory_order_relaxed);
    g_settings.shown = g.show_settings.load(std::memory_order_relaxed);
    if (!g_settings.shown)
        glfwHideWindow(g_settings.glfw);
    glfwHideWindow(g_break.glfw); // break starts hidden in the tray

    double last = glfwGetTime();
    while (!g.quit.load()) {
        g.heartbeat.fetch_add(1, std::memory_order_relaxed); // worker alive
        g.phase_tag.store(1, std::memory_order_relaxed);     // about to poll
        glfwPollEvents();
        double now = glfwGetTime();
        g.phase_tag.store(2, std::memory_order_relaxed);     // in tick()
        tick(now - last);
        last = now;

        bool want_break = g.show_overlay.load(std::memory_order_relaxed);
        bool want_settings = g.show_settings.load(std::memory_order_relaxed);

        // X (close button) on a window: hide the app to tray (clear both
        // requests) unless minimize_to_tray is off, in which case quit.
        if (glfwWindowShouldClose(g_settings.glfw) ||
            glfwWindowShouldClose(g_break.glfw)) {
            glfwSetWindowShouldClose(g_settings.glfw, GLFW_FALSE);
            glfwSetWindowShouldClose(g_break.glfw, GLFW_FALSE);
            if (!g.cfg.minimize_to_tray) {
                g.quit = true;
            } else {
                g.show_settings.store(false, std::memory_order_relaxed);
                g.show_overlay.store(false, std::memory_order_relaxed);
            }
        }

        // show/hide each window to match its request flag.
        // (draw_settings clears show_settings when its panel is closed via the
        // ImGui X; draw_overlay clears show_overlay on SPACE dismissal.)
        if (want_settings != g_settings.shown) {
            want_settings ? glfwShowWindow(g_settings.glfw)
                          : glfwHideWindow(g_settings.glfw);
            g_settings.shown = want_settings;
        }
        if (want_break != g_break.shown) {
            want_break ? glfwShowWindow(g_break.glfw)
                       : glfwHideWindow(g_break.glfw);
            g_break.shown = want_break;
            if (want_break) glfwFocusWindow(g_break.glfw);
        }

        // SIGUSR1 live state dump (killall -USR1 seagrass) for troubleshooting.
        if (g_dump_request) {
            g_dump_request = 0;
            int sw = 0, sh = 0, bsw = 0, bsh = 0;
            glfwGetWindowSize(g_settings.glfw, &sw, &sh);
            glfwGetWindowSize(g_break.glfw, &bsw, &bsh);
            sg_log("[state-dump] settings:want=%d shown=%d win=%dx%d | break:"
                   "want=%d shown=%d win=%dx%d | paused_until=%.0f",
                   (int)want_settings, (int)g_settings.shown, sw, sh,
                   (int)want_break, (int)g_break.shown, bsw, bsh,
                   g.pause_until);
        }

        if (g_settings.shown || g_break.shown) {
            if (g_settings.shown) render_win(g_settings, false);
            if (g_break.shown)    render_win(g_break, true);
            // With vsync disabled above we bound the frame rate here so a
            // shown window doesn't busy-spin the CPU (idle when trayed stays
            // the 20ms sleep below). ~60fps max.
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        } else {
            // fully trayed: sleep so we wake ~20ms to notice new tray flags
            // (the atomics don't generate GLFW events)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    // ---- teardown (once, at quit) ----
    for (UiWin *u : { &g_settings, &g_break }) {
        if (u->glfw) {
            ImGui::SetCurrentContext(u->ctx);
            if (u->ctx) {
                ImGui_ImplOpenGL3_Shutdown();
                ImGui_ImplGlfw_Shutdown();
                ImGui::DestroyContext(u->ctx);
                u->ctx = nullptr;
            }
            glfwDestroyWindow(u->glfw);
            u->glfw = nullptr;
        }
    }
    glfwTerminate();
    g.quit = true;
    tray_exit(); // unblock the main-thread GTK/tray loop so main() can join
}

} // namespace sg
