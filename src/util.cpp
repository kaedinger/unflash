// Paths, log, small helpers, reading past the page cache, verified writes, commands, lock
#include "unflash.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

Paths g_paths;
bool g_debug = false;
bool g_quiet = false;

static std::string env_or(const char* name, const std::string& def) {
#if UNFLASH_TEST_HOOKS
    if (const char* e = getenv(name)) if (*e) return e;
#endif
    return def;
}

void init_paths() {
    g_paths.boot        = env_or("UNFLASH_BOOT", "/boot");
    g_paths.data        = g_paths.boot + "/config/plugins/unflash";
    g_paths.run         = env_or("UNFLASH_RUN", "/var/run/unflash");
    g_paths.log         = env_or("UNFLASH_LOG", "/var/log/unflash.log");
    g_paths.defaults    = env_or("UNFLASH_DEFAULTS", "/usr/local/emhttp/plugins/unflash/unflash.cfg.default");
    g_paths.syslog      = env_or("UNFLASH_SYSLOG", "/var/log/syslog");
    g_paths.mounts      = env_or("UNFLASH_MOUNTS", "/proc/mounts");
    g_paths.notify      = env_or("UNFLASH_NOTIFY", "/usr/local/emhttp/webGui/scripts/notify");
    g_paths.update_cron = env_or("UNFLASH_UPDATE_CRON", "/usr/local/sbin/update_cron");
    g_paths.crontab     = env_or("UNFLASH_CRONTAB", "/etc/cron.d/root");
    g_paths.os_version  = env_or("UNFLASH_OS_VERSION", "/etc/unraid-version");
    g_paths.mnt         = env_or("UNFLASH_MNT", "/mnt");
    g_paths.exec_dir    = env_or("UNFLASH_EXEC_DIR", "/tmp/unflash");
}

// ---- log ------------------------------------------------------------------------------------
static const uint64_t LOG_MAX = 1 << 20, LOG_KEEP = 512 << 10;

static void log_line(const char* level, const std::string& m) {
    std::string line = fmt_time(now_s()) + " " + level + " " + m + "\n";
    if (!g_quiet) fputs(line.c_str(), stderr);
    struct stat st;
    if (stat(g_paths.log.c_str(), &st) == 0 && (uint64_t)st.st_size > LOG_MAX) {
        std::string all;
        if (read_file(g_paths.log, all)) {
            size_t from = all.size() - LOG_KEEP;
            from = all.find('\n', from);
            write_plain(g_paths.log, from == std::string::npos ? "" : all.substr(from + 1));
        }
    }
    int fd = open(g_paths.log.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (write(fd, line.data(), line.size()) < 0) {}
    close(fd);
}
void log_debug(const std::string& m) { if (g_debug) log_line("DEBUG", m); }
void log_info(const std::string& m)  { log_line("INFO", m); }
void log_warn(const std::string& m)  { log_line("WARN", m); }
void log_error(const std::string& m) { log_line("ERROR", m); }

// ---- small helpers ----------------------------------------------------------------------------
int64_t now_s() {
#if UNFLASH_TEST_HOOKS
    if (const char* e = getenv("UNFLASH_NOW")) return atoll(e);   // tests: a fixed clock
#endif
    return (int64_t)time(nullptr);
}

std::string fmt_time(int64_t t) {
    time_t tt = (time_t)t;
    struct tm tm;
    localtime_r(&tt, &tm);
    char b[32];
    strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm);
    return b;
}

std::string fmt_bytes(uint64_t n) {
    const char* u[] = {"B", "KB", "MB", "GB", "TB"};
    double v = (double)n;
    int i = 0;
    while (v >= 1024 && i < 4) { v /= 1024; i++; }
    char b[32];
    if (i == 0) snprintf(b, sizeof b, "%llu B", (unsigned long long)n);
    else snprintf(b, sizeof b, v < 10 ? "%.1f %s" : "%.0f %s", v, u[i]);
    return b;
}

std::string json_str(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o += (char)c;
        }
    }
    return o + "\"";
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> v;
    size_t i = 0, j;
    while ((j = s.find(sep, i)) != std::string::npos) { v.push_back(s.substr(i, j - i)); i = j + 1; }
    v.push_back(s.substr(i));
    return v;
}

bool starts_with(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }
bool ends_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

std::string esc_field(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '\t') o += "\\t";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else o += c;
    }
    return o;
}
std::string unesc_field(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\' || i + 1 == s.size()) { o += s[i]; continue; }
        char c = s[++i];
        o += c == 't' ? '\t' : c == 'n' ? '\n' : c == 'r' ? '\r' : c;
    }
    return o;
}

bool read_file(const std::string& path, std::string& out) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    out.clear();
    char b[65536];
    ssize_t n;
    while ((n = read(fd, b, sizeof b)) > 0) out.append(b, n);
    close(fd);
    return n == 0;
}

bool write_plain(const std::string& path, const std::string& content) {
    std::string tmp = path + ".tmp";
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    bool ok = write(fd, content.data(), content.size()) == (ssize_t)content.size();
    close(fd);
    return ok && rename(tmp.c_str(), path.c_str()) == 0;
}

bool mkdirs(const std::string& path) {
    if (path.empty() || is_dir(path)) return true;
    size_t s = path.rfind('/');
    if (s != std::string::npos && s > 0 && !mkdirs(path.substr(0, s))) return false;
    return mkdir(path.c_str(), 0755) == 0 || errno == EEXIST;
}
bool is_dir(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }
bool exists(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0; }

// NAME in config/ident.cfg (Unraid's server name), else the host name
std::string server_name() {
    std::string t;
    if (read_file(g_paths.boot + "/config/ident.cfg", t)) {
        for (auto& line : split(t, '\n')) {
            if (!starts_with(line, "NAME=")) continue;
            std::string v = trim(line.substr(5));
            if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
            std::string ok;
            for (char c : v) if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') ok += c;
            if (!ok.empty()) return ok;
        }
    }
    char h[256] = "";
    gethostname(h, sizeof h - 1);
    return *h ? h : "server";
}

std::string os_version() {
    std::string t;
    if (!read_file(g_paths.os_version, t)) return "";
    size_t a = t.find("version=\"");
    if (a == std::string::npos) return "";
    a += 9;
    size_t b = t.find('"', a);
    return b == std::string::npos ? "" : t.substr(a, b - a);
}

// runs a command (no shell), its output (stdout and stderr) into *out; -1 if it couldn't start,
// 124 after the timeout
int run_cmd(const std::vector<std::string>& args, std::string* out, int timeout_s) {
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) return -1;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    posix_spawn_file_actions_adddup2(&fa, p[1], 2);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    pid_t pid;
    int err = posix_spawn(&pid, argv[0], &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    close(p[1]);
    if (err) { close(p[0]); return -1; }
    int64_t deadline = timeout_s ? now_s() + timeout_s : 0;
    char b[4096];
    bool timed_out = false;
    for (;;) {
        struct pollfd pf = {p[0], POLLIN, 0};
        int r = poll(&pf, 1, 1000);
        if (r > 0) {
            ssize_t n = read(p[0], b, sizeof b);
            if (n <= 0) break;
            if (out && out->size() < (1 << 20)) out->append(b, n);
        }
        if (deadline && now_s() > deadline) { kill(pid, SIGKILL); timed_out = true; break; }
    }
    close(p[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    if (timed_out) return 124;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void lower_priority() {
    if (setpriority(PRIO_PROCESS, 0, 19) != 0) {}
    // IOPRIO_WHO_PROCESS, class best-effort (2), level 7: as ionice -c2 -n7
    syscall(SYS_ioprio_set, 1, 0, (2 << 13) | 7);
}

// ---- reading the stick, not the page cache -----------------------------------------------------
static const size_t CHUNK = 4 << 20;

static double mono() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

bool read_uncached(const std::string& path, const std::function<void(const char*, size_t)>& sink,
                   std::string& err, bool* eio, ReadStats* st) {
    if (eio) *eio = false;
    bool direct = true;
    int fd = open(path.c_str(), O_RDONLY | O_DIRECT | O_CLOEXEC);
    if (fd < 0 && errno == EINVAL) { direct = false; fd = open(path.c_str(), O_RDONLY | O_CLOEXEC); }
    if (fd < 0) { err = strerror(errno); if (eio) *eio = errno == EIO; return false; }
    // without O_DIRECT: drop what is cached of the file, so the reads go to the device
    if (!direct) { fdatasync(fd); posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); }
    void* mem = nullptr;
    if (posix_memalign(&mem, 4096, CHUNK) != 0) { close(fd); err = "out of memory"; return false; }
    char* buf = (char*)mem;
    double t0 = mono();
    uint64_t total = 0;
    bool ok = true;
    for (;;) {
        ssize_t n = read(fd, buf, CHUNK);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EINVAL && direct) {
            // the file system refused O_DIRECT for this read: go on without it, past what we have
            int fd2 = open(path.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd2 < 0) { err = strerror(errno); ok = false; break; }
            close(fd);
            fd = fd2;
            direct = false;
            posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
            if (lseek(fd, (off_t)total, SEEK_SET) < 0) { err = strerror(errno); ok = false; break; }
            continue;
        }
        if (n < 0) { err = strerror(errno); if (eio) *eio = errno == EIO; ok = false; break; }
        if (n == 0) break;
        sink(buf, (size_t)n);
        total += n;
    }
    double t1 = mono();
    if (!direct) posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
    close(fd);
    free(mem);
    if (st) { st->bytes = total; st->seconds = t1 - t0; st->direct = direct; }
    return ok;
}

bool read_uncached_all(const std::string& path, std::string& out, std::string& err) {
    out.clear();
    return read_uncached(path, [&](const char* p, size_t n) { out.append(p, n); }, err);
}

bool write_verified(const std::string& path, const std::string& content, std::string& err) {
    std::string tmp = path + ".new";
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) { err = tmp + ": " + strerror(errno); return false; }
    size_t off = 0;
    while (off < content.size()) {
        ssize_t n = write(fd, content.data() + off, content.size() - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { err = tmp + ": " + strerror(errno); close(fd); unlink(tmp.c_str()); return false; }
        off += n;
    }
    if (fsync(fd) != 0) { err = tmp + ": " + strerror(errno); close(fd); unlink(tmp.c_str()); return false; }
    close(fd);
    std::string back, rerr;
    if (!read_uncached_all(tmp, back, rerr) || back != content) {
        err = "the stick did not keep what was written to " + tmp + (rerr.empty() ? "" : " (" + rerr + ")");
        unlink(tmp.c_str());
        return false;
    }
    if (rename(tmp.c_str(), path.c_str()) != 0) { err = path + ": " + strerror(errno); unlink(tmp.c_str()); return false; }
    std::string dir = path.substr(0, path.rfind('/'));
    int dfd = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) { fsync(dfd); close(dfd); }
    return true;
}

// ---- one run at a time ------------------------------------------------------------------------
static int g_lock_fd = -1;
static std::string g_busy;

static void drop_busy() { if (!g_busy.empty()) unlink(g_busy.c_str()); unlink((g_paths.run + "/progress").c_str()); }

bool take_lock(const std::string& what, int wait_s, bool* same) {
    mkdirs(g_paths.run);
    // one lock per job, held while it waits and while it runs: a second copy of a job doesn't queue up
    std::string jn;
    for (char c : what) jn += isalnum((unsigned char)c) ? c : '_';
    int jfd = open((g_paths.run + "/job." + jn).c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (jfd < 0) return false;
    if (flock(jfd, LOCK_EX | LOCK_NB) != 0) { close(jfd); if (same) *same = true; return false; }
    std::string lf = g_paths.run + "/lock";
    g_lock_fd = open(lf.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (g_lock_fd < 0) return false;
    int64_t until = now_s() + wait_s;
    while (flock(g_lock_fd, LOCK_EX | LOCK_NB) != 0) {
        if (wait_s >= 0 && now_s() >= until) { close(jfd); return false; }
        sleep(2);
    }
    g_busy = g_paths.run + "/busy";
    write_plain(g_busy, std::to_string(getpid()) + "\t" + what + "\t" + std::to_string(now_s()) + "\n");
    atexit(drop_busy);
    return true;
}

void progress(uint64_t done, uint64_t total) {
    static int64_t last = 0;
    int64_t t = now_s();
    if (t == last && done < total) return;
    last = t;
    write_plain(g_paths.run + "/progress", std::to_string(done) + "\t" + std::to_string(total) + "\n");
}

// ---- notifications ---------------------------------------------------------------------------------
bool notify(Importance imp, const std::string& subject, const std::string& desc) {
    static const char* IMP[] = {"normal", "warning", "alert"};
    if (access(g_paths.notify.c_str(), X_OK) != 0) {
        log_debug("Not notified (" + g_paths.notify + " not found): " + subject);
        return false;
    }
    int rc = run_cmd({g_paths.notify, "-e", "Unflash", "-s", "Unflash: " + subject, "-d", desc, "-i", IMP[imp]}, nullptr, 30);
    if (rc != 0) { log_warn("Can't notify (" + std::to_string(rc) + "): " + subject); return false; }
    log_info("Notified (" + std::string(IMP[imp]) + "): " + subject);
    return true;
}
