// seagrass — ImGui user-interface panels.
//
// draw_settings() renders the settings window; draw_overlay() renders the
// fullscreen break overlay. Both are drawn by the WORKER thread's window loop.
#include "app.h"

#include <cmath>
#include <cstdio>

#include <imgui.h>

#include <GLFW/glfw3.h>

namespace sg {

// Slider + a small text input so users can type a custom value, not only slide.
// Returns true if either changed the value.
static bool SliderIntInput(const char *label, int *v, int min, int max) {
    std::string lab = label;
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    bool changed = ImGui::SliderInt(("##s" + lab).c_str(), v, min, max);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(52.0f);
    // text input mirrors the value; apply + clamp on enter / focus loss
    char buf[16];
    snprintf(buf, sizeof buf, "%d", *v);
    if (ImGui::InputText(("##t" + lab).c_str(), buf, sizeof buf,
                         ImGuiInputTextFlags_EnterReturnsTrue)) {
        int n = atoi(buf);
        if (n >= min && n <= max) {
            *v = n;
            changed = true;
        }
    }
    return changed;
}

void draw_settings() {
    // ImGui needs a plain bool; share it with the atomic the tray thread
    // writes.
    bool open = g.show_settings.load(std::memory_order_relaxed);
    // The settings panel fills the GLFW window and is resizable with it (the
    // window itself is user-resizeable on niri, so match its framebuffer).
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("Seagrass Settings", &open,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextDisabled("Today: %d work session%s \xc2\xb7 %d short \xc2\xb7 "
                        "%d long break%s",
                        g.cfg.stats_work, g.cfg.stats_work == 1 ? "" : "s",
                        g.cfg.stats_short, g.cfg.stats_long,
                        g.cfg.stats_long == 1 ? "" : "s");
    ImGui::Separator();
    ImGui::Checkbox("Breaks on/off", &g.cfg.breaks_enabled);
    ImGui::Checkbox("Work breaks", &g.cfg.pomodoro_enabled);
    ImGui::Checkbox("Late-night warnings", &g.cfg.late_night_warnings);
    ImGui::Checkbox("Don't open settings on startup",
                    &g.cfg.skip_settings_on_startup);
    ImGui::Checkbox("Close to tray", &g.cfg.minimize_to_tray);
    ImGui::Checkbox("Fullscreen break overlay", &g.cfg.use_fullscreen_overlay);
    ImGui::Checkbox("Fullscreen late hour warnings",
                    &g.cfg.use_late_fullscreen);
    ImGui::SliderFloat("Font size", &g.cfg.font_scale, 0.5f, 2.5f, "%.2fx");
    ImGui::Spacing();
    if (g.pause_until > 0.0 && glfwGetTime() < g.pause_until) {
        int mins_left = int((g.pause_until - glfwGetTime()) / 60) + 1;
        ImGui::Text("Breaks paused (%dm left).", mins_left);
        if (ImGui::Button("Unpause breaks")) {
            g.pause_until = 0.0;
            request_notify("Seagrass", "Breaks unpaused.");
        }
    } else {
        SliderIntInput("Pause hours", &g.cfg.pause_hours, 0, 12);
        SliderIntInput("Pause mins", &g.cfg.pause_minutes, 0, 59);
        SliderIntInput("Pause secs", &g.cfg.pause_seconds, 0, 59);
        double secs = pause_total_seconds();
        if (secs <= 0)
            ImGui::TextDisabled("(set a non-zero pause length)");
        if (secs > 0 && ImGui::Button("Pause breaks")) {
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
    }
    ImGui::Separator();
    ImGui::Spacing();
    SliderIntInput("Work (min)", &g.cfg.work_minutes, 1, 120);
    SliderIntInput("Short break (min)", &g.cfg.short_break_min, 0, 60);
    SliderIntInput("Short break (sec)", &g.cfg.short_break_sec, 0, 59);
    SliderIntInput("Long break (min)", &g.cfg.long_break_min, 0, 120);
    SliderIntInput("Long break (sec)", &g.cfg.long_break_sec, 0, 59);
    SliderIntInput("Short breaks per long", &g.cfg.short_per_long, 1, 12);
    SliderIntInput("Snooze (min)", &g.cfg.snooze_minutes, 1, 120);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    SliderIntInput("Late-hour start (24h)", &g.cfg.late_hour_start, 0, 23);
    SliderIntInput("Late-hour start (min)", &g.cfg.late_hour_min, 0, 59);
    SliderIntInput("Warn interval (min)", &g.cfg.warn_interval_min, 5, 60);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (ImGui::TreeNode("Fullscreen & messages")) {
        ImGui::ColorEdit3("Background", &g.cfg.overlay_r);
        ImGui::TextWrapped(
            "Separate each message with three blank lines ( \\n\\n\\n ) - a "
            "random one is shown each time.");
        ImGui::InputTextMultiline("Work messages", g.cfg.work_msg,
                                  sizeof g.cfg.work_msg,
                                  ImVec2(0, ImGui::GetTextLineHeight() * 5));
        ImGui::InputTextMultiline("Late-night messages", g.cfg.late_msg,
                                  sizeof g.cfg.late_msg,
                                  ImVec2(0, ImGui::GetTextLineHeight() * 5));
        ImGui::TreePop();
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (ImGui::Button("Break now"))
        start_real_break();
    if (ImGui::Button("Hide in tray"))
        open = false;
    ImGui::End();
    g.show_settings.store(open, std::memory_order_relaxed);
    if (!open)
        save_config(); // persist settings whenever the panel closes
}

void draw_overlay() {
    ImGuiIO &io = ImGui::GetIO();
    if (ImGui::IsKeyPressed(ImGuiKey_Space)) {
        g.show_overlay.store(false,
                             std::memory_order_relaxed); // space closes overlay
    }
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##ov", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoBackground);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    ImGui::SetCursorPos(ImVec2(60, io.DisplaySize.y * 0.40f));
    ImGui::TextWrapped("%s", g.active_overlay_msg);

    // Break countdown: driven by the running break-phase timer (real breaks
    // always enter ShortBreak/LongBreak, so the phase timer is authoritative).
    // Suppressed for a late-night warning overlay (no timer there).
    bool have_countdown = false;
    double secs_left = 0.0;
    if (!g.overlay_is_late &&
        (g.phase == App::Phase::ShortBreak || g.phase == App::Phase::LongBreak)) {
        have_countdown = true;
        secs_left = g.remaining_s;
    }
    if (secs_left < 0.0)
        secs_left = 0.0;

    ImGui::SetCursorPos(ImVec2(60, io.DisplaySize.y * 0.40f + 64));
    float old_scale = io.FontGlobalScale;
    if (have_countdown) {
        int total = (int)std::ceil(secs_left);
        char cd[32];
        if (total >= 3600)
            snprintf(cd, sizeof cd, "%d:%02d:%02d left", total / 3600,
                     (total % 3600) / 60, total % 60);
        else
            snprintf(cd, sizeof cd, "%d:%02d left", total / 60, total % 60);
        io.FontGlobalScale = old_scale * 1.6f; // bigger, more visible
        ImGui::Text("%s", cd);
    }
    io.FontGlobalScale = old_scale;
    ImGui::SetCursorPos(ImVec2(60, io.DisplaySize.y * 0.40f + 108));
    if (ImGui::Button("OK, done", ImVec2(160, 40)))
        g.show_overlay.store(false, std::memory_order_relaxed);
    ImGui::SameLine();
    if (ImGui::Button("Snooze", ImVec2(160, 40)) ||
        ImGui::IsKeyPressed(ImGuiKey_Z)) {
        // Snooze this break: dismiss now, come back after snooze_minutes of
        // work. Works for both a real timed break and a manual "Break now"
        // overlay — we drop back to Work with that much time left and flag it
        // (surfaces "Stop snooze" in the tray + how long it lasts).
        g.show_overlay.store(false, std::memory_order_relaxed);
        enter_phase(App::Phase::Work);
        g.remaining_s = g.cfg.snooze_minutes * 60.0;
        g.snooze_until = glfwGetTime() + g.cfg.snooze_minutes * 60.0;
        g.snoozed.store(true, std::memory_order_relaxed); // tray: stop-snooze
        char msg[64];
        snprintf(msg, sizeof msg, "Snoozed for %d min.", g.cfg.snooze_minutes);
        request_notify("Seagrass", msg);
    }
    ImGui::SetCursorPos(ImVec2(60, io.DisplaySize.y * 0.40f + 156));
    ImGui::TextDisabled("SPACE to dismiss \xc2\xb7 Z to snooze %d min",
                        g.cfg.snooze_minutes);
    ImGui::PopStyleColor();
    ImGui::End();
}

} // namespace sg
