// Backups to local targets: built in one pass with the full check, read back before they count,
// pruned only while the stick is fine, verified again on their own schedule. Restoring single files
// from a backup or (bz*) from the official Unraid release.
#include "unflash.h"
#include "zip.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <cstdlib>
#include <unistd.h>

static const std::string MANIFEST = "config/plugins/unflash/manifest.txt";

// ---- targets -------------------------------------------------------------------------------------------
// local: the share, disk or pool must be mounted (array started); network: whether it's reachable shows
// when it's used (the page asks often, and must not start rclone for it)
bool target_available(const Target& t, std::string& why) {
    if (t.type != "local") return true;
    return place_of(t)->available(why);
}

static int64_t name_time(const std::string& n, const std::string& server) {
    std::string pre = "unflash-" + server + "-";
    if (!starts_with(n, pre) || !ends_with(n, ".zip") || n.size() != pre.size() + 19) return 0;
    std::string d = n.substr(pre.size(), 15);   // YYYYMMDD-HHMMSS
    struct tm tm{};
    if (sscanf(d.c_str(), "%4d%2d%2d-%2d%2d%2d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 6) return 0;
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    tm.tm_isdst = -1;
    return (int64_t)mktime(&tm);
}

std::vector<Version> list_versions(Place& pl, std::string* err) {
    std::vector<Version> v;
    std::map<std::string, uint64_t> names;
    std::string e;
    if (!pl.list(names, e)) { if (err) *err = e; return v; }
    std::string server = server_name();
    for (auto& [n, size] : names) {
        int64_t tm = name_time(n, server);
        if (!tm) continue;
        Version x;
        x.name = n;
        x.time = tm;
        x.size = size;
        x.status = names.count(n + ".damaged") ? Version::DAMAGED : names.count(n + ".sha256") ? Version::OK : Version::UNVERIFIED;
        v.push_back(x);
    }
    std::sort(v.begin(), v.end(), [](const Version& a, const Version& b) { return a.time > b.time; });
    return v;
}

std::vector<Version> list_versions(const Target& t, std::string* err) { return list_versions(*place_of(t), err); }

// the SHA-256 of a file as the target has it (network: downloaded, decrypted where encrypted)
static bool hash_in(Place& pl, const std::string& name, std::string& hex, std::string& err, uint64_t total = 0) {
    Sha256 s;
    uint64_t done = 0, last = 0;
    bool ok = pl.read(name, 0, 0, [&](const char* p, size_t n) {
        s.update(p, n);
        done += n;
        if (total && done - last >= (64u << 20)) { progress(done, total); last = done; }
    }, err);
    if (!ok) return false;
    hex = s.hex();
    return true;
}

static std::string read_small(Place& pl, const std::string& name) {
    std::string out, err;
    if (!pl.read(name, 0, 0, [&](const char* p, size_t n) { if (out.size() < 4096) out.append(p, n); }, err)) return "";
    return out;
}

static std::string tname(const Target& t, Place& pl) { return t.name.empty() ? pl.where() : t.name; }

// ---- retention ------------------------------------------------------------------------------------------
// keep the newest KEEP good versions, the newest of each of the last MONTHLY months and the pinned
// one; damaged versions don't count, and go once they are older than everything kept
static void prune(const Target& t, Place& pl, State& st) {
    if (has_damage_alarm(st) || g_cfg.safe) { log_info("Nothing pruned on " + pl.where() + " while there is an alarm."); return; }
    std::string err;
    auto vs = list_versions(pl, &err);
    if (!err.empty()) { log_warn("Can't list " + pl.where() + " for pruning: " + err); return; }
    std::set<std::string> keep;
    int good = 0;
    for (auto& v : vs) if (v.status != Version::DAMAGED && good < t.keep) { keep.insert(v.name); good++; }
    time_t now = (time_t)now_s();
    struct tm cur;
    localtime_r(&now, &cur);
    for (int m = 0; m < t.monthly; m++) {
        int y = cur.tm_year, mo = cur.tm_mon - m;
        while (mo < 0) { mo += 12; y--; }
        for (auto& v : vs) {
            time_t vt = (time_t)v.time;
            struct tm tm;
            localtime_r(&vt, &tm);
            if (v.status != Version::DAMAGED && tm.tm_year == y && tm.tm_mon == mo) { keep.insert(v.name); break; }
        }
    }
    if (st.pinned.count(t.id)) keep.insert(st.pinned[t.id]);
    int64_t oldest = INT64_MAX;
    for (auto& v : vs) if (keep.count(v.name)) oldest = std::min(oldest, v.time);
    for (auto& v : vs) {
        if (keep.count(v.name) || (v.status == Version::DAMAGED && v.time >= oldest)) continue;
        if (pl.remove(v.name)) log_info("Pruned " + v.name + " on " + pl.where());
        else log_warn("Can't delete " + v.name + " on " + pl.where());
        pl.remove(v.name + ".sha256");
        pl.remove(v.name + ".damaged");
    }
}

static void remember(const Target& t, Place& pl, State& st) {
    std::string err;
    auto vs = list_versions(pl, &err);
    if (!err.empty()) return;   // can't list: the page keeps what it knew
    std::map<std::string, int> full;   // what's known about each one's bz* stays (a listing doesn't tell)
    for (auto& v : st.targets[t.id].versions) full[v.name] = v.full;
    for (auto& v : vs) if (full.count(v.name)) v.full = full[v.name];
    st.targets[t.id].versions = vs;
}

static void result(const Target& t, Place& pl, State& st, bool ok, const std::string& text) {
    auto& ts = st.targets[t.id];
    ts.last_try = now_s();
    ts.ok = ok;
    ts.last_result = text;
    if (ok) ts.last_ok = ts.last_try;
    (ok ? log_info : log_error)(tname(t, pl) + ": " + text);
    if (!ok && g_cfg.notify_warnings) notify(WARNING, "backup to " + tname(t, pl) + " failed", text);
}

// ---- the manifest: every file's checksum (bz* too, when they're left out), for verifying and restoring ----
struct ManLine { std::string sha; uint64_t size; int64_t mtime; };
static std::string manifest(const Target& t, const std::map<std::string, ManLine>& files, int64_t created) {
    std::string man = "# Unflash manifest: sha256, size, date, path\n# server " + server_name() + "\n# unraid " + os_version() +
                      "\n# created " + fmt_time(created) + "\n# bz files " + (t.skip_bz ? "left out" : "included") + "\n";
    for (auto& [rel, e] : files) man += e.sha + "\t" + std::to_string(e.size) + "\t" + std::to_string(e.mtime) + "\t" + esc_field(rel) + "\n";
    return man;
}
static bool in_manifest(const Target& t, const std::string& rel) {
    return included_in_backup(rel, t.skip_bz) || (t.skip_bz && rel.find('/') == std::string::npos && starts_with(rel, "bz"));
}

// network: the zip's exact size, announced before the upload (from the stick as it is now; the zip's
// comment takes up what the files change while they are read, up to SLACK either way)
static const uint64_t SLACK = 32 << 10;
static uint64_t announced_size(const Target& t) {
    std::vector<std::pair<std::string, uint64_t>> files;
    std::map<std::string, ManLine> man;
    for (auto& [rel, f] : stick_files()) {
        if (included_in_backup(rel, t.skip_bz)) files.push_back({rel, f.first});
        if (in_manifest(t, rel)) man[rel] = {std::string(64, '0'), f.first, f.second};
    }
    files.push_back({MANIFEST, manifest(t, man, now_s()).size()});
    return zip_stored_size(files) + SLACK;
}

// ---- one backup ---------------------------------------------------------------------------------------
bool run_backup(const Target& t, State& st) {
    std::string why, err;
    auto pl = place_of(t);
    if (g_cfg.safe) { result(t, *pl, st, false, "Backups are paused: " + g_cfg.safe_reason); return false; }
    if (!pl->available(why)) { result(t, *pl, st, false, "Not backed up: " + why); save_state(st, err); return false; }
    if (!pl->prepare(err)) { result(t, *pl, st, false, "Not backed up: " + err); save_state(st, err); return false; }
    // what an interrupted backup left (power cut, killed): never a version, only space
    std::map<std::string, uint64_t> files;
    std::string le;
    if (pl->list(files, le))
        for (auto& [n, sz] : files)
            if (starts_with(n, ".partial-unflash-") && pl->remove(n)) log_info("Removed " + n + ", left by an interrupted backup, on " + pl->where());
    uint64_t need = included_bytes(t) + (64u << 20);
    int64_t free = pl->free_bytes();
    if (free >= 0 && (uint64_t)free < need) {
        result(t, *pl, st, false, "Not backed up: " + fmt_bytes((uint64_t)free) + " free on the target, about " + fmt_bytes(need) + " needed");
        save_state(st, err);
        return false;
    }
    time_t now = (time_t)now_s();
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    std::string name = "unflash-" + server_name() + "-" + stamp + ".zip", tmp = ".partial-" + name;
    uint64_t exact = pl->local() ? 0 : announced_size(t);
    int fd = pl->create(tmp, exact, err);
    if (fd < 0) { result(t, *pl, st, false, "Not backed up: " + err); save_state(st, err); return false; }

    ZipWriter zw(fd, t.skip_bz);
    if (!pl->local()) zw.stored_all(exact);
    CheckResult res;
    run_check(true, &zw, st, res);
    bool created = false;
    auto drop = [&](const std::string& text) {
        std::string e;
        if (!created) pl->finish_create(false, e);
        pl->remove(tmp);
        result(t, *pl, st, false, text);
        remember(t, *pl, st);
        if (!save_state(st, e)) log_error("Can't save the state: " + e);
        return false;
    };
    if (has_damage_alarm(st)) {
        // the newest good backup stays until released on the page
        if (!st.pinned.count(t.id))
            for (auto& v : list_versions(*pl)) if (v.status == Version::OK) { st.pinned[t.id] = v.name; break; }
        return drop("Not backed up: the check found damage on the stick. Existing backups are kept" +
                    (st.pinned.count(t.id) ? ", " + st.pinned[t.id] + " is marked as the last good one." : "."));
    }
    std::map<std::string, ManLine> man;
    for (auto& [rel, e] : res.now) if (in_manifest(t, rel)) man[rel] = {e.sha, e.size, e.mtime};
    zw.add(MANIFEST, manifest(t, man, now_s()), now_s());
    if (!zw.finish() || zw.failed()) return drop("Not backed up: " + zw.error());
    created = true;
    if (!pl->finish_create(true, err)) return drop("Not backed up: " + err);
    // read back from the target before it counts
    std::string want = zw.sha256(), got;
    if (!hash_in(*pl, tmp, got, err, zw.size()) || got != want)
        return drop("Not backed up: the backup read back from the target doesn't match what was written" + (err.empty() ? "" : " (" + err + ")"));
    if (!pl->rename_to(tmp, name, err)) return drop("Not backed up: can't name " + name + ": " + err);
    if (!pl->put_small(name + ".sha256", want + "  " + name + "\n", err)) log_warn(name + ": can't write its checksum file (" + err + "); the next verify writes it");
    st.targets[t.id].content = st.content;   // what it holds: the content the check in this backup read
    result(t, *pl, st, true, "Backed up and read back: " + name + ", " + fmt_bytes(zw.size()));
    if (g_cfg.notify_backups) notify(NORMAL, "backed up", name + " on " + tname(t, *pl));
    prune(t, *pl, st);
    remember(t, *pl, st);
    for (auto& v : st.targets[t.id].versions) if (v.name == name) v.full = t.skip_bz ? 0 : 1;
    if (!save_state(st, err)) log_error("Can't save the state: " + err);
    return true;
}

// ---- verify: the stored versions checked again ----------------------------------------------------------
// a local version whose checksum file is missing or doesn't match is opened and every file in it checked
// against its CRC and the manifest; if that holds, only the checksum file was wrong
static bool deep_check(Place& pl, const Version& v, std::string& err) {
    PlaceSource src(&pl, v.name, v.size);
    ZipReader z;
    if (!z.open(&src, err)) return false;
    const ZipEntry* m = z.find(MANIFEST);
    if (!m) { err = "no manifest"; return false; }
    std::string man;
    if (!z.extract_all(*m, man, err)) return false;
    std::map<std::string, std::string> sums;
    for (auto& line : split(man, '\n')) {
        if (line.empty() || line[0] == '#') continue;
        auto f = split(line, '\t');
        if (f.size() == 4) sums[unesc_field(f[3])] = f[0];
    }
    for (auto& e : z.entries()) {
        if (e.name == MANIFEST) continue;
        Sha256 s;
        if (!z.extract(e, [&](const char* p, size_t n) { s.update(p, n); }, err)) return false;
        auto it = sums.find(e.name);
        if (it == sums.end() || it->second != s.hex()) { err = e.name + " doesn't match the manifest"; return false; }
    }
    return true;
}

// a verify that couldn't run through: apart from the backup's result
static void not_verified(const Target& t, Place& pl, State& st, const std::string& text) {
    auto& ts = st.targets[t.id];
    ts.verify_ok = false;
    ts.verify_result = text;
    log_error(tname(t, pl) + ": " + text);
    if (g_cfg.notify_warnings) notify(WARNING, "verify on " + tname(t, pl) + " failed", text);
}

bool run_verify(const Target& t, State& st) {
    std::string why, err;
    auto pl = place_of(t);
    if (!pl->available(why)) { not_verified(t, *pl, st, "Not verified: " + why); save_state(st, err); return false; }
    auto vs = list_versions(*pl, &err);
    if (!err.empty()) { not_verified(t, *pl, st, "Not verified: " + err); save_state(st, err); return false; }
    int ok = 0, bad = 0;
    uint64_t total = 0, done = 0;
    for (auto& v : vs) if (v.status != Version::DAMAGED) total += v.size;
    for (auto& v : vs) {
        if (v.status == Version::DAMAGED) { bad++; continue; }
        std::string sum = trim(read_small(*pl, v.name + ".sha256")).substr(0, 64), got, e2;
        bool read_ok = hash_in(*pl, v.name, got, e2, 0);
        done += v.size;
        if (total) progress(done, total);
        bool good = read_ok && got == sum;
        if (!good) {
            std::string e3 = read_ok ? "its checksum doesn't match" : e2;
            // local: the zip itself tells whether only the checksum file was wrong
            if (read_ok && pl->local() && deep_check(*pl, v, e3)) {
                good = true;
                pl->put_small(v.name + ".sha256", got + "  " + v.name + "\n", e2);
                log_info(v.name + ": its checksum file was wrong or missing; the backup itself is fine (rewritten)");
            } else if (!read_ok && !pl->local()) {
                // can't download it: the connection, not the backup; it's tried again next time
                not_verified(t, *pl, st, "Not verified: " + v.name + ": " + e2);
                remember(t, *pl, st);
                save_state(st, err);
                return false;
            } else {
                pl->put_small(v.name + ".damaged", fmt_time(now_s()) + " " + e3 + "\n", e2);
                log_error(v.name + " on " + pl->where() + " is damaged (" + e3 + "): it won't be offered for restoring.");
                if (g_cfg.notify_warnings) notify(WARNING, "a backup is damaged", v.name + " on " + tname(t, *pl) + ": " + e3 + ". The next backup replaces it.");
            }
        }
        (good ? ok : bad)++;
    }
    auto& ts = st.targets[t.id];
    ts.last_verify = now_s();
    ts.verify_ok = true;   // it got through: an earlier one that couldn't (target gone, connection) is over
    ts.verify_result.clear();
    log_info("Verified " + pl->where() + ": " + std::to_string(ok) + " fine" + (bad ? ", " + std::to_string(bad) + " damaged" : ""));
    remember(t, *pl, st);
    if (!save_state(st, err)) log_error("Can't save the state: " + err);
    return bad == 0;
}

// ---- download: a version to stdout (the page's Download link; network: decrypted where encrypted) -------
bool download(const Target& t, const std::string& name, std::string& err) {
    auto pl = place_of(t);
    std::string why;
    if (!pl->available(why)) { err = why; return false; }
    bool wok = true;
    bool ok = pl->read(name, 0, 0, [&](const char* p, size_t n) {
        while (wok && n > 0) {
            ssize_t w = write(1, p, n);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) { wok = false; break; }
            p += w;
            n -= w;
        }
    }, err);
    return ok && wok;
}

// the SHA-256 of a local file as it is on its disk
static bool hash_file(const std::string& path, std::string& hex, std::string& err) {
    Sha256 s;
    if (!read_uncached(path, [&](const char* p, size_t n) { s.update(p, n); }, err)) return false;
    hex = s.hex();
    return true;
}

// ---- restoring one file -------------------------------------------------------------------------------
// writes NAME.new on the stick, checks it read back, keeps the old one as NAME.corrupt
static bool put_back(const std::string& rel, const std::function<bool(const std::function<void(const char*, size_t)>&, std::string&)>& produce,
                     const std::string& want_sha, std::string& msg) {
    std::string path = g_paths.boot + "/" + rel, tmp = path + ".new", err;
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) { msg = tmp + ": " + strerror(errno); return false; }
    Sha256 s;
    bool wok = true;
    bool ok = produce([&](const char* p, size_t n) {
        s.update(p, n);
        if (wok && write(fd, p, n) != (ssize_t)n) wok = false;
    }, err);
    ok = ok && wok && fsync(fd) == 0;
    close(fd);
    std::string sha = s.hex(), back;
    if (!ok || (!want_sha.empty() && sha != want_sha)) {
        unlink(tmp.c_str());
        msg = !ok ? "can't write " + tmp + (err.empty() ? "" : ": " + err) : "the source doesn't have the good version of " + rel;
        return false;
    }
    if (!hash_file(tmp, back, err) || back != sha) { unlink(tmp.c_str()); msg = "the stick did not keep the restored " + rel; return false; }
    if (exists(path)) {
        unlink((path + ".corrupt").c_str());
        if (rename(path.c_str(), (path + ".corrupt").c_str()) != 0) { unlink(tmp.c_str()); msg = "can't rename " + path; return false; }
    }
    if (rename(tmp.c_str(), path.c_str()) != 0) { msg = "can't rename " + tmp; return false; }
    return true;
}

// the good checksum of a file: the snapshot's (the last good state), for bz* their .sha256
static std::string good_sha(const std::string& rel) {
    std::string sum, err;
    if (read_uncached_all(g_paths.boot + "/" + rel + ".sha256", sum, err) && trim(sum).size() >= 64) return trim(sum).substr(0, 64);
    Snapshot s;
    if (load_snapshot(s) && s.count(rel)) return s[rel].sha;
    return "";
}

static bool from_backups(const std::string& rel, const std::string& want, std::string& msg) {
    for (auto& t : g_cfg.targets) {
        auto pl = place_of(t);
        std::string why;
        if (!pl->available(why)) continue;
        for (auto& v : list_versions(*pl)) {
            if (v.status == Version::DAMAGED) continue;
            PlaceSource src(pl.get(), v.name, v.size);
            ZipReader z;
            std::string err, man;
            if (!z.open(&src, err)) continue;
            const ZipEntry* e = z.find(rel);
            if (!e) continue;
            if (!want.empty()) {
                const ZipEntry* m = z.find(MANIFEST);
                if (!m || !z.extract_all(*m, man, err)) continue;
                bool match = false;
                for (auto& line : split(man, '\n')) {
                    auto f = split(line, '\t');
                    if (f.size() == 4 && unesc_field(f[3]) == rel && f[0] == want) match = true;
                }
                if (!match) continue;
            }
            if (put_back(rel, [&](auto sink, std::string& er) { return z.extract(*e, sink, er); }, want, msg)) {
                msg = "Restored " + rel + " from " + v.name + " on " + pl->where() + ".";
                return true;
            }
        }
    }
    if (msg.empty()) msg = "No backup holds the good version of " + rel + ".";
    return false;
}

// bz* from the official release zip of the installed Unraid version (releases.unraid.net)
static bool from_official(const std::string& rel, const std::string& want, std::string& msg) {
    if (rel.find('/') != std::string::npos || !starts_with(rel, "bz")) { msg = "Only the system files (bz*) come from the Unraid release."; return false; }
    std::string ver = os_version();
    if (ver.empty()) { msg = "The installed Unraid version is unknown."; return false; }
    std::string json;
    if (run_cmd({"/usr/bin/curl", "-fsSL", "--max-time", "60", "https://releases.unraid.net/json"}, &json, 90) != 0) {
        msg = "Can't reach releases.unraid.net.";
        return false;
    }
    // the release's entry: "version": "7.4.1", then its "url" and "sha256"
    size_t at = json.find("\"version\": \"" + ver + "\"");
    if (at == std::string::npos) at = json.find("\"version\":\"" + ver + "\"");
    if (at == std::string::npos) { msg = "Unraid " + ver + " isn't listed on releases.unraid.net."; return false; }
    size_t end = json.find('}', at);
    std::string blk = json.substr(at, end - at);
    auto field = [&](const std::string& k) {
        size_t a = blk.find("\"" + k + "\"");
        if (a == std::string::npos) return std::string();
        a = blk.find('"', blk.find(':', a) + 1);
        size_t b = blk.find('"', a + 1);
        return blk.substr(a + 1, b - a - 1);
    };
    std::string url = field("url"), sha = field("sha256");
    if (url.empty() || sha.size() != 64) { msg = "The release entry for " + ver + " has no download."; return false; }
    // the zip (about 1.3 GB) goes to a target if one is mounted, otherwise to RAM
    std::string dir = "/tmp", why;
    for (auto& t : g_cfg.targets) {
        if (t.type != "local") continue;
        auto pl = place_of(t);
        std::string e;
        if (pl->available(why) && pl->prepare(e)) { dir = pl->where(); break; }
    }
    if (dir == "/tmp") {
        std::string mi;
        uint64_t avail_kb = 0;
        if (read_file("/proc/meminfo", mi))
            for (auto& line : split(mi, '\n'))
                if (starts_with(line, "MemAvailable:")) avail_kb = strtoull(line.c_str() + 13, nullptr, 10);
        if (avail_kb < (3ull << 20)) { msg = "No target is mounted and there isn't enough free RAM for the Unraid zip (about 1.3 GB)."; return false; }
    }
    std::string zip = dir + "/.unflash-unraid-" + ver + ".zip", out;
    log_info("Downloading Unraid " + ver + " to " + zip);
    int rc = run_cmd({"/usr/bin/curl", "-fsSL", "--max-time", "3600", "-o", zip, url}, &out, 3700);
    std::string got, err;
    bool ok = rc == 0 && hash_file(zip, got, err) && got == sha;
    if (!ok) { unlink(zip.c_str()); msg = rc ? "Download failed: " + trim(out) : "The downloaded zip doesn't match Unraid's checksum."; return false; }
    ZipReader z;
    const ZipEntry* e = nullptr;
    if (z.open(zip, err)) e = z.find(rel);
    if (!e) { unlink(zip.c_str()); msg = rel + " isn't in the Unraid " + ver + " zip."; return false; }
    ok = put_back(rel, [&](auto sink, std::string& er) { return z.extract(*e, sink, er); }, want, msg);
    unlink(zip.c_str());
    if (ok) msg = "Restored " + rel + " from the official Unraid " + ver + " release.";
    return ok;
}

bool restore_file(const std::string& rel, const std::string& source, State& st, std::string& msg) {
    if (rel.empty() || rel.find("..") != std::string::npos || rel[0] == '/') { msg = "Not a file on the stick."; return false; }
    std::string want = good_sha(rel);
    bool ok = source == "official" ? from_official(rel, want, msg) : from_backups(rel, want, msg);
    if (!ok) { log_error("Restore of " + rel + " failed: " + msg); return false; }
    // the file is good again: into the snapshot, its alarms resolved
    Snapshot s;
    StoreInfo si;
    bool have = load_snapshot(s, &si);
    struct stat stt;
    if (have && stat((g_paths.boot + "/" + rel).c_str(), &stt) == 0) {
        std::string sha, err;
        if (hash_file(g_paths.boot + "/" + rel, sha, err)) {
            s[rel] = {(uint64_t)stt.st_size, (int64_t)stt.st_mtime, sha};
            save_snapshot(s, err);
        }
    }
    for (auto it = st.alarms.begin(); it != st.alarms.end();)
        if (it->second.path == rel) it = st.alarms.erase(it); else ++it;
    std::string err;
    save_state(st, err);
    if (starts_with(rel, "bz") && rel.find('/') == std::string::npos && !ends_with(rel, ".sha256")) msg += " It takes effect at the next reboot.";
    msg += " The damaged file was kept as " + rel + ".corrupt.";
    log_info(msg);
    return true;
}
