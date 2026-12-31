// Settings: unflash.cfg over unflash.cfg.default. The saved file carries a checksum line, and a
// copy, unflash.cfg.bak, is written first; a damaged file falls back to the copy, both damaged to
// safe settings (checks on, backups paused, nothing deleted).
#include "unflash.h"

#include <cstdlib>
#include <cstring>

Config g_cfg;

static const int MAX_TARGETS = 16;
static const char* DAYS[] = {"sun", "mon", "tue", "wed", "thu", "fri", "sat"};

// ---- schedules: off | hourly | every Nh | daily HH:MM | weekly DAY HH:MM | monthly D HH:MM ------
static bool parse_hm(const std::string& s, int& h, int& m) {
    if (s.size() < 4 || s.size() > 5) return false;
    size_t c = s.find(':');
    if (c == std::string::npos || c == 0) return false;
    for (size_t i = 0; i < s.size(); i++) if (i != c && !isdigit((unsigned char)s[i])) return false;
    h = atoi(s.substr(0, c).c_str());
    m = atoi(s.substr(c + 1).c_str());
    return s.size() - c - 1 == 2 && h < 24 && m < 60;
}

bool parse_schedule(const std::string& v0, Schedule& s, bool allow_hourly) {
    std::vector<std::string> w;
    for (auto& x : split(trim(v0), ' ')) if (!x.empty()) w.push_back(x);
    s = Schedule();
    if (w.size() == 1 && w[0] == "off") return true;
    if (w.size() == 1 && w[0] == "hourly" && allow_hourly) { s.kind = Schedule::HOURLY; s.minute = 17; return true; }
    if (w.size() == 2 && w[0] == "every" && allow_hourly) {
        static const int ok[] = {2, 3, 4, 6, 8, 12};
        std::string n = w[1];
        if (!ends_with(n, "h")) return false;
        int e = atoi(n.c_str());
        for (int x : ok) if (x == e && n == std::to_string(e) + "h") { s.kind = Schedule::EVERY; s.every = e; s.minute = 17; return true; }
        return false;
    }
    if (w.size() == 2 && w[0] == "daily") { s.kind = Schedule::DAILY; return parse_hm(w[1], s.hour, s.minute); }
    if (w.size() == 3 && w[0] == "weekly") {
        for (int d = 0; d < 7; d++) if (w[1] == DAYS[d]) { s.kind = Schedule::WEEKLY; s.wday = d; return parse_hm(w[2], s.hour, s.minute); }
        return false;
    }
    if (w.size() == 3 && w[0] == "monthly") {
        int d = atoi(w[1].c_str());
        if (w[1] != std::to_string(d) || d < 1 || d > 28) return false;
        s.kind = Schedule::MONTHLY; s.mday = d;
        return parse_hm(w[2], s.hour, s.minute);
    }
    return false;
}

static std::string hm(int h, int m) { char b[8]; snprintf(b, sizeof b, "%02d:%02d", h, m); return b; }

std::string Schedule::text() const {
    switch (kind) {
    case OFF: return "off";
    case HOURLY: return "hourly";
    case EVERY: return "every " + std::to_string(every) + "h";
    case DAILY: return "daily " + hm(hour, minute);
    case WEEKLY: return std::string("weekly ") + DAYS[wday] + " " + hm(hour, minute);
    case MONTHLY: return "monthly " + std::to_string(mday) + " " + hm(hour, minute);
    }
    return "off";
}

std::string Schedule::cron() const {
    std::string m = std::to_string(minute), h = std::to_string(hour);
    switch (kind) {
    case OFF: return "";
    case HOURLY: return m + " * * * *";
    case EVERY: return m + " */" + std::to_string(every) + " * * *";
    case DAILY: return m + " " + h + " * * *";
    case WEEKLY: return m + " " + h + " * * " + std::to_string(wday);
    case MONTHLY: return m + " " + h + " " + std::to_string(mday) + " * *";
    }
    return "";
}

int64_t Schedule::last_due(int64_t t) const {
    if (kind == OFF) return 0;
    time_t tt = (time_t)t;
    struct tm tm;
    localtime_r(&tt, &tm);
    tm.tm_min = minute; tm.tm_sec = 0; tm.tm_isdst = -1;
    // hour by hour back (local time, so time zones with half hours and DST are right), at most 62 days
    for (int i = 0; i < 62 * 24 + 2; i++) {
        struct tm c = tm;
        c.tm_hour -= i;
        c.tm_isdst = -1;
        time_t ct = mktime(&c);
        if (ct == (time_t)-1 || ct > tt) continue;
        bool hit = kind == HOURLY || (kind == EVERY && every > 0 && c.tm_hour % every == 0) ||
                   (kind == DAILY && c.tm_hour == hour) || (kind == WEEKLY && c.tm_hour == hour && c.tm_wday == wday) ||
                   (kind == MONTHLY && c.tm_hour == hour && c.tm_mday == mday);
        if (hit) return (int64_t)ct;
    }
    return 0;
}

int64_t Schedule::period_s() const {
    switch (kind) {
    case OFF: return 0;
    case HOURLY: return 3600;
    case EVERY: return 3600LL * every;
    case DAILY: return 86400;
    case WEEKLY: return 7 * 86400;
    case MONTHLY: return 31 * 86400;
    }
    return 0;
}


// ---- reading -------------------------------------------------------------------------------------
using KV = std::map<std::string, std::string>;

static KV parse_kv(const std::string& text) {
    KV kv;
    for (auto& raw : split(text, '\n')) {
        std::string line = trim(raw);
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
        kv[k] = v;
    }
    return kv;
}

// the checksum line "# sha256=HEX" covers every other line; a file without one (written by hand)
// is taken as it is
static bool checksum_ok(const std::string& text) {
    std::string rest, sum;
    for (auto& line : split(text, '\n')) {
        if (starts_with(line, "# sha256=")) sum = trim(line.substr(9));
        else rest += line + "\n";
    }
    return sum.empty() || sha256_hex(rest) == sum;
}

std::string config_text(const KV& values) {
    std::string body = "# Unflash settings - managed by the settings page\n";
    for (auto& [k, v] : values) body += k + "=\"" + v + "\"\n";
    // split() sees a last empty line; the sum covers exactly what checksum_ok() rebuilds
    std::string rest;
    for (auto& line : split(body, '\n')) rest += line + "\n";
    return body + "# sha256=" + sha256_hex(rest) + "\n";
}

static bool yes_no(KV& v, const KV& d, const std::string& k, std::vector<std::string>& w) {
    if (v[k] != "yes" && v[k] != "no") {
        if (!v[k].empty()) w.push_back(k + "=\"" + v[k] + "\" is not yes or no");
        v[k] = d.count(k) ? d.at(k) : "no";
    }
    return v[k] == "yes";
}

static int number(KV& v, const KV& d, const std::string& k, int lo, int hi, std::vector<std::string>& w) {
    const std::string s = v[k];
    bool ok = !s.empty() && s.size() < 6 && s.find_first_not_of("0123456789") == std::string::npos;
    int n = ok ? atoi(s.c_str()) : -1;
    if (!ok || n < lo || n > hi) {
        if (!s.empty()) w.push_back(k + "=\"" + s + "\" is not a number from " + std::to_string(lo) + " to " + std::to_string(hi));
        v[k] = d.count(k) ? d.at(k) : std::to_string(lo);
        n = atoi(v[k].c_str());
    }
    return n;
}

static Schedule schedule(KV& v, const KV& d, const std::string& k, bool hourly, std::vector<std::string>& w) {
    Schedule s;
    if (!parse_schedule(v[k], s, hourly)) {
        if (!v[k].empty()) w.push_back(k + "=\"" + v[k] + "\" is not a schedule");
        parse_schedule(d.count(k) ? d.at(k) : "off", s, hourly);
    }
    v[k] = s.text();
    return s;
}

// a target's path: an absolute path below /mnt, no "..", no spaces at the ends
static bool good_path(const std::string& p) {
    if (!starts_with(p, g_paths.mnt + "/") || p.size() < g_paths.mnt.size() + 3 || p.find("/../") != std::string::npos || ends_with(p, "/..")) return false;
    for (char c : p) if (c == '"' || c == '\n' || c == '\\') return false;
    return true;
}

static bool find_in(const std::vector<Target>& ts, int id) {
    for (auto& t : ts) if (t.id == id) return true;
    return false;
}

bool check_config_text(const std::string& text, Config& c, std::vector<std::string>& w) {
    std::string dt;
    if (!read_file(g_paths.defaults, dt)) { w.push_back("can't read " + g_paths.defaults); return false; }
    KV d = parse_kv(dt), v = d;
    for (auto& [k, x] : parse_kv(text)) v[k] = x;
    c = Config();
    c.quick = schedule(v, d, "QUICK_CHECK", true, w);
    c.full = schedule(v, d, "FULL_CHECK", true, w);
    c.notify_warnings = yes_no(v, d, "NOTIFY_WARNINGS", w);
    c.notify_backups = yes_no(v, d, "NOTIFY_BACKUPS", w);
    if (v["LOG_LEVEL"] != "info" && v["LOG_LEVEL"] != "debug") {
        if (!v["LOG_LEVEL"].empty()) w.push_back("LOG_LEVEL=\"" + v["LOG_LEVEL"] + "\" is not info or debug");
        v["LOG_LEVEL"] = "info";
    }
    c.log_level = v["LOG_LEVEL"];
    for (auto& p : split(v["CHANGE_IGNORE"], ' ')) if (!p.empty() && p.find_first_of("\"\\") == std::string::npos) c.change_ignore.push_back(p);

    // targets: TARGET_<n>_<FIELD>, n from 1; a target without a path is dropped
    std::set<int> ids;
    for (auto& [k, x] : v) {
        if (!starts_with(k, "TARGET_")) continue;
        int id = atoi(k.c_str() + 7);
        if (id >= 1 && id <= MAX_TARGETS) ids.insert(id);
    }
    KV out;
    for (auto& [k, x] : v) if (!starts_with(k, "TARGET_")) out[k] = x;
    std::set<std::string> paths;
    std::set<int> unset;   // targets without a folder yet: not targets, not an error
    for (int id : ids) {
        std::string p = "TARGET_" + std::to_string(id) + "_";
        KV t;
        for (auto& f : {"NAME", "TYPE", "PATH", "ENABLED", "BACKUP", "VERIFY", "KEEP", "MONTHLY", "SKIP_BZ", "AFTER_CHANGE",
                        "HOST", "PORT", "USER", "DOMAIN", "URL", "VENDOR", "HOSTKEY", "ENCRYPT"}) t[f] = v[p + f];
        KV td = {{"NAME", ""}, {"TYPE", "local"}, {"ENABLED", "yes"}, {"BACKUP", d["TARGET_BACKUP"]}, {"VERIFY", d["TARGET_VERIFY"]},
                 {"KEEP", d["TARGET_KEEP"]}, {"MONTHLY", d["TARGET_MONTHLY"]}, {"SKIP_BZ", "no"}, {"AFTER_CHANGE", "no"}, {"ENCRYPT", "no"}};
        Target tg;
        tg.id = id;
        if (t["TYPE"].empty()) t["TYPE"] = "local";
        static const std::set<std::string> TYPES = {"local", "smb", "webdav", "sftp", "custom"};
        if (!TYPES.count(t["TYPE"])) { w.push_back(p + "TYPE=\"" + t["TYPE"] + "\" is not a type this version knows"); continue; }
        tg.type = t["TYPE"];
        for (auto& f : {"HOST", "USER", "DOMAIN", "URL", "VENDOR", "HOSTKEY", "PORT"}) t[f] = trim(t[f]);
        std::string path = trim(t["PATH"]);
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        std::string where;   // the same place twice is one target too many
        auto bad = [&](const std::string& f, const std::string& why) { w.push_back(p + f + "=\"" + t[f] + "\" " + why); };
        bool okf = true;
        auto plain = [&](const std::string& f) {   // nothing that could end a line of rclone's configuration
            for (char ch : t[f]) if ((unsigned char)ch < 32) { bad(f, "has a control character"); okf = false; return; }
        };
        if (tg.type == "local") {
            if (path.empty()) { unset.insert(id); continue; }
            if (!good_path(path)) { w.push_back(p + "PATH=\"" + path + "\" is not a folder below /mnt"); continue; }
            where = path;
            for (auto& f : {"HOST", "PORT", "USER", "DOMAIN", "URL", "VENDOR", "HOSTKEY", "ENCRYPT"}) t.erase(f);
        } else {
            for (char ch : path) if ((unsigned char)ch < 32 || ch == '"' || ch == '\\') { w.push_back(p + "PATH has a character that can't be used"); okf = false; break; }
            for (auto& f : {"HOST", "USER", "DOMAIN", "URL", "VENDOR", "HOSTKEY"}) plain(f);
            if (!okf) continue;
            if (tg.type == "smb" || tg.type == "sftp") {
                if (t["HOST"].empty()) { w.push_back(p + "HOST: a server is needed"); continue; }
                for (char ch : t["HOST"]) if (!isalnum((unsigned char)ch) && !strchr(".-_:[]", ch)) { bad("HOST", "is not a server name or address"); okf = false; break; }
                if (!okf) continue;
                if (!t["PORT"].empty()) {
                    int port = atoi(t["PORT"].c_str());
                    if (port < 1 || port > 65535 || std::to_string(port) != t["PORT"]) { bad("PORT", "is not a port"); continue; }
                    tg.port = port;
                }
            }
            if (tg.type == "smb" && (path.empty() || path[0] == '/')) {
                w.push_back(p + "PATH: the share is needed (share, or share/folder)");
                continue;
            }
            if (tg.type == "sftp" && t["USER"].empty()) { w.push_back(p + "USER: a user is needed"); continue; }
            if (tg.type == "webdav") {
                if (!starts_with(t["URL"], "https://") && !starts_with(t["URL"], "http://")) { bad("URL", "is not an http:// or https:// address"); continue; }
                if (t["VENDOR"].empty()) t["VENDOR"] = "other";
                if (t["VENDOR"] != "nextcloud" && t["VENDOR"] != "owncloud" && t["VENDOR"] != "other") { bad("VENDOR", "is not nextcloud, owncloud or other"); continue; }
            } else t.erase("VENDOR");
            if (tg.type != "webdav") t.erase("URL");
            if (tg.type != "smb") t.erase("DOMAIN");
            if (tg.type != "sftp") t.erase("HOSTKEY");
            if (tg.type != "smb" && tg.type != "sftp") { t.erase("HOST"); t.erase("PORT"); }
            if (tg.type == "custom") t.erase("USER");
            if (tg.type == "custom" && secret(id, "CUSTOM").empty()) { w.push_back(p + "TYPE=\"custom\" needs a pasted rclone remote"); continue; }
            tg.host = t["HOST"];
            tg.user = t["USER"];
            tg.domain = t["DOMAIN"];
            tg.url = t["URL"];
            tg.vendor = t["VENDOR"];
            tg.hostkey = t["HOSTKEY"];
            // encryption: on with its password; once a target has a password, it stays encrypted (its backups need it)
            tg.encrypt = yes_no(t, td, "ENCRYPT", w);
            bool has_pw = !secret(id, "CRYPT").empty();
            if (tg.encrypt && !has_pw) { w.push_back(p + "ENCRYPT: the encryption password is missing"); continue; }
            if (!tg.encrypt && has_pw) {
                w.push_back(p + "ENCRYPT: this target's backups are encrypted; that can't be switched off (add a new target instead)");
                tg.encrypt = true;
                t["ENCRYPT"] = "yes";
            }
            where = tg.type + "|" + tg.host + "|" + tg.url + "|" + (tg.type == "custom" ? std::to_string(id) : "") + "|" + path;
        }
        if (!paths.insert(where).second) { w.push_back(p + "PATH=\"" + path + "\" is a target twice"); continue; }
        tg.path = path;
        if (!path.empty()) t["PATH"] = path; else t.erase("PATH");
        tg.name = t["NAME"];
        for (char& ch : tg.name) if (ch == '"' || ch == '\n') ch = ' ';
        t["NAME"] = tg.name;
        tg.enabled = yes_no(t, td, "ENABLED", w);
        tg.skip_bz = yes_no(t, td, "SKIP_BZ", w);
        tg.after_change = yes_no(t, td, "AFTER_CHANGE", w);
        if (tg.after_change && c.quick.kind == Schedule::OFF) w.push_back(p + "AFTER_CHANGE needs the quick check: it finds the changes");
        tg.backup = schedule(t, td, "BACKUP", false, w);
        tg.verify = schedule(t, td, "VERIFY", false, w);
        tg.keep = number(t, td, "KEEP", 1, 365, w);
        tg.monthly = number(t, td, "MONTHLY", 0, 120, w);
        c.targets.push_back(tg);
        for (auto& [f, x] : t) out[p + f] = x;
    }
    c.values = out;
    // a target that isn't taken fails the whole save: the page would lose what was typed into it
    for (int id : ids) if (!unset.count(id) && !find_in(c.targets, id)) return false;
    return true;
}

bool load_config(std::vector<std::string>& w) {
    std::string text, bak;
    std::string cfg = g_paths.cfg();
    bool have = read_file(cfg, text), have_bak = read_file(cfg + ".bak", bak);
    std::string use;
    bool safe = false;
    if (have && checksum_ok(text)) use = text;
    else if (have_bak && checksum_ok(bak)) {
        use = bak;
        w.push_back("unflash.cfg is damaged; using its copy unflash.cfg.bak");
    } else if (have || have_bak) {
        safe = true;
        w.push_back("unflash.cfg and its copy are damaged; backups are paused until the settings are saved again");
    }
    bool ok = check_config_text(safe ? "" : use, g_cfg, w);
    if (safe) {
        g_cfg.safe = true;
        g_cfg.safe_reason = w.back();
        for (auto& t : g_cfg.targets) t.enabled = false;
    }
    g_debug = g_debug || g_cfg.log_level == "debug";
    return ok;
}

const Target* find_target(int id) {
    for (auto& t : g_cfg.targets) if (t.id == id) return &t;
    return nullptr;
}
