// unflash COMMAND - run by cron, the .plg, Unraid events and the settings page
#include "unflash.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>
#include <signal.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

static const char* BIN = "/usr/local/sbin/unflash";

static void usage() {
    fputs("usage: unflash check --quick|--full [--boot] | backup --target N | verify --target N |\n"
          "               accept PATH | restore PATH --from backup|official | unpin --target N |\n"
          "               status | page-info [--config FILE] | save-config < SETTINGS | cron |\n"
          "               boot | persist-log | test-target --target N < SETTINGS | new-password |\n"
          "               download NAME --target N | watch | backup --all | --version\n"
          "       options: --cron (quiet, waits for a running job), --page (started by the page)\n", stderr);
}

// ---- the log on the stick: its tail, without debug lines, once a day and at shutdown -------------
void persist_log() {
    std::string all;
    if (!read_file(g_paths.log, all)) return;
    std::string keep;
    for (auto& line : split(all, '\n'))
        if (!line.empty() && line.find(" DEBUG ") == std::string::npos) keep += line + "\n";
    if (keep.size() > (200u << 10)) {
        size_t from = keep.find('\n', keep.size() - (200u << 10));
        keep = keep.substr(from + 1);
    }
    std::string mark = g_paths.run + "/log.persisted", last;
    std::string sum = sha256_hex(keep);
    if (read_file(mark, last) && trim(last) == sum) return;
    std::string err;
    if (store_write("log", keep, err)) write_plain(mark, sum + "\n");
    else fprintf(stderr, "unflash: can't save the log on the stick: %s\n", err.c_str());
}

void restore_log() {
    struct stat st;
    if (stat(g_paths.log.c_str(), &st) == 0 && st.st_size > 0) return;
    std::string body;
    if (store_read("log", body)) write_plain(g_paths.log, body);
}

// ---- cron -------------------------------------------------------------------------------------------------
bool write_cron(std::string& err) {
    std::string c = "# Unflash schedules - written by Unflash from its settings\n";
    auto line = [&](const Schedule& s, const std::string& args) {
        if (s.kind != Schedule::OFF) c += s.cron() + " " + BIN + " " + args + " --cron &> /dev/null\n";
    };
    line(g_cfg.quick, "check --quick");
    line(g_cfg.full, "check --full");
    c += "47 * * * * " + std::string(BIN) + " watch --cron &> /dev/null\n";   // missed backups, the schedules themselves
    for (auto& t : g_cfg.targets) {
        if (!t.enabled) continue;
        line(t.backup, "backup --target " + std::to_string(t.id));
        line(t.verify, "verify --target " + std::to_string(t.id));
    }
    std::string path = g_paths.data + "/unflash.cron", cur;
    if (!(read_file(path, cur) && cur == c)) {
        if (!mkdirs(g_paths.data) || !write_verified(path, c, err)) return false;
    }
    // through bash: Unraid's update_cron starts with "#/bin/bash" (no "!"), the kernel won't run it directly
    if (access(g_paths.update_cron.c_str(), R_OK) == 0) {
        std::string out;
        int rc = run_cmd({"/bin/bash", g_paths.update_cron}, &out, 30);
        if (rc != 0) { err = "update_cron failed (" + std::to_string(rc) + "): " + trim(out); return false; }
    }
    return true;
}

// ---- status for the page -----------------------------------------------------------------------------------
static std::string jnum(double v) { char b[32]; snprintf(b, sizeof b, "%.2f", v); return b; }

std::string status_json() {
    State st;
    std::string note;
    bool have_state = load_state(st, note);
    StoreInfo si;
    Snapshot snap;
    bool have_snap = load_snapshot(snap, &si);
    std::string j = "{\"version\":" + json_str(UNFLASH_VERSION) + ",\"now\":" + std::to_string(now_s());

    std::string busy, prog;
    if (read_file(g_paths.run + "/busy", busy)) {
        auto f = split(trim(busy), '\t');
        if (f.size() == 3 && kill(atoi(f[0].c_str()), 0) == 0) {
            j += ",\"busy\":{\"pid\":" + f[0] + ",\"what\":" + json_str(f[1]) + ",\"started\":" + f[2];
            if (read_file(g_paths.run + "/progress", prog)) {
                auto p = split(trim(prog), '\t');
                if (p.size() == 2) j += ",\"done\":" + p[0] + ",\"total\":" + p[1];
            }
            j += "}";
        }
    }
    std::string lr;
    if (read_file(g_paths.run + "/last_restore", lr)) {
        auto f = split(trim(lr), '\t');
        if (f.size() >= 3) j += ",\"last_restore\":{\"time\":" + std::to_string(strtoll(f[0].c_str(), nullptr, 10)) + ",\"ok\":" + (f[1] == "1" ? "true" : "false") + ",\"text\":" + json_str(f[2]) + "}";
    }
    j += std::string(",\"safe\":") + (g_cfg.safe ? "true" : "false") + ",\"safe_reason\":" + json_str(g_cfg.safe_reason);
    bool damage = has_damage_alarm(st), warn = false;
    for (auto& [k, a] : st.alarms) if (a.warning) warn = true;
    // the stick's health is the stick's: a failed backup shows at its target (and is notified)
    std::string health = damage ? "alarm" : !st.last_full ? "unknown" : warn ? "warning" : "ok";
    j += ",\"health\":" + json_str(health) + ",\"state_note\":" + json_str(note) + ",\"state_ok\":" + (have_state || note.empty() ? "true" : "false");

    bool any_backup = false;
    for (auto& t : g_cfg.targets)
        for (auto& v : st.targets[t.id].versions) if (v.status == Version::OK) any_backup = true;
    j += ",\"alarms\":[";
    bool first = true;
    for (auto& [k, a] : st.alarms) {
        bool file = a.kind == "corrupt" || a.kind == "bz" || a.kind == "plg" || a.kind == "unreadable" || a.kind == "missing";
        bool bz = a.path.find('/') == std::string::npos && starts_with(a.path, "bz");
        j += std::string(first ? "" : ",") + "{\"key\":" + json_str(a.key) + ",\"kind\":" + json_str(a.kind) + ",\"path\":" + json_str(a.path) +
             ",\"text\":" + json_str(a.text) + ",\"first\":" + std::to_string(a.first) + ",\"warning\":" + (a.warning ? "true" : "false") +
             ",\"from_backup\":" + (file && any_backup && a.path != "config/*.key" ? "true" : "false") +
             ",\"from_official\":" + (file && bz ? "true" : "false") +
             ",\"accept\":" + (a.kind == "corrupt" || a.kind == "bz" || a.kind == "plg" ? "true" : "false") + "}";
        first = false;
    }
    j += "]";
    std::string lq;
    int64_t last_quick = st.last_quick;
    j += ",\"quick\":";
    if (read_file(g_paths.run + "/last_quick", lq)) {
        auto f = split(trim(lq), '\t');
        if (f.size() == 4) {
            last_quick = atoll(f[0].c_str());
            j += "{\"changed\":" + f[1] + ",\"added\":" + f[2] + ",\"removed\":" + f[3] + "}";
        } else j += "null";
    } else j += "null";
    j += ",\"last_quick\":" + std::to_string(last_quick) + ",\"last_full\":" + std::to_string(st.last_full) +
         ",\"last_full_ok\":" + std::to_string(st.last_full_ok) + ",\"last_full_result\":" + json_str(st.last_full_result) +
         ",\"files\":" + std::to_string(st.files) + ",\"bytes\":" + std::to_string(st.bytes);
    j += ",\"speeds\":[";
    for (size_t i = 0; i < st.speeds.size(); i++)
        j += std::string(i ? "," : "") + "[" + std::to_string(st.speeds[i].first) + "," + jnum(st.speeds[i].second) + "]";
    j += "]";
    j += ",\"snapshot\":{\"present\":" + std::string(have_snap ? "true" : "false") + ",\"files\":" + std::to_string(snap.size()) +
         ",\"gen\":" + std::to_string(si.gen) + ",\"copies\":" + std::to_string(si.valid) + ",\"note\":" + json_str(si.note) + "}";
    struct statvfs vfs;
    if (statvfs(g_paths.boot.c_str(), &vfs) == 0)
        j += ",\"stick\":{\"size\":" + std::to_string((uint64_t)vfs.f_blocks * vfs.f_frsize) + ",\"free\":" + std::to_string((uint64_t)vfs.f_bavail * vfs.f_frsize) + "}";
    j += ",\"targets\":[";
    first = true;
    for (auto& t : g_cfg.targets) {
        std::string why;
        bool avail = target_available(t, why);
        auto& ts = st.targets[t.id];
        j += std::string(first ? "" : ",") + "{\"id\":" + std::to_string(t.id) + ",\"name\":" + json_str(t.name) + ",\"path\":" + json_str(t.path) +
             ",\"type\":" + json_str(t.type) + ",\"where\":" + json_str(target_where(t)) + ",\"encrypt\":" + (t.encrypt ? "true" : "false") + ",\"enabled\":" + (t.enabled ? "true" : "false") + ",\"available\":" + (avail ? "true" : "false") +
             ",\"why\":" + json_str(why) + ",\"backup\":" + json_str(t.backup.text()) + ",\"verify\":" + json_str(t.verify.text()) +
             ",\"last_try\":" + std::to_string(ts.last_try) + ",\"last_ok\":" + std::to_string(ts.last_ok) +
             ",\"last_verify\":" + std::to_string(ts.last_verify) + ",\"ok\":" + (ts.ok ? "true" : "false") + ",\"result\":" + json_str(ts.last_result) +
             ",\"verify_ok\":" + (ts.verify_ok ? "true" : "false") + ",\"verify_result\":" + json_str(ts.verify_result) +
             ",\"missed\":" + json_str(t.enabled ? missed_backup(t, st, now_s()) : "") +
             ",\"pinned\":" + json_str(st.pinned.count(t.id) ? st.pinned[t.id] : "") + ",\"versions\":[";
        for (size_t i = 0; i < ts.versions.size(); i++) {
            auto& v = ts.versions[i];
            j += std::string(i ? "," : "") + "{\"name\":" + json_str(v.name) + ",\"time\":" + std::to_string(v.time) + ",\"size\":" +
                 std::to_string(v.size) + ",\"status\":" + json_str(v.status == Version::OK ? "ok" : v.status == Version::DAMAGED ? "damaged" : "unverified") +
                 ",\"full\":" + ((v.full < 0 ? !t.skip_bz : v.full == 1) ? "true" : "false") + "}";
        }
        j += "]}";
        first = false;
    }
    j += "]}";
    return j;
}

static std::string page_info(const std::string& text, bool* ok_out = nullptr) {
    std::vector<std::string> w;
    Config c;
    bool ok = check_config_text(text, c, w);
    if (ok_out) *ok_out = ok;
    std::string j = std::string("{\"ok\":") + (ok ? "true" : "false") + ",\"warnings\":[";
    for (size_t i = 0; i < w.size(); i++) j += (i ? "," : "") + json_str(w[i]);
    j += "],\"settings\":{";
    bool first = true;
    for (auto& [k, v] : c.values) { j += (first ? "" : ",") + json_str(k) + ":" + json_str(v); first = false; }
    // which secrets each target has (never their values)
    j += "},\"secrets\":{";
    first = true;
    for (auto& [id, f] : all_secrets()) {
        j += (first ? "" : ",") + json_str(std::to_string(id)) + ":[";
        bool f1 = true;
        for (auto& [k, v] : f) { j += (f1 ? "" : ",") + json_str(k); f1 = false; }
        j += "]";
        first = false;
    }
    return j + "}}";
}

// ---- secrets from the page --------------------------------------------------------------------------------------
static std::string b64dec(const std::string& in) {
    std::string out;
    int val = 0, bits = -8;
    for (unsigned char c : in) {
        int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 :
                c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
        if (d < 0) continue;
        val = (val << 6) | d;
        bits += 6;
        if (bits >= 0) { out += (char)((val >> bits) & 0xFF); bits -= 8; }
    }
    return out;
}

// TARGET_<n>_<PASS|KEY|CRYPT|CUSTOM>_B64="base64 of the value" (empty: keep what is stored), merged into the
// stored secrets for this run; secrets of targets that are gone, or local now, are dropped
static bool take_secrets(const std::string& text, std::vector<std::string>& w) {
    auto sec = all_secrets();
    for (auto& line : split(text, '\n')) {
        size_t eq = line.find('=');
        if (eq == std::string::npos || !starts_with(line, "TARGET_")) continue;
        std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
        if (!ends_with(k, "_B64") || v.empty()) continue;
        int id = atoi(k.c_str() + 7);
        std::string f = k.substr(k.find('_', 7) + 1);
        f = f.substr(0, f.size() - 4);
        if (id < 1 || (f != "PASS" && f != "KEY" && f != "CRYPT" && f != "CUSTOM")) continue;
        std::string clear = b64dec(v), err;
        if (f == "CRYPT" && !sec[id]["CRYPT"].empty()) {
            w.push_back("TARGET_" + std::to_string(id) + "_ENCRYPT: the encryption password of a target can't be changed (its backups need it)");
            continue;
        }
        if (f == "PASS" || f == "CRYPT") {
            std::string ob;
            if (!rclone_obscure(clear, ob, err)) { w.push_back("can't keep the password: " + err); return false; }
            clear = ob;
        }
        sec[id][f] = clear;
    }
    use_secrets(sec);
    return true;
}

static void drop_unused_secrets(const Config& c) {
    auto sec = all_secrets();
    std::set<int> net;
    for (auto& t : c.targets) if (t.type != "local") net.insert(t.id);
    for (auto it = sec.begin(); it != sec.end();) if (net.count(it->first)) ++it; else it = sec.erase(it);
    use_secrets(sec);
}

static std::string new_password() {
    static const char A[] = "abcdefghjkmnpqrstuvwxyz23456789";   // 31 letters and digits that can't be mixed up
    std::string pw;
    FILE* f = fopen("/dev/urandom", "rb");
    unsigned char b[64];
    size_t n = f ? fread(b, 1, sizeof b, f) : 0;
    if (f) fclose(f);
    for (size_t i = 0, k = 0; k < 24 && i < n; i++) {
        if (b[i] >= 248) continue;   // 248 = 8 * 31: no bias
        if (k && k % 4 == 0) pw += '-';
        pw += A[b[i] % 31];
        k++;
    }
    return pw;
}

// ---- main -----------------------------------------------------------------------------------------------------
// Backups "after changes", from the scheduled quick check: a target is due when the stick's content
// (dates and ignored files left out) differs from what its newest backup holds. A change must be
// 10 minutes old, so a plugin update or a settings page is done writing; a target that failed is
// tried again after 6 hours, not at every quick check.
static void backup_after_change(State& st, const CheckResult& res) {
    if (has_damage_alarm(st) || !after_change_wanted()) return;
    int64_t now = now_s(), settle = 600;
    for (auto& t : g_cfg.targets) {
        if (!t.enabled || !t.after_change) continue;
        auto& ts = st.targets[t.id];
        bool seen_now = res.content_changed && now - res.newest_change >= settle;
        bool since_backup = !st.content.empty() && ts.content != st.content && now - st.content_since >= settle;
        log_debug("After changes, " + t.path + ": seen now " + std::to_string(res.content_changed) + " (newest " + fmt_time(res.newest_change) +
                  "), content " + (ts.content == st.content ? "as in its newest backup" : "changed since"));
        if (!seen_now && !since_backup) continue;
        if (!ts.ok && now - ts.last_try < 6 * 3600) continue;
        log_info((t.name.empty() ? t.path : t.name) + ": the stick changed since its last backup: backing up");
        lower_priority();
        run_backup(t, st);
        if (has_damage_alarm(st)) return;
    }
}

int main(int argc, char** argv) {
    init_paths();
    std::vector<std::string> a(argv + 1, argv + argc);
    if (a.empty()) { usage(); return 2; }
    if (a[0] == "--version") { printf("unflash %s\n", UNFLASH_VERSION); return 0; }
    auto has = [&](const std::string& f) { for (auto& x : a) if (x == f) return true; return false; };
    auto opt = [&](const std::string& f) { for (size_t i = 0; i + 1 < a.size(); i++) if (a[i] == f) return a[i + 1]; return std::string(); };
    bool cron = has("--cron"), page = has("--page");
    g_quiet = cron || page || a[0] == "save-config" || a[0] == "status" || a[0] == "test-target" || a[0] == "download";
    const std::string& cmd = a[0];

    std::vector<std::string> warnings;
    if (cmd == "page-info") {
        std::string text, f = opt("--config");
        read_file(f.empty() ? g_paths.cfg() : f, text);
        puts(page_info(text).c_str());
        return 0;
    }
    load_config(warnings);
    mkdirs(g_paths.run);

    if (cmd == "status") {
        g_page_read = true;
        puts(status_json().c_str());
        return 0;
    }
    if (cmd == "save-config") {
        std::string text((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
        std::vector<std::string> sw;
        if (!take_secrets(text, sw)) {
            printf("{\"ok\":false,\"warnings\":[%s],\"settings\":{}}\n", json_str(sw.back()).c_str());
            return 1;
        }
        bool ok;
        Config c;
        std::vector<std::string> w;
        check_config_text(text, c, w);
        drop_unused_secrets(c);
        std::string info = page_info(text, &ok);
        if (!sw.empty()) info.insert(info.find("\"warnings\":[") + 12, json_str(sw[0]) + (info.find("\"warnings\":[]") != std::string::npos ? "" : ","));
        if (!ok) { puts(info.c_str()); return 1; }
        std::string body = config_text(c.values), err;
        mkdirs(g_paths.data);
        // the secrets first (settings naming a password that isn't kept would stop backups); then the
        // settings' copy first: one of the two is always whole
        if (!save_secrets(all_secrets(), err) || !write_verified(g_paths.cfg() + ".bak", body, err) || !write_verified(g_paths.cfg(), body, err)) {
            printf("{\"ok\":false,\"warnings\":[%s],\"settings\":{}}\n", json_str("Can't save the settings: " + err).c_str());
            return 1;
        }
        warnings.clear();
        load_config(warnings);
        if (!write_cron(err)) log_error("Can't write the schedules: " + err);
        log_info("Settings saved");
        puts(info.c_str());
        return 0;
    }
    if (cmd == "new-password") { puts(new_password().c_str()); return 0; }
    if (cmd == "test-target") {
        // the page's settings as they are on the page, saved or not
        std::string text((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>()), msg;
        std::vector<std::string> w;
        Config c;
        bool ok = take_secrets(text, w);
        if (ok) check_config_text(text, c, w);
        int id = atoi(opt("--target").c_str());
        const Target* t = nullptr;
        for (auto& x : c.targets) if (x.id == id) t = &x;
        if (!ok) msg = w.back();
        else if (!t) {
            std::string pre = "TARGET_" + std::to_string(id) + "_";
            for (auto& x : w) if (starts_with(x, pre)) msg += (msg.empty() ? "" : "; ") + x.substr(pre.size());
            if (msg.empty()) msg = "This target isn't complete yet.";
        } else ok = test_place(*t, msg);
        if (!t) ok = false;
        printf("{\"ok\":%s,\"message\":%s}\n", ok ? "true" : "false", json_str(msg).c_str());
        return ok ? 0 : 1;
    }
    if (cmd == "download") {
        const Target* t = find_target(atoi(opt("--target").c_str()));
        std::string name = a.size() > 1 ? a[1] : "", err;
        if (!t || !starts_with(name, "unflash-") || !ends_with(name, ".zip") || name.find('/') != std::string::npos) { usage(); return 2; }
        if (!download(*t, name, err)) { log_error("Download of " + name + " failed: " + err); return 1; }
        return 0;
    }
    if (cmd == "cron") {
        std::string err;
        if (!write_cron(err)) { fprintf(stderr, "unflash: %s\n", err.c_str()); return 1; }
        return 0;
    }
    if (cmd == "boot") {
        restore_log();
        std::string err;
        if (!write_cron(err)) log_error("Can't write the schedules: " + err);
        for (auto& w : warnings) log_warn(w);
        log_info("Unflash " + std::string(UNFLASH_VERSION) + " started");
        return 0;
    }
    if (cmd == "persist-log") { persist_log(); return 0; }
    if (cmd == "watch") return run_watch();   // not the jobs' lock: it must run while a job hangs

    for (auto& w : warnings) log_warn(w);
    std::string what = cmd + (has("--all") ? " all" : opt("--target").empty() ? "" : " " + opt("--target"));
    if (cmd == "check" || cmd == "backup" || cmd == "verify" || cmd == "accept" || cmd == "restore" || cmd == "unpin") {
        bool same = false;
        if (!take_lock(what, cron ? -1 : 5, &same)) {
            if (cron && same) log_warn("Skipped " + what + ": the same job is still waiting or running from its last start");
            fprintf(stderr, "unflash: busy\n");
            return 3;
        }
    } else { usage(); return 2; }

    State st;
    std::string note;
    if (!load_state(st, note) && !note.empty()) log_warn(note + "; starting with an empty state");
    else if (!note.empty()) log_warn(note);

    if (cmd == "check") {
        bool full = has("--full");
        if (!full && !has("--quick")) { usage(); return 2; }
        if (full) lower_priority();
        CheckResult res;
        run_check(full, nullptr, st, res, has("--boot"));
        if (!full && cron) backup_after_change(st, res);
        return has_damage_alarm(st) ? 1 : 0;
    }
    if (cmd == "backup" && has("--all")) {   // the page's "Back up to all": one after another, as the schedule would
        lower_priority();
        bool all_ok = true;
        for (auto& t : g_cfg.targets) {
            if (!t.enabled) continue;
            if (!run_backup(t, st)) all_ok = false;
            if (has_damage_alarm(st)) break;   // the stick has damage: no target gets a backup
        }
        return all_ok ? 0 : 1;
    }
    if (cmd == "backup" || cmd == "verify" || cmd == "unpin") {
        const Target* t = find_target(atoi(opt("--target").c_str()));
        if (!t) { fprintf(stderr, "unflash: no such target\n"); return 2; }
        if (cmd == "unpin") {
            std::string err;
            if (st.pinned.erase(t->id)) log_info("Released the last good backup on " + t->path);
            return save_state(st, err) ? 0 : 1;
        }
        lower_priority();
        if (cmd == "verify") return run_verify(*t, st) ? 0 : 1;
        if (!t->enabled && cron) return 0;
        return run_backup(*t, st) ? 0 : 1;
    }
    if (cmd == "accept") {
        std::string rel = a.size() > 1 ? a[1] : "", sha, err;
        if (rel.empty() || rel.find("..") != std::string::npos) { usage(); return 2; }
        Sha256 s;
        struct stat stt;
        if (stat((g_paths.boot + "/" + rel).c_str(), &stt) != 0 ||
            !read_uncached(g_paths.boot + "/" + rel, [&](const char* p, size_t n) { s.update(p, n); }, err)) {
            fprintf(stderr, "unflash: can't read %s\n", rel.c_str());
            return 1;
        }
        sha = s.hex();
        st.accepted[rel] = sha;
        Snapshot snap;
        if (load_snapshot(snap)) { snap[rel] = {(uint64_t)stt.st_size, (int64_t)stt.st_mtime, sha}; save_snapshot(snap, err); }
        for (auto it = st.alarms.begin(); it != st.alarms.end();)
            if (it->second.path == rel) it = st.alarms.erase(it); else ++it;
        log_info("Accepted the current content of " + rel + " as good");
        return save_state(st, err) ? 0 : 1;
    }
    if (cmd == "restore") {
        std::string rel = a.size() > 1 ? a[1] : "", from = opt("--from"), msg;
        if (from != "backup" && from != "official") { usage(); return 2; }
        bool ok = restore_file(rel, from, st, msg);
        puts(msg.c_str());
        // for the page: it started the restore in the background and shows this when it ends
        write_plain(g_paths.run + "/last_restore", std::to_string(now_s()) + "\t" + (ok ? "1" : "0") + "\t" + msg + "\n");
        return ok ? 0 : 1;
    }
    return 2;
}
