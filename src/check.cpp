// The check. Quick: dates and sizes of all files, the kernel log, the mount. Full: every byte read
// from the stick (not the page cache) and compared with the snapshot, the bz* files with their
// .sha256, the plugin packages with their .plg. Alarms are kept in the state and notified.
#include "unflash.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

// ---- what belongs to the check ----------------------------------------------------------------
bool own_file(const std::string& rel) {
    static const std::string dir = "config/plugins/unflash/";
    if (!starts_with(rel, dir)) return false;
    std::string n = rel.substr(dir.size());
    if (n.find('/') != std::string::npos) return false;
    if (ends_with(n, ".new") || ends_with(n, ".tmp")) return true;
    for (auto s : {"snapshot", "state", "log"})
        if (n == std::string(s) + ".a" || n == std::string(s) + ".b") return true;
    return false;
}

// files the box can't do without: an alarm if one that was there disappears
static bool required(const std::string& rel) {
    static const std::set<std::string> R = {"bzimage", "bzroot", "bzmodules", "bzfirmware", "bzimage.sha256", "bzroot.sha256",
                                            "bzmodules.sha256", "bzfirmware.sha256", "config/super.dat"};
    return R.count(rel) > 0;
}

struct FileInfo { uint64_t size; int64_t mtime; };

static void walk(const std::string& root, const std::string& rel, std::map<std::string, FileInfo>& out) {
    std::string dir = rel.empty() ? root : root + "/" + rel;
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    std::vector<std::string> names;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (n != "." && n != "..") names.push_back(n);
    }
    closedir(d);
    for (auto& n : names) {
        std::string r = rel.empty() ? n : rel + "/" + n;
        struct stat st;
        if (lstat((root + "/" + r).c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) walk(root, r, out);
        else if (S_ISREG(st.st_mode) && !own_file(r)) out[r] = {(uint64_t)st.st_size, (int64_t)st.st_mtime};
    }
}

static std::map<std::string, FileInfo> list_stick() {
    std::map<std::string, FileInfo> m;
    walk(g_paths.boot, "", m);
    return m;
}

std::map<std::string, std::pair<uint64_t, int64_t>> stick_files() {
    std::map<std::string, std::pair<uint64_t, int64_t>> m;
    for (auto& [r, f] : list_stick()) m[r] = {f.size, f.mtime};
    return m;
}

uint64_t included_bytes(const Target& t) {
    uint64_t n = 0;
    for (auto& [r, f] : list_stick()) if (included_in_backup(r, t.skip_bz)) n += f.size;
    return n;
}

// ---- .plg: the packages they name with a checksum ---------------------------------------------------
struct PlgFile { std::string rel, sha256, md5, plg; };

static std::string attr(const std::string& tag, const std::string& name) {
    size_t a = tag.find(" " + name + "=");
    if (a == std::string::npos) return "";
    a += name.size() + 2;
    if (a >= tag.size() || (tag[a] != '"' && tag[a] != '\'')) return "";
    char q = tag[a];
    size_t b = tag.find(q, a + 1);
    return b == std::string::npos ? "" : tag.substr(a + 1, b - a - 1);
}

static std::string between(const std::string& s, const std::string& open, const std::string& close) {
    size_t a = s.find(open);
    if (a == std::string::npos) return "";
    a += open.size();
    size_t b = s.find(close, a);
    return b == std::string::npos ? "" : trim(s.substr(a, b - a));
}

static std::vector<PlgFile> plg_files() {
    std::vector<PlgFile> out;
    std::string dir = g_paths.boot + "/config/plugins";
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    std::vector<std::string> plgs;
    while (dirent* e = readdir(d)) if (ends_with(e->d_name, ".plg")) plgs.push_back(e->d_name);
    closedir(d);
    std::sort(plgs.begin(), plgs.end());
    for (auto& name : plgs) {
        std::string text;
        if (!read_file(dir + "/" + name, text)) continue;
        // internal entities: <!ENTITY name "value">, values may use earlier ones
        std::map<std::string, std::string> ent;
        size_t p = 0;
        while ((p = text.find("<!ENTITY", p)) != std::string::npos) {
            size_t end = text.find('>', p);
            if (end == std::string::npos) break;
            std::string decl = text.substr(p + 8, end - p - 8);
            p = end;
            size_t i = decl.find_first_not_of(" \t\r\n");
            if (i == std::string::npos) continue;
            size_t j = decl.find_first_of(" \t\r\n", i);
            if (j == std::string::npos) continue;
            std::string key = decl.substr(i, j - i);
            size_t q = decl.find_first_of("\"'", j);
            if (q == std::string::npos) continue;
            size_t q2 = decl.find(decl[q], q + 1);
            if (q2 == std::string::npos) continue;
            ent[key] = decl.substr(q + 1, q2 - q - 1);
        }
        auto expand = [&](std::string s) {
            for (int pass = 0; pass < 10 && s.find('&') != std::string::npos; pass++) {
                std::string o;
                size_t k = 0;
                while (k < s.size()) {
                    size_t a = s.find('&', k), b = a == std::string::npos ? a : s.find(';', a);
                    if (a == std::string::npos || b == std::string::npos) { o += s.substr(k); break; }
                    o += s.substr(k, a - k);
                    std::string n = s.substr(a + 1, b - a - 1);
                    auto it = ent.find(n);
                    o += it != ent.end() ? it->second : s.substr(a, b - a + 1);
                    k = b + 1;
                }
                if (o == s) break;
                s = o;
            }
            return s;
        };
        p = 0;
        while ((p = text.find("<FILE", p)) != std::string::npos) {
            size_t te = text.find('>', p), fe = text.find("</FILE>", p);
            if (te == std::string::npos) break;
            std::string tag = text.substr(p, te - p);
            std::string body = fe == std::string::npos ? "" : text.substr(te, fe - te);
            p = te;
            std::string fname = expand(attr(tag, "Name"));
            if (attr(tag, "Method") == "remove" || !starts_with(fname, "/boot/") || fname.find('&') != std::string::npos) continue;
            PlgFile f;
            f.rel = fname.substr(6);
            f.plg = name;
            std::string sha = expand(between(body, "<SHA256>", "</SHA256>")), md5 = expand(between(body, "<MD5>", "</MD5>"));
            std::transform(sha.begin(), sha.end(), sha.begin(), ::tolower);
            std::transform(md5.begin(), md5.end(), md5.begin(), ::tolower);
            auto hexlen = [](const std::string& h, size_t n) { return h.size() == n && h.find_first_not_of("0123456789abcdef") == std::string::npos; };
            if (hexlen(sha, 64)) f.sha256 = sha;
            else if (hexlen(md5, 32)) f.md5 = md5;
            else continue;
            out.push_back(f);
        }
    }
    return out;
}

// ---- the mount and the kernel log ------------------------------------------------------------
struct Mount { bool found = false, ro = false; std::string dev; };

static Mount boot_mount() {
    Mount m;
    std::string t;
    if (!read_file(g_paths.mounts, t)) return m;
    for (auto& line : split(t, '\n')) {
        auto f = split(line, ' ');
        if (f.size() < 4 || f[1] != g_paths.boot) continue;
        m.found = true;
        m.dev = f[0];
        for (auto& o : split(f[3], ',')) if (o == "ro") m.ro = true;
    }
    return m;
}

// sda from /dev/sda1; the USB port (1-1) from /sys/block/sda/device
static std::string disk_of(const std::string& dev) {
    std::string d = dev.substr(dev.rfind('/') + 1);
    while (!d.empty() && isdigit((unsigned char)d.back())) d.pop_back();
    return d;
}

static std::string usb_port(const std::string& disk) {
    char buf[PATH_MAX];
    if (!realpath(("/sys/block/" + disk + "/device").c_str(), buf)) return "";
    std::string port;
    for (auto& part : split(buf, '/')) {
        // 1-1, 1-2.4 (not 1-1:1.0)
        size_t dash = part.find('-');
        if (dash == std::string::npos || dash == 0 || part.find(':') != std::string::npos) continue;
        if (part.find_first_not_of("0123456789-.") == std::string::npos) port = part;
    }
    return port;
}

// new kernel log lines about the stick since the last look (position kept in RAM)
static std::vector<std::string> kernel_errors(const Mount& m) {
    std::vector<std::string> hits;
    std::string pos_file = g_paths.run + "/syslog.pos";
    struct stat st;
    if (stat(g_paths.syslog.c_str(), &st) != 0) return hits;
    std::string pos;
    uint64_t ino = 0, off = 0;
    if (read_file(pos_file, pos)) {
        auto f = split(trim(pos), ' ');
        if (f.size() == 2) { ino = strtoull(f[0].c_str(), nullptr, 10); off = strtoull(f[1].c_str(), nullptr, 10); }
    }
    if (ino != (uint64_t)st.st_ino || off > (uint64_t)st.st_size) off = 0;   // rotated or new
    std::string all;
    if (!read_file(g_paths.syslog, all)) return hits;
    std::string disk = m.dev.empty() ? "" : disk_of(m.dev);
    std::string port = disk.empty() ? "" : usb_port(disk);
    std::vector<std::string> pats = {"SQUASHFS error"};
    if (!disk.empty()) {
        pats.push_back("FAT-fs (" + disk);
        pats.push_back("I/O error, dev " + disk);
        pats.push_back("Buffer I/O error on dev " + disk);
        pats.push_back("[" + disk + "] tag#");   // SCSI errors with the device in brackets
    }
    if (!port.empty()) pats.push_back("usb " + port + ": reset");
    size_t from = std::min<size_t>(off, all.size());
    size_t end = all.rfind('\n');
    if (end == std::string::npos || end < from) end = from; else end++;
    for (auto& line : split(all.substr(from, end - from), '\n'))
        for (auto& p : pats) if (line.find(p) != std::string::npos) { hits.push_back(line); break; }
    write_plain(pos_file, std::to_string(st.st_ino) + " " + std::to_string(end) + "\n");
    return hits;
}

// ---- alarms --------------------------------------------------------------------------------------------
struct Raised { std::map<std::string, Alarm> now; };

static void raise(Raised& r, const std::string& kind, const std::string& path, const std::string& text, bool warning = false) {
    Alarm a;
    a.key = kind + (path.empty() ? "" : ":" + path);
    a.kind = kind; a.path = path; a.text = text; a.warning = warning;
    r.now[a.key] = a;
}

static std::string what_to_do(const Alarm& a) {
    if (a.kind == "corrupt" || a.kind == "bz" || a.kind == "plg" || a.kind == "unreadable")
        return " Restore the file from a backup on the Unflash page (Utilities), and plan to replace the stick: a stick that changes files on its own is failing.";
    if (a.kind == "kernel") return " The stick returns errors. Make sure a backup exists and plan to replace the stick.";
    if (a.kind == "missing") return " Restore it from a backup on the Unflash page (Utilities).";
    if (a.kind == "readonly") return " Linux stopped writing to the stick after errors. Settings can't be saved until a reboot; replace the stick soon.";
    return "";
}

// takes the alarms found by this run into the state: new ones notified, old ones again after a day,
// the ones this run is responsible for and didn't find again resolved
static void settle(State& st, Raised& r, const std::set<std::string>& kinds, bool& changed) {
    int64_t t = now_s();
    for (auto it = st.alarms.begin(); it != st.alarms.end();) {
        if (kinds.count(it->second.kind) && !r.now.count(it->first)) {
            log_info("Resolved: " + it->second.text);
            it = st.alarms.erase(it);
            changed = true;
        } else ++it;
    }
    for (auto& [k, a] : r.now) {
        auto it = st.alarms.find(k);
        bool fresh = it == st.alarms.end();
        Alarm& s = fresh ? (st.alarms[k] = a) : it->second;
        if (fresh) { s.first = t; changed = true; (a.warning ? log_warn : log_error)(a.text); }
        else if (s.text != a.text) { s.text = a.text; changed = true; }
        bool due = s.notified == 0 || t - s.notified >= 86400;
        if (!due || (a.warning && !g_cfg.notify_warnings)) continue;
        if (notify(a.warning ? WARNING : ALERT, a.warning ? "warning" : "the boot stick is damaged", s.text + what_to_do(s))) {
            s.notified = t;
            changed = true;
        }
    }
}

// ---- the check ------------------------------------------------------------------------------------------
static int64_t tz_shift(const Snapshot& prev, const std::map<std::string, FileInfo>& now) {
    // a changed time zone moves every vfat date by the same amount at the next mount
    std::map<int64_t, int> deltas;
    int common = 0;
    for (auto& [r, f] : now) {
        auto it = prev.find(r);
        if (it == prev.end()) continue;
        common++;
        int64_t d = f.mtime - it->second.mtime;
        if (d != 0 && d % 900 == 0 && it->second.size == f.size) deltas[d]++;
    }
    for (auto& [d, n] : deltas) if (common >= 4 && n * 2 > common) return d;
    return 0;
}

static double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v.empty() ? 0 : v[v.size() / 2];
}

// ---- changes that make a backup "after changes" due ----
// Files that change on their own (random-seed at every boot, logs, ...) are left out by
// CHANGE_IGNORE; the dates are left out too: a file rewritten with the same content is no change.
bool change_ignored(const std::string& rel) {
    if (!included_in_backup(rel, false)) return true;   // never in a backup anyway
    for (auto& p : g_cfg.change_ignore)
        if (fnmatch(p.c_str(), rel.c_str(), FNM_PATHNAME) == 0 ||
            (ends_with(p, "/*") && starts_with(rel, p.substr(0, p.size() - 1)))) return true;   // dir/* : all below
    return false;
}
std::string content_print(const Snapshot& s) {
    Sha256 h;
    for (auto& [rel, e] : s) {
        if (change_ignored(rel)) continue;
        std::string l = rel + "\t" + std::to_string(e.size) + "\t" + e.sha + "\n";
        h.update(l.data(), l.size());
    }
    return h.hex();
}
bool after_change_wanted() {
    if (g_cfg.safe) return false;
    for (auto& t : g_cfg.targets) if (t.enabled && t.after_change) return true;
    return false;
}

bool run_check(bool full, FileSink* sink, State& st, CheckResult& res, bool boot) {
    res = CheckResult();
    res.full = full;
    int64_t t0 = now_s();
    Snapshot prev;
    StoreInfo si;
    bool have_prev = load_snapshot(prev, &si);
    if (!si.note.empty()) log_warn(si.note);
    if (!have_prev && si.valid == 0 && !si.note.empty() && full) {
        log_warn("Both copies of the snapshot are damaged: changes until now can't be judged. "
                 "bz* files and plugin packages are still checked against their own checksums; a new snapshot is taken.");
    }
    Raised r;
    bool changed_state = false;

    Mount m = boot_mount();
    if (!m.found) raise(r, "readonly", "", "The stick is not mounted at " + g_paths.boot + ".");
    else if (m.ro) raise(r, "readonly", "", "The stick is mounted read-only (" + m.dev + ").");
    auto kerr = kernel_errors(m);
    if (!kerr.empty()) {
        int total = (int)kerr.size();
        raise(r, "kernel", "", "The kernel reported " + std::to_string(total) + " error" + (total == 1 ? "" : "s") +
                                   " reading the stick, e.g.: " + trim(kerr[0]));
    } else if (st.alarms.count("kernel")) r.now["kernel"] = st.alarms["kernel"];   // stays until a clean full check

    auto files = list_stick();
    int64_t shift = have_prev ? tz_shift(prev, files) : 0;
    if (shift) log_info("All dates on the stick moved by " + std::to_string(shift / 60) + " min (time zone changed): allowed for.");
    uint64_t total = 0;
    for (auto& [rel, f] : files) total += f.size;

    // files that were there and are needed
    bool had_key = false, has_key = false;
    for (auto& [rel, e] : prev) if (starts_with(rel, "config/") && ends_with(rel, ".key") && rel.find('/', 7) == std::string::npos) had_key = true;
    for (auto& [rel, f] : files) if (starts_with(rel, "config/") && ends_with(rel, ".key") && rel.find('/', 7) == std::string::npos) has_key = true;
    for (auto& [rel, e] : prev)
        if (required(rel) && !files.count(rel)) raise(r, "missing", rel, rel + " is missing from the stick.");
    if (had_key && !has_key) raise(r, "missing", "config/*.key", "The license key file (config/*.key) is missing from the stick.");

    Snapshot next;
    if (!full) {
        // dates and sizes only; a size that changed under an unchanged date is damage
        for (auto& [rel, f] : files) {
            auto it = prev.find(rel);
            if (it == prev.end()) { res.added++; continue; }
            if (f.mtime - shift != it->second.mtime) { res.changed++; continue; }
            if (it->second.fresh) { if (f.size != it->second.size) res.changed++; continue; }
            if (f.size != it->second.size && !st.accepted.count(rel))
                raise(r, "corrupt", rel, rel + " changed its size (" + std::to_string(it->second.size) + " to " + std::to_string(f.size) +
                                             " bytes) without a new date: the stick changed it on its own.");
        }
        for (auto& [rel, e] : prev) if (!files.count(rel)) res.removed++;
        // backups after changes: which content changed since the last full check (files with a new
        // date or size are read; a few small ones, as a rule)
        if (after_change_wanted()) {
            auto changed = [&](int64_t when) { res.content_changed = true; res.newest_change = std::max(res.newest_change, when); };
            for (auto& [rel, f] : files) {
                if (change_ignored(rel)) continue;
                auto it = prev.find(rel);
                if (it == prev.end()) { changed(f.mtime); continue; }
                if (f.mtime - shift == it->second.mtime && f.size == it->second.size) continue;
                if (f.size != it->second.size) { changed(f.mtime); continue; }
                Sha256 h;
                std::string err;
                if (!read_uncached(g_paths.boot + "/" + rel, [&](const char* p, size_t n) { h.update(p, n); }, err)) continue;
                if (h.hex() != it->second.sha) changed(f.mtime);
            }
            for (auto& [rel, e] : prev)   // gone: since the quick check before at the earliest
                if (!files.count(rel) && !change_ignored(rel)) changed(st.last_quick ? st.last_quick : t0);
        }
        // damage found in the content is cleared by a full check only
        for (auto& [k, a] : st.alarms)
            if ((a.kind == "corrupt" || a.kind == "unreadable" || a.kind == "bz" || a.kind == "plg") && !r.now.count(k)) r.now[k] = a;
        if (st.last_full && g_cfg.full.kind != Schedule::OFF && t0 - st.last_full > 2 * g_cfg.full.period_s() + 3600)
            raise(r, "overdue", "", "No full check since " + fmt_time(st.last_full) + ".", true);
        settle(st, r, {"readonly", "kernel", "missing", "corrupt", "unreadable", "bz", "plg", "overdue"}, changed_state);
        write_plain(g_paths.run + "/last_quick", std::to_string(t0) + "\t" + std::to_string(res.changed) + "\t" +
                                                     std::to_string(res.added) + "\t" + std::to_string(res.removed) + "\n");
        st.last_quick = t0;
        res.ran = true;
        if (changed_state) { std::string err; if (!save_state(st, err)) log_error("Can't save the state: " + err); }
        log_debug("Quick check: " + std::to_string(files.size()) + " files, " + std::to_string(res.changed) + " changed, " +
                  std::to_string(res.added) + " new, " + std::to_string(res.removed) + " gone");
        return true;
    }

    // ---- full: every byte ----
    auto plgs = plg_files();
#if UNFLASH_TEST_HOOKS
    // tests: something writes to the stick after the dates were taken, before the files are read
    if (const char* h = getenv("UNFLASH_TEST_AFTER_WALK")) run_cmd({"/bin/sh", "-c", h});
#endif
    std::set<std::string> want_md5;
    for (auto& p : plgs) if (!p.md5.empty()) want_md5.insert(p.rel);
    std::map<std::string, std::string> md5s;
    std::set<std::string> unreadable;
    uint64_t done = 0, direct_bytes = 0;
    double direct_secs = 0;
    for (auto& [rel, f] : files) {
        Sha256 sh;
        Md5 md;
        bool need_md5 = want_md5.count(rel) > 0;
        bool to_sink = sink && sink->wants(rel);
        if (to_sink) sink->begin(rel, f.size, f.mtime);
        std::string err;
        bool eio = false;
        ReadStats rs;
        bool ok = read_uncached(g_paths.boot + "/" + rel, [&](const char* p, size_t n) {
            sh.update(p, n);
            if (need_md5) md.update(p, n);
            if (to_sink) sink->data(p, n);
            done += n;
            progress(done, total);
        }, err, &eio, &rs);
        if (to_sink) sink->end(ok);
        if (rs.direct) { direct_bytes += rs.bytes; direct_secs += rs.seconds; }
        if (!ok) {
            if (errno == ENOENT) continue;   // removed while we read
            unreadable.insert(rel);
            raise(r, "unreadable", rel, "Can't read " + rel + " from the stick: " + err + ".");
            continue;
        }
        Entry e;
        e.size = rs.bytes;
        e.mtime = f.mtime;
        e.sha = sh.hex();
        e.fresh = f.mtime >= (int64_t)time(nullptr) - 2;   // the clock, not UNFLASH_NOW: this is about the file system
        // written while the check ran (dates are taken first; reading takes minutes when a slow upload sets the
        // pace): a change with its new date, not damage; what was read may be from before or after the write,
        // so the next read settles it
        struct stat now_st;
        if (stat((g_paths.boot + "/" + rel).c_str(), &now_st) == 0 &&
            ((int64_t)now_st.st_mtime != f.mtime || (uint64_t)now_st.st_size != f.size)) {
            log_debug(rel + " was written while the check ran");
            e.mtime = now_st.st_mtime;
            e.fresh = true;
        }
        res.now[rel] = e;
        if (need_md5) md5s[rel] = md.hex();
    }

    // ---- compare with the snapshot ----
    for (auto& [rel, e] : res.now) {
        auto it = prev.find(rel);
        if (it == prev.end()) { res.added++; next[rel] = e; continue; }
        const Entry& p = it->second;
        bool same_date = e.mtime - shift == p.mtime;
        bool same = e.size == p.size && e.sha == p.sha;
        if (same) { next[rel] = e; continue; }
        if (!same_date || p.sha.empty() || p.fresh) { res.changed++; next[rel] = e; continue; }
        auto acc = st.accepted.find(rel);
        if (acc != st.accepted.end() && acc->second == e.sha) { res.changed++; next[rel] = e; continue; }
        raise(r, "corrupt", rel, rel + " changed without a new date (" + fmt_time(e.mtime) +
                                     "): the stick changed it on its own.");
        next[rel] = p;   // the snapshot keeps the last good state: a restore must match it
        res.damaged++;
    }
    for (auto& rel : unreadable) if (prev.count(rel)) next[rel] = prev[rel];
    for (auto& [rel, p] : prev) if (!files.count(rel)) res.removed++;

    // ---- bz* against their .sha256 (wherever a file has one next to it) ----
    for (auto& [rel, e] : res.now) {
        if (!ends_with(rel, ".sha256")) continue;
        std::string target = rel.substr(0, rel.size() - 7);
        auto it = res.now.find(target);
        if (it == res.now.end()) continue;
        std::string sum, err;
        if (!read_uncached_all(g_paths.boot + "/" + rel, sum, err)) continue;
        sum = trim(sum).substr(0, 64);
        if (sum.size() != 64) continue;
        auto acc = st.accepted.find(target);
        if (it->second.sha != sum && !(acc != st.accepted.end() && acc->second == it->second.sha)) {
            r.now.erase("corrupt:" + target);
            raise(r, "bz", target, target + " doesn't match " + rel + ": the file is damaged.");
        }
    }
    // ---- plugin packages against their .plg ----
    for (auto& p : plgs) {
        auto it = res.now.find(p.rel);
        if (it == res.now.end()) continue;
        auto acc = st.accepted.find(p.rel);
        if (acc != st.accepted.end() && acc->second == it->second.sha) continue;
        bool bad = !p.sha256.empty() ? it->second.sha != p.sha256 : md5s[p.rel] != p.md5;
        if (bad) {
            r.now.erase("corrupt:" + p.rel);
            raise(r, "plg", p.rel, p.rel + " doesn't match the checksum in " + p.plg + ": the package is damaged and would install broken at the next boot.");
        }
    }

    // ---- the kernel alarm ends with a clean full check after it ----
    bool damage = false;
    for (auto& [k, a] : r.now) if (!a.warning && a.kind != "kernel") damage = true;
    if (kerr.empty() && !damage) r.now.erase("kernel");

    // ---- read speed: a trend of the full checks ----
    // not with a backup: its target takes the data at its own pace (an upload: a fraction of the stick's speed)
    if (!sink && direct_bytes >= (64u << 20) && direct_secs > 0) {
        double mbs = direct_bytes / direct_secs / 1e6;
        std::vector<double> before;
        for (auto& s : st.speeds) before.push_back(s.second);
        double med = median(before);
        st.speeds.push_back({t0, mbs});
        while (st.speeds.size() > 90) st.speeds.erase(st.speeds.begin());
        char b[64];
        snprintf(b, sizeof b, "%.1f MB/s", mbs);
        if (before.size() >= 10 && mbs < med * 0.5) {
            char m2[64];
            snprintf(m2, sizeof m2, "%.1f MB/s", med);
            raise(r, "speed", "", std::string("The stick reads at ") + b + ", less than half its usual " + m2 + ": a sign of a failing stick.", true);
        }
        res.lines.push_back(std::string("read at ") + b);
    } else if (st.alarms.count("speed")) r.now["speed"] = st.alarms["speed"];

    settle(st, r, {"readonly", "kernel", "missing", "corrupt", "unreadable", "bz", "plg", "speed", "overdue"}, changed_state);

    // ---- the snapshot: the first one only from a stick without damage ----
    std::string err;
    bool snap_changed = !have_prev || snapshot_body(next) != snapshot_body(prev);
    if (!have_prev && has_damage_alarm(st))
        log_warn("No snapshot taken yet: the stick has damage. It is taken by the first full check without.");
    else if (snap_changed && !save_snapshot(next, err)) {
        Raised w;
        raise(w, "write", "", "Can't save the snapshot: " + err);
        for (auto& [k, a] : w.now) r.now[k] = a;
        settle(st, r, {"write"}, changed_state);
    } else if (st.alarms.erase("write")) log_info("Resolved: the snapshot is saved again.");

    std::string cp = content_print(next);
    if (cp != st.content) {   // since when: the newest changed file's date (a file gone: now)
        int64_t since = 0;
        for (auto& [rel, e] : next) {
            if (change_ignored(rel)) continue;
            auto it = prev.find(rel);
            if (it == prev.end() || it->second.sha != e.sha || it->second.size != e.size) since = std::max(since, e.mtime - shift);
        }
        for (auto& [rel, p] : prev) if (!next.count(rel) && !change_ignored(rel)) since = t0;
        st.content = cp;
        st.content_since = since ? std::min(since, t0) : t0;
    }
    st.last_full = t0;
    st.files = res.now.size();
    st.bytes = done;
    if (!has_damage_alarm(st)) st.last_full_ok = t0;
    std::string summary = std::to_string(res.now.size()) + " files, " + fmt_bytes(done) + ": " +
                          (res.damaged || !unreadable.empty() ? std::to_string(res.damaged + unreadable.size()) + " damaged, " : "") +
                          std::to_string(res.changed) + " changed, " + std::to_string(res.added) + " new, " + std::to_string(res.removed) + " gone";
    for (auto& l : res.lines) summary += ", " + l;
    st.last_full_result = summary;
    if (!save_state(st, err)) log_error("Can't save the state: " + err);
    log_info(std::string(boot ? "Full check after boot: " : "Full check: ") + summary + (has_damage_alarm(st) ? " - DAMAGE FOUND" : ""));
    persist_log();
    res.ran = true;
    return true;
}
