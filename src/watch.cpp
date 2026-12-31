// watch.cpp - missed backups: a target whose scheduled backup didn't run at all (a failed one is notified
// by the backup itself). Runs hourly from cron, outside the jobs' lock: it must also report a job that hangs
// and keeps the others waiting. It only reads the state; what it needs to keep (since when a target has its
// schedule, when it notified) is in its own small store, written only when that changes.
#include "unflash.h"
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

struct Seen {
    std::string sched;       // the schedule this entry is about
    int64_t since = 0;       // since when the target has it
    int64_t notified = 0;    // last notification about a missed backup; 0 = none missed
};

std::map<int, Seen> load_seen() {
    std::map<int, Seen> m;
    std::string body;
    if (!store_read("watch", body)) return m;
    for (auto& line : split(body, '\n')) {
        auto f = split(line, '\t');
        if (f.size() < 5 || f[0] != "target") continue;
        Seen s;
        s.sched = f[2]; s.since = strtoll(f[3].c_str(), nullptr, 10); s.notified = strtoll(f[4].c_str(), nullptr, 10);
        m[atoi(f[1].c_str())] = s;
    }
    return m;
}

std::string seen_body(const std::map<int, Seen>& m) {
    std::string b;
    for (auto& [id, s] : m)
        b += "target\t" + std::to_string(id) + "\t" + s.sched + "\t" + std::to_string(s.since) + "\t" + std::to_string(s.notified) + "\n";
    return b;
}

int64_t cfg_mtime() {
    struct stat sb;
    return stat(g_paths.cfg().c_str(), &sb) == 0 ? (int64_t)sb.st_mtime : 0;
}

// since when the target has its current schedule: as the watch recorded it, else the settings' date
// (the schedule changed after the watch last ran, or the watch never ran)
int64_t since_of(const Target& t, const std::map<int, Seen>& seen) {
    auto it = seen.find(t.id);
    return it != seen.end() && it->second.sched == t.backup.text() ? it->second.since : cfg_mtime();
}

std::string missed_text(const Target& t, const State& st, int64_t now, int64_t since) {
    if (!t.enabled || t.backup.kind == Schedule::OFF) return "";
    // backups due at the same time run one after another, slow uploads take a while: some slack first
    int64_t p = t.backup.period_s(), slack = p >= 86400 ? 3 * 3600 : p / 2;
    int64_t due = t.backup.last_due(now - slack);
    if (!due || due <= since) return "";
    auto it = st.targets.find(t.id);
    int64_t last = it == st.targets.end() ? 0 : it->second.last_try;
    if (last >= due) return "";
    std::string s = "The backup due " + fmt_time(due) + " didn't run (" +
                    (last ? "last one " + fmt_time(last) : "none yet") + ").";
    std::string busy;
    if (read_file(g_paths.run + "/busy", busy)) {
        auto f = split(trim(busy), '\t');
        if (f.size() == 3 && kill(atoi(f[0].c_str()), 0) == 0 && now - strtoll(f[2].c_str(), nullptr, 10) > 2 * 3600)
            s += " Unflash's job \"" + f[1] + "\" has been running since " + fmt_time(strtoll(f[2].c_str(), nullptr, 10)) + ".";
    }
    return s;
}

std::string tname(const Target& t) { return t.name.empty() ? target_where(t) : t.name; }

// Unflash's schedules in the live cron table; missing (update_cron didn't run or failed): loaded again
void check_cron() {
    std::string mine, live;
    if (!read_file(g_paths.data + "/unflash.cron", mine) || access(g_paths.update_cron.c_str(), R_OK) != 0) return;
    read_file(g_paths.crontab, live);
    auto missing = [&] {
        for (auto& l : split(mine, '\n'))
            if (!l.empty() && l[0] != '#' && live.find(l) == std::string::npos) return true;
        return false;
    };
    if (!missing()) return;
    log_warn("Unflash's schedules weren't active in cron: loading them again");
    std::string err;
    if (!write_cron(err)) log_error("Can't load the schedules into cron: " + err);
    live.clear();
    read_file(g_paths.crontab, live);
    if (missing()) {
        log_error("Unflash's schedules still aren't in " + g_paths.crontab + ": scheduled checks and backups won't run");
        if (g_cfg.notify_warnings)
            notify(WARNING, "schedules not active", "Unflash's schedules couldn't be loaded into cron: scheduled checks and backups won't run. See the log on the Unflash page.");
    }
}

} // namespace

std::string missed_backup(const Target& t, const State& st, int64_t now) {
    return missed_text(t, st, now, since_of(t, load_seen()));
}

int run_watch() {
    mkdirs(g_paths.run);
    int fd = open((g_paths.run + "/job.watch").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) != 0) return 3;   // the last one is still at it

    check_cron();

    State st;
    std::string note;
    load_state(st, note);   // read only: the jobs write it
    int64_t now = now_s();
    auto seen = load_seen();
    std::string before = seen_body(seen);
    std::map<int, Seen> next;
    for (auto& t : g_cfg.targets) {
        Seen s;
        auto it = seen.find(t.id);
        if (it != seen.end() && it->second.sched == t.backup.text()) s = it->second;
        else { s.sched = t.backup.text(); s.since = it == seen.end() ? cfg_mtime() : now; }
        std::string m = missed_text(t, st, now, s.since);
        if (m.empty()) {
            if (s.notified) log_info(tname(t) + ": scheduled backups run again");
            s.notified = 0;
        } else if (!s.notified || now - s.notified >= 86400) {
            if (!s.notified) log_warn(tname(t) + ": " + m);
            if (!g_cfg.notify_warnings ||
                notify(WARNING, "backup to " + tname(t) + " missed",
                       m + " Was the server off at that time? Otherwise see the log on the Unflash page."))
                s.notified = now;
        }
        next[t.id] = s;
    }
    std::string after = seen_body(next), err;
    if (after != before && !store_write("watch", after, err)) log_error("Can't save the watch's notes on the stick: " + err);
    return 0;
}
