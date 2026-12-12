// seagrass — config persistence (XDG: ~/.config/seagrass/config).
#include "app.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace sg {

// Escape/unescape newlines for the line-based config format: \n in the pool is
// stored as the two chars backslash-n so it stays on one line.
static std::string esc_nl(const char *s) {
    std::string out;
    for (const char *p = s; *p; ++p) {
        if (*p == '\n')
            out += "\\n";
        else
            out += *p;
    }
    return out;
}
static void unesc_nl(const char *s, char *out, size_t outsz) {
    size_t o = 0;
    for (const char *p = s; *p && o + 1 < outsz; ++p) {
        if (*p == '\\' && p[1] == 'n') {
            out[o++] = '\n';
            ++p;
        } else
            out[o++] = *p;
    }
    out[o] = 0;
}

static char config_path[512] = {0};
void config_path_init() {
    if (config_path[0])
        return;
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg)
        snprintf(config_path, sizeof config_path, "%s/seagrass/config", xdg);
    else
        snprintf(config_path, sizeof config_path, "%s/.config/seagrass/config",
                 getenv("HOME"));
}

void load_config() {
    config_path_init();
    FILE *f = fopen(config_path, "r");
    if (!f)
        return; // no saved config -> defaults
    char k[64], v[1024];
    while (fscanf(f, " %63[^= \t] = %1023[^\n]", k, v) == 2) {
        bool b = (v[0] == 't' || v[0] == '1' || v[0] == 'y');
        int n = atoi(v);
        if (!strcmp(k, "pomodoro"))
            g.cfg.pomodoro_enabled = b;
        else if (!strcmp(k, "breaks"))
            g.cfg.breaks_enabled = b;
        else if (!strcmp(k, "late"))
            g.cfg.late_night_warnings = b;
        else if (!strcmp(k, "overlay"))
            g.cfg.use_fullscreen_overlay = b;
        else if (!strcmp(k, "latefull"))
            g.cfg.use_late_fullscreen = b;
        else if (!strcmp(k, "openstart")) // legacy: 0 = don't open on startup
            g.cfg.skip_settings_on_startup = !b;
        else if (!strcmp(k, "skipstart")) // new: 1 = don't open on startup
            g.cfg.skip_settings_on_startup = b;
        else if (!strcmp(k, "tray"))
            g.cfg.minimize_to_tray = b;
        else if (!strcmp(k, "work"))
            g.cfg.work_minutes = n;
        else if (!strcmp(k, "short"))
            g.cfg.short_break_min = n;
        else if (!strcmp(k, "shortsec"))
            g.cfg.short_break_sec = n;
        else if (!strcmp(k, "long"))
            g.cfg.long_break_min = n;
        else if (!strcmp(k, "longsec"))
            g.cfg.long_break_sec = n;
        else if (!strcmp(k, "perlong"))
            g.cfg.short_per_long = n;
        else if (!strcmp(k, "hour"))
            g.cfg.late_hour_start = n;
        else if (!strcmp(k, "lmin"))
            g.cfg.late_hour_min = n;
        else if (!strcmp(k, "warn"))
            g.cfg.warn_interval_min = n;
        else if (!strcmp(k, "ph"))
            g.cfg.pause_hours = n;
        else if (!strcmp(k, "pm"))
            g.cfg.pause_minutes = n;
        else if (!strcmp(k, "ps"))
            g.cfg.pause_seconds = n;
        else if (!strcmp(k, "snz"))
            g.cfg.snooze_minutes = n;
        else if (!strcmp(k, "sw"))
            g.cfg.stats_work = n;
        else if (!strcmp(k, "ss"))
            g.cfg.stats_short = n;
        else if (!strcmp(k, "sl"))
            g.cfg.stats_long = n;
        else if (!strcmp(k, "sd"))
            g.cfg.stats_day = n;
        else if (!strcmp(k, "short_total"))
            g.cfg.stats_short_total = n;
        else if (!strcmp(k, "long_total"))
            g.cfg.stats_long_total = n;
        else if (!strcmp(k, "r"))
            g.cfg.overlay_r = (float)atof(v);
        else if (!strcmp(k, "g"))
            g.cfg.overlay_g = (float)atof(v);
        else if (!strcmp(k, "b"))
            g.cfg.overlay_b = (float)atof(v);
        else if (!strcmp(k, "font"))
            g.cfg.font_scale = (float)atof(v);
        else if (!strcmp(k, "wmsg"))
            unesc_nl(v, g.cfg.work_msg, sizeof g.cfg.work_msg);
        else if (!strcmp(k, "lmsg"))
            unesc_nl(v, g.cfg.late_msg, sizeof g.cfg.late_msg);
    }
    fclose(f);
}

void save_config() {
    config_path_init();
    // ensure the parent config dir exists (single level, ignore if already
    // there)
    char dir[512];
    snprintf(dir, sizeof dir, "%s", config_path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        mkdir(dir, 0700); // EEXIST is fine
    }
    FILE *f = fopen(config_path, "w");
    if (!f)
        return;
    fprintf(f,
            "pomodoro=%d\nbreaks=%d\nlate=%d\noverlay=%d\nlatefull=%"
            "d\nskipstart=%d\ntray=%d\n",
            g.cfg.pomodoro_enabled, g.cfg.breaks_enabled,
            g.cfg.late_night_warnings, g.cfg.use_fullscreen_overlay,
            g.cfg.use_late_fullscreen, g.cfg.skip_settings_on_startup,
            g.cfg.minimize_to_tray);
    fprintf(f,
            "work=%d\nshort=%d\nshortsec=%d\nlong=%d\nlongsec=%d\nperlong=%"
            "d\nhour=%d\nlmin=%d\nwarn=%d\nph=%"
            "d\npm=%d\nps=%d\nsnz=%d\n",
            g.cfg.work_minutes, g.cfg.short_break_min, g.cfg.short_break_sec,
            g.cfg.long_break_min, g.cfg.long_break_sec, g.cfg.short_per_long,
            g.cfg.late_hour_start, g.cfg.late_hour_min, g.cfg.warn_interval_min,
            g.cfg.pause_hours, g.cfg.pause_minutes, g.cfg.pause_seconds,
            g.cfg.snooze_minutes);
    fprintf(f, "r=%g\ng=%g\nb=%g\nfont=%g\n", g.cfg.overlay_r, g.cfg.overlay_g,
            g.cfg.overlay_b, g.cfg.font_scale);
    std::string wm = esc_nl(g.cfg.work_msg);
    std::string lm = esc_nl(g.cfg.late_msg);
    fprintf(f, "wmsg=%s\nlmsg=%s\n", wm.c_str(), lm.c_str());
    fprintf(f, "sw=%d\nss=%d\nsl=%d\nsd=%d\nshort_total=%d\nlong_total=%d\n",
            g.cfg.stats_work, g.cfg.stats_short, g.cfg.stats_long,
            g.cfg.stats_day, g.cfg.stats_short_total, g.cfg.stats_long_total);
    fclose(f);
}

// Single-instance guard: take a non-blocking exclusive flock on a lock file in
// the config dir. If another seagrass already holds it, we're a duplicate and
// this returns false so main() exits without spawning a second tray/UI.
bool single_instance_lock() {
    config_path_init();
    static char lock_path[512];
    snprintf(lock_path, sizeof lock_path, "%s", config_path);
    char *slash = strrchr(lock_path, '/');
    if (!slash)
        return false;
    strcpy(slash + 1, "lock"); // .../seagrass/config -> .../seagrass/lock

    int fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0)
        return false; // can't open lock (read-only fs etc.) -> don't block
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return false;
    }
    // Hold fd open for the whole process lifetime — that IS the lock.
    (void)fd;
    return true;
}

} // namespace sg
