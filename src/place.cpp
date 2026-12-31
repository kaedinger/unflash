// Where a target's backups are: a folder on this box, or a folder on an rclone remote (SMB, WebDAV,
// SFTP, custom). Backup, verify, prune, restore and download use only this interface.
//
// rclone: its release zip lies on the stick (the .plg downloads and checks it). For a run that needs
// it, the binary is unpacked into RAM, checked against the SHA-256 built in here, and deleted when the
// run ends. Its configuration is made for the run from the settings and the secrets, also in RAM.
#include "unflash.h"
#include "zip.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <ctime>
#include <unistd.h>

extern char** environ;

#ifndef RCLONE_VERSION
#define RCLONE_VERSION "1.76.1"
#endif
#ifndef RCLONE_SHA256   // of the binary in the release zip, not of the zip
#define RCLONE_SHA256 "61cf690cecc327eb3d9cfa0fcb2555f1a068c580ab59ae2bbd87f15ddd9c2192"
#endif

std::string rclone_zip_path() { return g_paths.data + "/rclone-v" RCLONE_VERSION "-linux-amd64.zip"; }

// ---- secrets: passwords, keys, pasted remotes; apart from unflash.cfg, self-checked (store.cpp) -------
// lines "ID<TAB>FIELD<TAB>value", values escaped; passwords are kept obscured as rclone keeps them
static std::map<int, std::map<std::string, std::string>> g_secrets;
static bool g_secrets_loaded = false;

static void load_secrets() {
    if (g_secrets_loaded) return;
    g_secrets_loaded = true;
    std::string body;
    if (!store_read("secrets", body)) return;
    for (auto& line : split(body, '\n')) {
        auto f = split(line, '\t');
        if (f.size() == 3) g_secrets[atoi(f[0].c_str())][f[1]] = unesc_field(f[2]);
    }
}

std::string secret(int id, const std::string& field) {
    load_secrets();
    auto it = g_secrets.find(id);
    if (it == g_secrets.end()) return "";
    auto f = it->second.find(field);
    return f == it->second.end() ? "" : f->second;
}

void use_secrets(const std::map<int, std::map<std::string, std::string>>& s) {
    g_secrets = s;
    g_secrets_loaded = true;
}

bool save_secrets(const std::map<int, std::map<std::string, std::string>>& s, std::string& err) {
    std::string body;
    for (auto& [id, fields] : s)
        for (auto& [k, v] : fields)
            if (!v.empty()) body += std::to_string(id) + "\t" + k + "\t" + esc_field(v) + "\n";
    // written only when they change: every write is a change on the stick
    std::string cur;
    bool have = store_read("secrets", cur);
    if (have ? cur != body : !body.empty())
        if (!store_write("secrets", body, err)) return false;
    g_secrets = s;
    g_secrets_loaded = true;
    return true;
}

std::map<int, std::map<std::string, std::string>> all_secrets() {
    load_secrets();
    return g_secrets;
}

// ---- the rclone binary ------------------------------------------------------------------------------------
static std::string g_rclone;   // path of the binary for this run
static std::vector<std::string> g_tmp;   // this run's files in RAM: deleted when it ends

static void cleanup() { for (auto& f : g_tmp) unlink(f.c_str()); }
static void temp_file(const std::string& p) {
    if (g_tmp.empty()) atexit(cleanup);
    g_tmp.push_back(p);
}

static bool rclone_bin(std::string& err) {
    if (!g_rclone.empty()) return true;
#if UNFLASH_TEST_HOOKS
    if (const char* e = getenv("UNFLASH_RCLONE")) { g_rclone = e; return true; }
#endif
    std::string zip = rclone_zip_path(), entry = "rclone-v" RCLONE_VERSION "-linux-amd64/rclone";
    ZipReader z;
    const ZipEntry* e = nullptr;
    if (!exists(zip)) { err = "rclone isn't installed (" + zip + " is missing): reinstall Unflash"; return false; }
    if (!z.open(zip, err) || !(e = z.find(entry))) { err = "rclone's zip on the stick is damaged: reinstall Unflash"; return false; }
    // not /var/run: it's mounted noexec on Unraid (and small); / is RAM too and may run programs
    mkdirs(g_paths.exec_dir);
    chmod(g_paths.exec_dir.c_str(), 0700);
    std::string out = g_paths.exec_dir + "/rclone." + std::to_string(getpid());
    int fd = open(out.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700);
    if (fd < 0) { err = out + ": " + strerror(errno); return false; }
    temp_file(out);
    Sha256 s;
    bool wok = true;
    bool ok = z.extract(*e, [&](const char* p, size_t n) {
        s.update(p, n);
        if (wok && write(fd, p, n) != (ssize_t)n) wok = false;
    }, err);
    close(fd);
    if (!ok) { err = "rclone's zip on the stick is damaged (" + err + "): reinstall Unflash"; return false; }
    if (!wok) { err = "can't unpack rclone into " + out + ": " + strerror(errno); return false; }
    if (s.hex() != RCLONE_SHA256) { err = "rclone's zip on the stick doesn't hold the expected rclone: reinstall Unflash"; return false; }
    g_rclone = out;
    return true;
}

// ---- running rclone ----------------------------------------------------------------------------------------
// stdout into sink (or nowhere), stdin from in_fd (or /dev/null), stderr kept for the message
struct Rc {
    int rc = -1;
    std::string err;   // rclone's own words
};

static std::string g_conf;   // this run's configuration file
static std::map<pid_t, std::pair<int64_t, std::string>> g_started;   // for the debug log: what, since when
static int64_t mono_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static bool spawn_rclone(const std::vector<std::string>& args, int in_fd, int out_fd, pid_t& pid, std::string& errfile, std::string& err) {
    if (!rclone_bin(err)) return false;
    std::vector<std::string> a = {g_rclone, "--config", g_conf.empty() ? "/dev/null" : g_conf, "--ask-password=false",
                                  "--contimeout", "20s", "--timeout", "2m", "--low-level-retries", "3"};
    a.insert(a.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& x : a) argv.push_back(const_cast<char*>(x.c_str()));
    argv.push_back(nullptr);
    static int n = 0;
    errfile = g_paths.run + "/rclone." + std::to_string(getpid()) + "." + std::to_string(n++) + ".err";
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (in_fd >= 0) posix_spawn_file_actions_adddup2(&fa, in_fd, 0);
    else posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    if (out_fd >= 0) posix_spawn_file_actions_adddup2(&fa, out_fd, 1);
    else posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, errfile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    // no proxy or config from the environment of whoever started us
    std::vector<std::string> env = {"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", "HOME=" + g_paths.run,
                                    "TMPDIR=" + g_paths.run};
    for (char** e = environ; *e; e++)
        if (starts_with(*e, "TZ=") || starts_with(*e, "LANG=")) env.push_back(*e);
    std::vector<char*> envp;
    for (auto& x : env) envp.push_back(const_cast<char*>(x.c_str()));
    envp.push_back(nullptr);
    int r = posix_spawn(&pid, argv[0], &fa, nullptr, argv.data(), envp.data());
    if (r == 0) g_started[pid] = {mono_ms(), args.empty() ? "" : args[0] + (args.size() > 1 ? " " + args.back() : "")};
    posix_spawn_file_actions_destroy(&fa);
    if (r != 0) { unlink(errfile.c_str()); err = "can't start rclone: " + std::string(strerror(r)); return false; }
    return true;
}

static Rc finish_rclone(pid_t pid, const std::string& errfile) {
    Rc r;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    r.rc = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    read_file(errfile, r.err);
    unlink(errfile.c_str());
    r.err = trim(r.err);
    auto it = g_started.find(pid);
    if (it != g_started.end()) {
        log_debug("rclone " + it->second.second + ": exit " + std::to_string(r.rc) + " after " + std::to_string(mono_ms() - it->second.first) + " ms");
        g_started.erase(it);
    }
    if (!r.err.empty()) log_debug("rclone: " + r.err);
    return r;
}

static Rc rclone(const std::vector<std::string>& args, const std::function<void(const char*, size_t)>* sink = nullptr,
                 int in_fd = -1, int timeout_s = 0) {
    Rc r;
    int p[2] = {-1, -1};
    if (sink && pipe2(p, O_CLOEXEC) != 0) { r.err = strerror(errno); return r; }
    pid_t pid;
    std::string errfile;
    if (!spawn_rclone(args, in_fd, sink ? p[1] : -1, pid, errfile, r.err)) {
        if (sink) { close(p[0]); close(p[1]); }
        return r;
    }
    bool killed = false;
    if (sink) {
        close(p[1]);
        std::string b(1 << 20, '\0');
        int64_t deadline = timeout_s ? now_s() + timeout_s : 0;
        for (;;) {
            struct pollfd pf = {p[0], POLLIN, 0};
            int k = poll(&pf, 1, 1000);
            if (k > 0) {
                ssize_t n = read(p[0], &b[0], b.size());
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) break;
                (*sink)(b.data(), (size_t)n);
            }
            if (deadline && now_s() > deadline) { kill(pid, SIGKILL); killed = true; break; }
        }
        close(p[0]);
    }
    r = finish_rclone(pid, errfile);
    if (killed) { r.rc = 124; r.err = "timed out"; }
    return r;
}

// rclone's words for the page: the first matching plain line, rclone's last line under it
std::string rclone_plain(const std::string& e) {
    // Unflash's own trouble with rclone (not started, zip damaged): said as it is, not as the server's answer
    if (starts_with(e, "can't start rclone") || starts_with(e, "can't unpack rclone") || starts_with(e, "rclone isn't installed") ||
        starts_with(e, "rclone's zip")) return e;
    std::string l = e;
    for (char& c : l) c = (char)tolower((unsigned char)c);
    auto has = [&](std::initializer_list<const char*> ks) { for (auto k : ks) if (l.find(k) != std::string::npos) return true; return false; };
    std::string plain;
    if (has({"no such host", "connection refused", "no route to host", "i/o timeout", "network is unreachable", "dial tcp", "context deadline exceeded", "connection reset"}))
        plain = "Server not reachable";
    else if (has({"logon_failure", "logon failure", "401 unauthorized", "unable to authenticate", "status_access_denied", "authentication failed", "permission denied (publickey", "ssh: handshake failed", "401"}))
        plain = "Wrong user or password";
    else if (has({"bad_network_name", "bad network name", "network name not found", "share name cannot be found", "tree connect failed"})) plain = "Share doesn't exist";
    else if (has({"directory not found", "object not found", "404 not found", "no such file", "file does not exist"})) plain = "Folder doesn't exist";
    else if (has({"no space", "disk_full", "507 insufficient", "quota"})) plain = "No space left on the target";
    else if (has({"permission denied", "403 forbidden", "access_denied", "access denied"})) plain = "No permission to write there";
    else if (has({"x509", "certificate"})) plain = "The server's certificate isn't trusted";
    else if (has({"remote url looks incorrect", "/dav/files/user"})) plain = "For Nextcloud and ownCloud, the address must end in /remote.php/dav/files/USERNAME";
    else if (has({"failed to authenticate decrypted block", "bad password", "not an encrypted file", "file too short to be encrypted"})) plain = "Can't decrypt: wrong encryption password, or not an encrypted backup";
    std::string last;
    for (auto& line : split(e, '\n')) if (!trim(line).empty()) last = trim(line);
    // rclone's lines start with a date, a time and a level: "2026/12/29 14:28:55 ERROR : "
    if (last.size() > 20 && last[4] == '/' && last[7] == '/' && last[13] == ':') last = last.substr(20);
    for (auto lv : {"CRITICAL:", "ERROR :", "ERROR:", "NOTICE:", "Failed to create file system for"})
        if (starts_with(last, lv)) last = trim(last.substr(strlen(lv)));
    // the hint already says it: rclone's long explanation is in the log
    if (!plain.empty() && last.size() > 120) last = last.substr(0, 117) + "...";
    if (plain.empty()) return last.empty() ? "rclone failed" : last;
    return last.empty() ? plain : plain + " (" + last + ")";
}

// a password as rclone keeps it in its configuration (rclone obscure, from stdin: not on a command line)
bool rclone_obscure(const std::string& clear, std::string& out, std::string& err) {
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) { err = strerror(errno); return false; }
    if (write(p[1], clear.data(), clear.size()) != (ssize_t)clear.size()) { close(p[0]); close(p[1]); err = "pipe"; return false; }
    close(p[1]);
    std::string o;
    std::function<void(const char*, size_t)> sink = [&](const char* d, size_t n) { o.append(d, n); };
    Rc r = rclone({"obscure", "-"}, &sink, p[0], 60);
    close(p[0]);
    out = trim(o);
    if (r.rc != 0 || out.empty()) { err = r.err.empty() ? "rclone obscure failed" : rclone_plain(r.err); return false; }
    return true;
}

// ---- configuration for one target ---------------------------------------------------------------------------
// "uf<ID>" is the remote, "uf<ID>c" the encryption on top of its folder
static std::string conf_value(std::string v) {
    for (char& c : v) if (c == '\n' || c == '\r') c = ' ';
    return v;
}

bool rclone_section(const Target& t, std::string& conf, std::string& base, std::string& err) {
    std::string r = "uf" + std::to_string(t.id);
    std::string pass = secret(t.id, "PASS");
    conf += "[" + r + "]\n";
    if (t.type == "smb") {
        conf += "type = smb\nhost = " + conf_value(t.host) + "\nuser = " + conf_value(t.user) + "\n";
        if (t.port) conf += "port = " + std::to_string(t.port) + "\n";
        if (!t.domain.empty()) conf += "domain = " + conf_value(t.domain) + "\n";
        if (!pass.empty()) conf += "pass = " + pass + "\n";
    } else if (t.type == "webdav") {
        conf += "type = webdav\nurl = " + conf_value(t.url) + "\nvendor = " + conf_value(t.vendor.empty() ? "other" : t.vendor) + "\n";
        if (!t.user.empty()) conf += "user = " + conf_value(t.user) + "\n";
        if (!pass.empty()) conf += "pass = " + pass + "\n";
    } else if (t.type == "sftp") {
        conf += "type = sftp\nhost = " + conf_value(t.host) + "\nuser = " + conf_value(t.user) + "\n";
        if (t.port) conf += "port = " + std::to_string(t.port) + "\n";
        std::string key = secret(t.id, "KEY");
        if (!key.empty()) {
            std::string one;
            for (char c : key) { if (c == '\r') continue; if (c == '\n') one += "\\n"; else one += c; }
            conf += "key_pem = " + one + "\n";
        }
        if (!pass.empty()) conf += "pass = " + pass + "\n";
        // no shell commands on the server: Unflash checks by reading back, not by the server's hashes
        conf += "disable_hashcheck = true\nshell_type = none\n";
        if (!t.hostkey.empty()) {
            std::string kh = g_paths.run + "/known_hosts." + std::to_string(getpid()) + "." + std::to_string(t.id);
            std::string hostpart = t.port && t.port != 22 ? "[" + t.host + "]:" + std::to_string(t.port) : t.host;
            temp_file(kh);
            if (!write_plain(kh, hostpart + " " + t.hostkey + "\n")) { err = "can't write " + kh; return false; }
            conf += "known_hosts_file = " + kh + "\n";
        }
    } else if (t.type == "custom") {
        std::string sec = secret(t.id, "CUSTOM");
        bool header = false;
        for (auto& line : split(sec, '\n')) {
            std::string l = trim(line);
            if (l.empty() || l[0] == '#' || l[0] == ';') continue;
            if (l[0] == '[') { if (header) { err = "the pasted rclone remote has more than one section"; return false; } header = true; continue; }
            conf += l + "\n";
        }
        if (sec.empty()) { err = "no rclone remote pasted for this target"; return false; }
    } else {
        err = "not a network target";
        return false;
    }
    std::string folder = t.path;
    while (!folder.empty() && folder.back() == '/') folder.pop_back();
    base = r + ":" + folder;
    std::string cp = secret(t.id, "CRYPT");
    if (t.encrypt) {
        if (cp.empty()) { err = "the encryption password of this target is missing"; return false; }
        conf += "\n[" + r + "c]\ntype = crypt\nremote = " + base + "\npassword = " + cp +
                "\nfilename_encryption = standard\ndirectory_name_encryption = true\n";
        base = r + "c:";
    }
    conf += "\n";
    return true;
}

static bool write_conf(const std::string& conf, std::string& err) {
    mkdirs(g_paths.run);
    static int n = 0;
    std::string p = g_paths.run + "/rclone." + std::to_string(getpid()) + "." + std::to_string(n++) + ".conf";
    int fd = open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) { err = p + ": " + strerror(errno); return false; }
    bool ok = write(fd, conf.data(), conf.size()) == (ssize_t)conf.size();
    close(fd);
    if (!ok) { err = "can't write " + p; return false; }
    temp_file(p);
    g_conf = p;
    return true;
}

// for messages and the page: the folder, or server and folder
std::string target_where(const Target& t) {
    if (t.type == "local") return t.path + "/" + server_name();
    std::string w = t.type == "webdav" ? t.url : t.type == "custom" ? "custom remote" : t.type + "://" + t.host;
    if (!t.path.empty()) w += (w.back() == '/' ? "" : "/") + t.path;
    return w;
}

// ---- a local folder -------------------------------------------------------------------------------------------
namespace {

struct LocalPlace : Place {
    const Target& t;
    std::string dir;
    int fd = -1;
    explicit LocalPlace(const Target& tg) : t(tg), dir(target_where(tg)) {}
    std::string where() override { return dir; }
    bool local() override { return true; }
    bool available(std::string& why) override {
        std::string rest = t.path.substr(g_paths.mnt.size() + 1);
        std::string top = g_paths.mnt + "/" + rest.substr(0, rest.find('/'));
        std::string m;
        bool mounted = false;
        if (read_file(g_paths.mounts, m))
            for (auto& line : split(m, '\n')) {
                auto f = split(line, ' ');
                if (f.size() > 1 && f[1] == top) mounted = true;
            }
        if (!mounted) { why = top + " is not mounted (array stopped?)"; return false; }
        return true;
    }
    bool prepare(std::string& err) override {
        if (!mkdirs(dir) || access(dir.c_str(), W_OK) != 0) { err = "can't write to " + dir; return false; }
        return true;
    }
    int64_t free_bytes() override {
        struct statvfs v;
        return statvfs(dir.c_str(), &v) == 0 ? (int64_t)((uint64_t)v.f_bavail * v.f_frsize) : -1;
    }
    bool list(std::map<std::string, uint64_t>& files, std::string& err) override {
        DIR* d = opendir(dir.c_str());
        if (!d) {
            if (errno == ENOENT) return true;
            err = dir + ": " + strerror(errno);
            return false;
        }
        while (dirent* e = readdir(d)) {
            struct stat st;
            std::string n = e->d_name;
            if (stat((dir + "/" + n).c_str(), &st) == 0 && S_ISREG(st.st_mode)) files[n] = st.st_size;
        }
        closedir(d);
        return true;
    }
    bool read(const std::string& name, uint64_t off, uint64_t n, const std::function<void(const char*, size_t)>& sink, std::string& err) override {
        std::string p = dir + "/" + name;
        if (off == 0 && n == 0) return read_uncached(p, sink, err);
        int f = open(p.c_str(), O_RDONLY | O_CLOEXEC);
        if (f < 0) { err = strerror(errno); return false; }
        posix_fadvise(f, 0, 0, POSIX_FADV_DONTNEED);
        std::string b(1 << 20, '\0');
        bool ok = true;
        while (n > 0) {
            ssize_t r = pread(f, &b[0], (size_t)std::min<uint64_t>(n, b.size()), (off_t)off);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) { err = r < 0 ? strerror(errno) : "cut short"; ok = false; break; }
            sink(b.data(), (size_t)r);
            off += r;
            n -= r;
        }
        close(f);
        return ok;
    }
    bool put_small(const std::string& name, const std::string& content, std::string& err) override {
        std::string p = dir + "/" + name, tmp = p + ".tmp";
        int f = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (f < 0) { err = strerror(errno); return false; }
        bool ok = write(f, content.data(), content.size()) == (ssize_t)content.size() && fsync(f) == 0;
        close(f);
        if (ok && rename(tmp.c_str(), p.c_str()) == 0) return true;
        unlink(tmp.c_str());
        err = "can't write " + p;
        return false;
    }
    bool remove(const std::string& name) override {
        return unlink((dir + "/" + name).c_str()) == 0 || errno == ENOENT;
    }
    bool rename_to(const std::string& from, const std::string& to, std::string& err) override {
        if (::rename((dir + "/" + from).c_str(), (dir + "/" + to).c_str()) == 0) return true;
        err = strerror(errno);
        return false;
    }
    int create(const std::string& name, uint64_t, std::string& err) override {
        fd = open((dir + "/" + name).c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd < 0) err = dir + "/" + name + ": " + strerror(errno);
        return fd;
    }
    bool finish_create(bool keep, std::string& err) override {
        bool ok = fsync(fd) == 0;
        if (!ok) err = strerror(errno);
        close(fd);
        fd = -1;
        return ok && keep;
    }
};

// ---- a folder on an rclone remote ---------------------------------------------------------------------------
struct RemotePlace : Place {
    const Target& t;
    std::string base, dir, conf_err;
    pid_t up_pid = -1;
    int up_fd = -1;
    std::string up_errfile;
    explicit RemotePlace(const Target& tg) : t(tg) {
        std::string conf;
        if (rclone_section(t, conf, base, conf_err)) {
            if (!write_conf(conf, conf_err)) base.clear();
            else dir = base + (base.back() == ':' || base.back() == '/' ? "" : "/") + server_name();
        } else base.clear();
    }
    std::string where() override { return target_where(t); }
    bool local() override { return false; }
    std::string path(const std::string& name) { return dir + "/" + name; }
    bool available(std::string& why) override {
        if (base.empty()) { why = conf_err; return false; }
        std::string err;
        if (!rclone_bin(err)) { why = err; return false; }
        return true;   // reachable or not shows when it's used
    }
    bool prepare(std::string& err) override {
        Rc r = rclone({"mkdir", dir}, nullptr, -1);
        if (r.rc != 0) { err = rclone_plain(r.err); return false; }
        return true;
    }
    int64_t free_bytes() override {
        std::string o;
        std::function<void(const char*, size_t)> sink = [&](const char* d, size_t n) { o.append(d, n); };
        Rc r = rclone({"about", base, "--json"}, &sink, -1, 120);
        size_t a = o.find("\"free\"");
        if (r.rc != 0 || a == std::string::npos) return -1;
        a = o.find(':', a);
        return a == std::string::npos ? -1 : strtoll(o.c_str() + a + 1, nullptr, 10);
    }
    bool list(std::map<std::string, uint64_t>& files, std::string& err) override {
        std::string o;
        std::function<void(const char*, size_t)> sink = [&](const char* d, size_t n) { o.append(d, n); };
        Rc r = rclone({"lsf", "--files-only", "--format", "sp", "--separator", "\t", dir}, &sink, -1, 600);
        if (r.rc != 0) {
            std::string l = r.err;
            for (char& c : l) c = (char)tolower((unsigned char)c);
            if (l.find("directory not found") != std::string::npos) return true;   // nothing backed up yet
            err = rclone_plain(r.err);
            return false;
        }
        for (auto& line : split(o, '\n')) {
            size_t tab = line.find('\t');
            if (tab != std::string::npos) files[line.substr(tab + 1)] = strtoull(line.c_str(), nullptr, 10);
        }
        return true;
    }
    bool read(const std::string& name, uint64_t off, uint64_t n, const std::function<void(const char*, size_t)>& sink, std::string& err) override {
        std::vector<std::string> a = {"cat"};
        if (off) { a.push_back("--offset"); a.push_back(std::to_string(off)); }
        if (n) { a.push_back("--count"); a.push_back(std::to_string(n)); }
        a.push_back(path(name));
        Rc r = rclone(a, &sink, -1);
        if (r.rc != 0) { err = rclone_plain(r.err); return false; }
        return true;
    }
    bool put_small(const std::string& name, const std::string& content, std::string& err) override {
        int p[2];
        if (pipe2(p, O_CLOEXEC) != 0) { err = strerror(errno); return false; }
        bool wok = write(p[1], content.data(), content.size()) == (ssize_t)content.size();   // small: fits the pipe
        close(p[1]);
        Rc r = rclone({"rcat", "--size", std::to_string(content.size()), path(name)}, nullptr, p[0]);
        close(p[0]);
        if (!wok || r.rc != 0) { err = rclone_plain(r.err); return false; }
        return true;
    }
    bool remove(const std::string& name) override {
        Rc r = rclone({"deletefile", path(name)});
        if (r.rc == 0) return true;
        std::string l = r.err;
        for (char& c : l) c = (char)tolower((unsigned char)c);
        return l.find("not found") != std::string::npos;
    }
    bool rename_to(const std::string& from, const std::string& to, std::string& err) override {
        Rc r = rclone({"moveto", path(from), path(to)});
        if (r.rc != 0) { err = rclone_plain(r.err); return false; }
        return true;
    }
    int create(const std::string& name, uint64_t size, std::string& err) override {
        int p[2];
        if (pipe2(p, O_CLOEXEC) != 0) { err = strerror(errno); return -1; }
        if (!spawn_rclone({"rcat", "--size", std::to_string(size), path(name)}, p[0], -1, up_pid, up_errfile, err)) {
            close(p[0]);
            close(p[1]);
            return -1;
        }
        close(p[0]);
        up_fd = p[1];
        return up_fd;
    }
    bool finish_create(bool keep, std::string& err) override {
        if (!keep) kill(up_pid, SIGTERM);   // stops before the upload completes: nothing is kept
        close(up_fd);
        up_fd = -1;
        Rc r = finish_rclone(up_pid, up_errfile);
        up_pid = -1;
        if (!keep) return false;
        if (r.rc != 0) { err = rclone_plain(r.err); return false; }
        return true;
    }
};

}   // namespace

std::unique_ptr<Place> place_of(const Target& t) {
    signal(SIGPIPE, SIG_IGN);   // an rclone that ends early must not end us
    if (t.type == "local") return std::unique_ptr<Place>(new LocalPlace(t));
    return std::unique_ptr<Place>(new RemotePlace(t));
}

// a file in a place, for the zip reader
bool PlaceSource::read(uint64_t off, uint64_t n, const std::function<void(const char*, size_t)>& sink, std::string& err) {
    return p->read(name, off, n, sink, err);
}

// ---- "Test connection": a small file written, read back and deleted ------------------------------------------
bool test_place(const Target& t, std::string& msg) {
    auto p = place_of(t);
    std::string why, err;
    if (!p->available(why)) { msg = why; return false; }
    if (!p->prepare(err)) { msg = err; return false; }
    std::string name = ".unflash-test-" + std::to_string(getpid()), content = "Unflash " + fmt_time(now_s()) + "\n", back;
    if (!p->put_small(name, content, err)) { msg = "Can't write there: " + err; return false; }
    bool ok = p->read(name, 0, 0, [&](const char* d, size_t n) { back.append(d, n); }, err);
    p->remove(name);
    if (!ok) { msg = "Written, but can't read it back: " + err; return false; }
    if (back != content) { msg = "Written, but it reads back different"; return false; }
    int64_t f = p->free_bytes();
    msg = "Connected: writing and reading back work" + std::string(f >= 0 ? ", " + fmt_bytes((uint64_t)f) + " free" : "") + ".";
    return true;
}
