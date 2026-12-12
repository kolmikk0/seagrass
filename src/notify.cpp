// seagrass — desktop notifications via GNOME libnotify.
#include "app.h"

#include <deque>
#include <mutex>
#include <vector>

#include <libnotify/notify.h>

namespace sg {

// libnotify/GLib is NOT safe to call from a different thread than the one that
// initialized it. So ALL notifications are queued by any thread and emitted
// ONLY on the main thread (which owns notify_init).
static std::mutex notify_q_mutex;
static std::deque<std::string> notify_q;
static bool notify_inited = false;

// Any thread may request a notification; it is merely queued until the main
// (GTK) thread drains it.
void request_notify(const char *title, const char *body) {
    sg_log("notify: %s", body);
    std::lock_guard<std::mutex> lk(notify_q_mutex);
    notify_q.emplace_back(title);
    notify_q.emplace_back(body);
}

// Main thread only: initialize the libnotify library (GTK-owned).
void notify_init_main() {
    notify_inited = (notify_init("Seagrass") != 0);
}

// Main thread only: drain the queue and show the notifications via libnotify.
void notify_drain_ui() {
    std::vector<std::string> items;
    {
        std::lock_guard<std::mutex> lk(notify_q_mutex);
        if (notify_q.empty())
            return;
        items.assign(notify_q.begin(), notify_q.end());
        notify_q.clear();
    }
    if (!notify_inited)
        return;
    for (size_t i = 0; i + 1 < items.size(); i += 2) {
        NotifyNotification *n = notify_notification_new(
            items[i].c_str(), items[i + 1].c_str(), nullptr);
        notify_notification_set_urgency(n, NOTIFY_URGENCY_CRITICAL);
        notify_notification_show(n, nullptr);
        g_object_unref(n);
    }
}

} // namespace sg
