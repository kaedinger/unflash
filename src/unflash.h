// Unflash - checks the Unraid boot stick for silent corruption and backs it up.
// One program, run by cron and by the settings page; nothing stays resident.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#ifndef UNFLASH_VERSION
#define UNFLASH_VERSION "dev"
#endif
#ifndef UNFLASH_TEST_HOOKS
#define UNFLASH_TEST_HOOKS 1
#endif

// ---- paths (test hooks can move them) --------------------------------------------------
struct Paths {
    std::string boot;       // /boot
    std::string data;       // /boot/config/plugins/unflash
    std::string run;        // /var/run/unflash
    std::string log;        // /var/log/unflash.log
    std::string defaults;   // unflash.cfg.default
    std::string syslog;     // /var/log/syslog
    std::string mounts;     // /proc/mounts
    std::string notify;     // Unraid's notify script
    std::string update_cron;
    std::string crontab;    // /etc/cron.d/root: the live table update_cron writes
    std::string os_version; // /etc/unraid-version
    std::string mnt;        // /mnt
    std::string exec_dir;   // /tmp/unflash: rclone unpacked for a run (/var/run is noexec on Unraid)
    std::string cfg() const { return data + "/unflash.cfg"; }
};
extern Paths g_paths;
void init_paths();

// ---- log (also the page's Activity Log; persisted to the stick, see history.cpp) -----------
void log_debug(const std::string& m);
void log_info(const std::string& m);
void log_warn(const std::string& m);
void log_error(const std::string& m);
extern bool g_debug;
extern bool g_quiet;   // no copy to stderr (cron)

// ---- util ------------------------------------------------------------------------------
int64_t now_s();
std::string fmt_time(int64_t t);   // 2026-12-28 14:05:00
std::string fmt_bytes(uint64_t n);
std::string json_str(const std::string& s);
std::string trim(const std::string& s);
std::vector<std::string> split(const std::string& s, char sep);
bool starts_with(const std::string& s, const std::string& p);
bool ends_with(const std::string& s, const std::string& p);
std::string esc_field(const std::string& s);     // tabs, newlines, backslashes escaped
std::string unesc_field(const std::string& s);
bool read_file(const std::string& path, std::string& out);
bool write_plain(const std::string& path, const std::string& content);   // RAM files only
bool mkdirs(const std::string& path);
bool is_dir(const std::string& p);
bool exists(const std::string& p);
std::string server_name();
std::string os_version();   // "7.4.1" or ""
int run_cmd(const std::vector<std::string>& argv, std::string* out = nullptr, int timeout_s = 0);
void lower_priority();      // nice 19, best-effort I/O class, lowest priority (as Unraid's flash backup)

// ---- hashing -----------------------------------------------------------------------------
struct Sha256 {
    Sha256();
    void update(const void* data, size_t len);
    std::string hex();   // finishes
  private:
    uint32_t h[8];
    uint8_t buf[64];
    uint64_t len = 0;
    size_t fill = 0;
    void block(const uint8_t* p);
};
struct Md5 {
    Md5();
    void update(const void* data, size_t len);
    std::string hex();
  private:
    uint32_t h[4];
    uint8_t buf[64];
    uint64_t len = 0;
    size_t fill = 0;
    void block(const uint8_t* p);
};
std::string sha256_hex(const std::string& data);

// ---- reading the stick, not the page cache ------------------------------------------------
// Reads a whole file, O_DIRECT where the file system allows it, otherwise after dropping the
// file's cached pages. *eio is set on a read error. Returns false on any error.
struct ReadStats { uint64_t bytes = 0; double seconds = 0; bool direct = false; };
bool read_uncached(const std::string& path, const std::function<void(const char*, size_t)>& sink,
                   std::string& err, bool* eio = nullptr, ReadStats* st = nullptr);
bool read_uncached_all(const std::string& path, std::string& out, std::string& err);
// writes NAME.new, fsyncs, reads it back from the device, compares, renames over NAME
bool write_verified(const std::string& path, const std::string& content, std::string& err);

// ---- self-checked files on the stick, two generations (store.cpp) --------------------------
struct StoreInfo { uint64_t gen = 0; int valid = 0; bool repaired = false; std::string note; };
bool store_read(const std::string& name, std::string& body, StoreInfo* info = nullptr);
extern bool g_page_read;   // the page asks: cached reads, no repairs (nothing written)
bool store_write(const std::string& name, const std::string& body, std::string& err);

// ---- settings (config.cpp) -------------------------------------------------------------------
struct Schedule {
    enum Kind { OFF, HOURLY, EVERY, DAILY, WEEKLY, MONTHLY } kind = OFF;
    int every = 0, minute = 0, hour = 0, wday = 0, mday = 1;
    std::string cron() const;        // "" for OFF
    std::string text() const;        // normalised setting value
    int64_t period_s() const;        // for "overdue" warnings
    int64_t last_due(int64_t t) const; // the newest time at or before t cron starts it (local time); 0 if none
};
bool parse_schedule(const std::string& v, Schedule& s, bool allow_hourly);

struct Target {
    int id = 0;
    bool enabled = true;
    std::string name, type = "local", path;   // local: a folder below /mnt; network: the folder there
    // network targets (passwords and keys are secrets, not settings)
    std::string host, user, url, vendor, domain, hostkey;
    int port = 0;
    bool encrypt = false;
    Schedule backup, verify;
    int keep = 7, monthly = 6;
    bool skip_bz = false;
    bool after_change = false;  // also backed up when the quick check finds changed content
};
struct Config {
    Schedule quick, full;
    bool notify_warnings = true, notify_backups = false;
    std::string log_level = "info";
    std::vector<std::string> change_ignore;   // patterns: changes there make no backup due
    std::vector<Target> targets;
    bool safe = false;          // settings damaged: backups paused, nothing deleted
    std::string safe_reason;
    std::map<std::string, std::string> values;   // as in effect, for the page
};
extern Config g_cfg;
bool load_config(std::vector<std::string>& warnings);
bool check_config_text(const std::string& text, Config& out, std::vector<std::string>& warnings);
std::string config_text(const std::map<std::string, std::string>& values);   // with its checksum line
const Target* find_target(int id);

// ---- snapshot and state (state.cpp) -------------------------------------------------------
struct Entry {
    uint64_t size = 0;
    int64_t mtime = 0;
    std::string sha;     // hex; "" = not read (quick check)
    // written less than 3 s before it was read: a later write in the same 2 s may keep the date (FAT
    // dates have 2 s steps), so until it is read again a change under the same date is no damage
    bool fresh = false;
};
using Snapshot = std::map<std::string, Entry>;   // path relative to the stick
std::string snapshot_body(const Snapshot& s);
bool parse_snapshot(const std::string& body, Snapshot& s);

struct Alarm {
    std::string key, kind, path, text;
    int64_t first = 0, notified = 0;
    bool warning = false;   // a warning, not an alarm (speed, overdue)
};
struct Version {
    std::string name;   // unflash-SERVER-YYYYMMDD-HHMMSS.zip
    int64_t time = 0;
    uint64_t size = 0;
    enum { UNVERIFIED, OK, DAMAGED } status = UNVERIFIED;
    int full = -1;   // holds bz* (a whole stick): 1, 0, -1 unknown (made before this was recorded)
};
struct TargetState {
    int64_t last_try = 0, last_ok = 0, last_verify = 0;
    std::string last_result;   // of the last backup; "" = fine
    bool ok = true;
    bool verify_ok = true;     // verify apart: it's no backup try (missed backups, the pause after a failure)
    std::string verify_result;
    std::string content;             // the stick's content print at its last backup
    std::vector<Version> versions;   // as last listed: the page never lists a target itself (no disk spun up)
};
struct State {
    std::map<std::string, Alarm> alarms;
    std::map<std::string, std::string> accepted;   // path -> sha accepted against .sha256/.plg
    std::vector<std::pair<int64_t, double>> speeds; // full checks: time, MB/s
    std::map<int, std::string> pinned;             // target -> "last good before the alarm"
    std::map<int, TargetState> targets;
    int64_t last_quick = 0, last_full = 0, last_full_ok = 0;
    uint64_t files = 0, bytes = 0;
    std::string last_full_result;
    std::string content;             // print of the content at the last full check (not dates, not ignored files)
    int64_t content_since = 0;       // when that print last changed
};
bool load_state(State& st, std::string& note);
bool save_state(const State& st, std::string& err);
bool load_snapshot(Snapshot& s, StoreInfo* info = nullptr);
bool save_snapshot(const Snapshot& s, std::string& err);
bool has_damage_alarm(const State& st);

// ---- the stick: walking and checking (check.cpp) ------------------------------------------------
// Files Unflash itself keeps on the stick and checks on their own (not part of the snapshot)
bool own_file(const std::string& rel);
// A sink sees every file's bytes while the full check reads it (the backup's zip writer)
struct FileSink {
    virtual ~FileSink() {}
    virtual bool wants(const std::string& rel) = 0;
    virtual void begin(const std::string& rel, uint64_t size, int64_t mtime) = 0;
    virtual void data(const char* p, size_t n) = 0;
    virtual void end(bool ok) = 0;
};
struct CheckResult {
    bool full = false, ran = false;
    int changed = 0, added = 0, removed = 0, damaged = 0;
    bool content_changed = false;   // quick: content changed since the last full check (ignored files left out)
    int64_t newest_change = 0;      // ... the newest such change
    Snapshot now;                // full: every file with its checksum
    std::vector<std::string> lines;   // what the run found, for the log
};
bool run_check(bool full, FileSink* sink, State& st, CheckResult& res, bool boot = false);
bool change_ignored(const std::string& rel);
std::string content_print(const Snapshot& s);
bool after_change_wanted();
uint64_t included_bytes(const Target& t);
std::map<std::string, std::pair<uint64_t, int64_t>> stick_files();   // path -> size, date

// ---- where a target's backups are: a local folder or an rclone remote (place.cpp) ----------------
struct Place {
    virtual ~Place() {}
    virtual std::string where() = 0;               // for messages
    virtual bool local() = 0;
    virtual bool available(std::string& why) = 0;  // local: mounted; network: rclone and its configuration ready
    virtual bool prepare(std::string& err) = 0;    // the folder exists and takes files
    virtual int64_t free_bytes() = 0;              // -1: unknown
    virtual bool list(std::map<std::string, uint64_t>& files, std::string& err) = 0;   // name -> size; none yet: empty
    // n bytes from off (0, 0: the whole file, from the device)
    virtual bool read(const std::string& name, uint64_t off, uint64_t n, const std::function<void(const char*, size_t)>& sink, std::string& err) = 0;
    virtual bool put_small(const std::string& name, const std::string& content, std::string& err) = 0;
    virtual bool remove(const std::string& name) = 0;
    virtual bool rename_to(const std::string& from, const std::string& to, std::string& err) = 0;
    // a new file of this size (network: exactly), written to the returned fd, then finish_create
    virtual int create(const std::string& name, uint64_t size, std::string& err) = 0;
    virtual bool finish_create(bool keep, std::string& err) = 0;
};
std::unique_ptr<Place> place_of(const Target& t);
bool test_place(const Target& t, std::string& msg);
std::string rclone_plain(const std::string& rclone_stderr);
bool rclone_obscure(const std::string& clear, std::string& out, std::string& err);
bool rclone_section(const Target& t, std::string& conf, std::string& base, std::string& err);
std::string rclone_zip_path();
std::string target_where(const Target& t);
// secrets: per target PASS, KEY (sftp), CRYPT (encryption), CUSTOM (a pasted rclone remote)
std::string secret(int id, const std::string& field);
std::map<int, std::map<std::string, std::string>> all_secrets();
void use_secrets(const std::map<int, std::map<std::string, std::string>>& s);   // for this run only
bool save_secrets(const std::map<int, std::map<std::string, std::string>>& s, std::string& err);

// ---- backups (backup.cpp, zip.cpp) -------------------------------------------------------
std::vector<Version> list_versions(const Target& t, std::string* err = nullptr);
std::vector<Version> list_versions(Place& p, std::string* err = nullptr);
bool target_available(const Target& t, std::string& why);   // local: mounted; network: always (shows when used)
bool download(const Target& t, const std::string& name, std::string& err);   // a version to stdout
bool run_backup(const Target& t, State& st);
bool run_verify(const Target& t, State& st);
bool restore_file(const std::string& rel, const std::string& source, State& st, std::string& msg);
bool included_in_backup(const std::string& rel, bool skip_bz);

// ---- notifications, cron, locking, status ------------------------------------------------
enum Importance { NORMAL, WARNING, ALERT };
bool notify(Importance imp, const std::string& subject, const std::string& desc);
bool write_cron(std::string& err);
// wait_s < 0: as long as it takes. The same job already waiting or running: false, *same set.
bool take_lock(const std::string& what, int wait_s, bool* same = nullptr);
// ---- missed backups (watch.cpp) ----
int run_watch();
std::string missed_backup(const Target& t, const State& st, int64_t now);
bool write_cron(std::string& err);
void progress(uint64_t done, uint64_t total);
void persist_log();   // the log's tail onto the stick
void restore_log();   // at boot: the persisted tail back into /var/log
std::string status_json();
