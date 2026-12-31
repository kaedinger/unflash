// Zip writer and reader (PKWARE APPNOTE 6.3); zlib for deflate and CRC-32
#include "zip.h"

#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static const size_t BUF = 1 << 20;
static const uint64_t MAX32 = 0xFFFFFFFFull;

static void put16(std::string& s, uint16_t v) { s += (char)(v & 255); s += (char)(v >> 8); }
static void put32(std::string& s, uint32_t v) { for (int i = 0; i < 4; i++) s += (char)((v >> (8 * i)) & 255); }
static void put64(std::string& s, uint64_t v) { for (int i = 0; i < 8; i++) s += (char)((v >> (8 * i)) & 255); }
static uint16_t get16(const unsigned char* p) { return p[0] | p[1] << 8; }
static uint32_t get32(const unsigned char* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t get64(const unsigned char* p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }

static uint32_t dos_time(int64_t t) {
    time_t tt = (time_t)t;
    struct tm tm;
    localtime_r(&tt, &tm);
    if (tm.tm_year < 80) return (1 << 21) | (1 << 16);   // 1980-01-01
    return (uint32_t)((tm.tm_year - 80) << 25 | (tm.tm_mon + 1) << 21 | tm.tm_mday << 16 | tm.tm_hour << 11 | tm.tm_min << 5 | tm.tm_sec / 2);
}

static bool valid_utf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0 || i + n >= s.size() + (n ? 0 : 1)) return false;
        for (int k = 1; k <= n; k++) if (i + k >= s.size() || ((unsigned char)s[i + k] >> 6) != 2) return false;
        i += n + 1;
    }
    return true;
}

// already compressed, or too large to risk growing past the 32-bit sizes: stored, not deflated
static bool store_only(const std::string& rel, uint64_t size) {
    if (size > (512ull << 20)) return true;
    std::string base = rel.substr(rel.rfind('/') + 1);
    if (starts_with(base, "bz") && base.find('.') == std::string::npos) return true;
    for (auto e : {".txz", ".tgz", ".tbz", ".zip", ".gz", ".xz", ".zst", ".bz2", ".7z", ".png", ".jpg", ".jpeg", ".gif", ".webp", ".iso", ".img"})
        if (ends_with(base, e)) return true;
    return false;
}

bool included_in_backup(const std::string& rel, bool skip_bz) {
    // as Unraid's own flash backup: no prior OS release, no desktop junk, no stray backups
    static const std::set<std::string> OUT = {"prev", "previous", "System Volume Information", ".Trash-0", ".Trashes",
                                              ".Spotlight-V100", ".fseventsd", ".TemporaryItems"};
    std::string top = rel.substr(0, rel.find('/'));
    if (OUT.count(top)) return false;
    if (rel.find('/') == std::string::npos) {
        if (rel.find("-boot-backup-") != std::string::npos && ends_with(rel, ".zip")) return false;
        if (skip_bz && starts_with(rel, "bz")) return false;
    }
    return !own_file(rel);
}

// ---- writer ----------------------------------------------------------------------------------------------
ZipWriter::~ZipWriter() {
    if (z_) { deflateEnd((z_stream*)z_); delete (z_stream*)z_; }
}

void ZipWriter::flush() {
    size_t o = 0;
    while (o < buf_.size() && err_.empty()) {
        ssize_t n = write(fd_, buf_.data() + o, buf_.size() - o);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { err_ = std::string("can't write the backup: ") + strerror(errno); break; }
        o += n;
    }
    buf_.clear();
}

void ZipWriter::out(const void* p, size_t n) {
    whole_.update(p, n);
    buf_.append((const char*)p, n);
    off_ += n;
    if (buf_.size() >= BUF) flush();
}

bool ZipWriter::wants(const std::string& rel) { return included_in_backup(rel, skip_bz_); }

void ZipWriter::begin(const std::string& rel, uint64_t size, int64_t mtime) {
    cur_ = Cd();
    cur_.name = rel;
    cur_.method = stored_all_ || store_only(rel, size) ? 0 : 8;
    cur_.flags = 0x0008 | (valid_utf8(rel) ? 0x0800 : 0);
    cur_.dos = dos_time(mtime);
    cur_.mtime = mtime;
    cur_.offset = off_;
    cur_.crc = crc32(0, nullptr, 0);
    std::string h;
    put32(h, 0x04034b50);
    put16(h, 20);
    put16(h, cur_.flags);
    put16(h, cur_.method);
    put32(h, cur_.dos);
    put32(h, 0); put32(h, 0); put32(h, 0);   // crc, sizes: in the data descriptor
    put16(h, (uint16_t)rel.size());
    put16(h, 9);
    h += rel;
    put16(h, 0x5455); put16(h, 5); h += (char)1; put32(h, (uint32_t)mtime);   // extended timestamp: UTC mtime
    out(h.data(), h.size());
    if (cur_.method == 8) {
        z_stream* z = (z_stream*)z_;
        if (!z) { z = new z_stream(); z_ = z; deflateInit2(z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY); }
        else deflateReset(z);
    }
    open_ = true;
}

void ZipWriter::data(const char* p, size_t n) {
    if (!open_) return;
    cur_.crc = crc32(cur_.crc, (const Bytef*)p, (uInt)n);
    cur_.usize += n;
    if (cur_.method == 0) { out(p, n); cur_.csize += n; return; }
    z_stream* z = (z_stream*)z_;
    z->next_in = (Bytef*)p;
    z->avail_in = (uInt)n;
    unsigned char o[65536];
    do {
        z->next_out = o;
        z->avail_out = sizeof o;
        deflate(z, Z_NO_FLUSH);
        size_t got = sizeof o - z->avail_out;
        out(o, got);
        cur_.csize += got;
    } while (z->avail_out == 0);
}

void ZipWriter::end(bool ok) {
    if (!open_) return;
    open_ = false;
    if (!ok && err_.empty()) err_ = "can't read " + cur_.name + " from the stick";
    if (cur_.method == 8) {
        z_stream* z = (z_stream*)z_;
        unsigned char o[65536];
        int r;
        do {
            z->next_out = o;
            z->avail_out = sizeof o;
            r = deflate(z, Z_FINISH);
            size_t got = sizeof o - z->avail_out;
            out(o, got);
            cur_.csize += got;
        } while (r == Z_OK);
    }
    if (cur_.csize > MAX32 || cur_.usize > MAX32) { err_ = cur_.name + " is too large for this archive"; return; }
    std::string d;
    put32(d, 0x08074b50);
    put32(d, cur_.crc);
    put32(d, (uint32_t)cur_.csize);
    put32(d, (uint32_t)cur_.usize);
    out(d.data(), d.size());
    cd_.push_back(cur_);
}

void ZipWriter::add(const std::string& name, const std::string& content, int64_t mtime) {
    begin(name, content.size(), mtime);
    data(content.data(), content.size());
    end(true);
}

bool ZipWriter::finish() {
    uint64_t cd_start = off_;
    for (auto& e : cd_) {
        bool z64 = e.offset >= MAX32;
        std::string h;
        put32(h, 0x02014b50);
        put16(h, (3 << 8) | 45);       // made by: Unix
        put16(h, z64 ? 45 : 20);
        put16(h, e.flags);
        put16(h, e.method);
        put32(h, e.dos);
        put32(h, e.crc);
        put32(h, (uint32_t)e.csize);
        put32(h, (uint32_t)e.usize);
        put16(h, (uint16_t)e.name.size());
        put16(h, 9 + (z64 ? 12 : 0));
        put16(h, 0); put16(h, 0); put16(h, 0);
        put32(h, (uint32_t)(0100644) << 16);
        put32(h, z64 ? (uint32_t)MAX32 : (uint32_t)e.offset);
        h += e.name;
        put16(h, 0x5455); put16(h, 5); h += (char)1; put32(h, (uint32_t)e.mtime);
        if (z64) { put16(h, 0x0001); put16(h, 8); put64(h, e.offset); }
        out(h.data(), h.size());
    }
    uint64_t cd_size = off_ - cd_start, n = cd_.size();
    bool z64 = cd_start >= MAX32 || n >= 0xFFFF;
    std::string e;
    if (z64) {
        uint64_t rec = off_;
        put32(e, 0x06064b50); put64(e, 44); put16(e, 45); put16(e, 45); put32(e, 0); put32(e, 0);
        put64(e, n); put64(e, n); put64(e, cd_size); put64(e, cd_start);
        put32(e, 0x07064b50); put32(e, 0); put64(e, rec); put32(e, 1);
    }
    put32(e, 0x06054b50);
    put16(e, 0); put16(e, 0);
    put16(e, z64 ? 0xFFFF : (uint16_t)n);
    put16(e, z64 ? 0xFFFF : (uint16_t)n);
    put32(e, z64 ? (uint32_t)MAX32 : (uint32_t)cd_size);
    put32(e, z64 ? (uint32_t)MAX32 : (uint32_t)cd_start);
    uint64_t pad = 0;
    if (exact_) {
        // the comment fills the zip up to the size announced before the stick was read
        uint64_t total = off_ + e.size() + 2;
        if (total > exact_ || exact_ - total > 0xFFFF) {
            if (err_.empty()) err_ = "the stick's files changed while the backup was made";
            return false;
        }
        pad = exact_ - total;
    }
    put16(e, (uint16_t)pad);
    e.append(pad, ' ');
    out(e.data(), e.size());
    flush();
    return err_.empty();
}

// ---- reader ------------------------------------------------------------------------------------------------
namespace {
// a local file, read from the device rather than what is cached of it
struct FileSource : RangeSource {
    int fd = -1;
    uint64_t sz = 0;
    ~FileSource() { if (fd >= 0) close(fd); }
    uint64_t size() override { return sz; }
    bool read(uint64_t off, uint64_t n, const std::function<void(const char*, size_t)>& sink, std::string& err) override {
        if (n == 0) n = off < sz ? sz - off : 0;
        std::string b((size_t)std::min<uint64_t>(n, BUF), '\0');
        while (n > 0) {
            size_t want = (size_t)std::min<uint64_t>(n, BUF);
            ssize_t r = pread(fd, &b[0], want, (off_t)off);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) { err = r < 0 ? strerror(errno) : "cut short"; return false; }
            sink(b.data(), (size_t)r);
            off += r;
            n -= r;
        }
        return true;
    }
};
}

uint64_t zip_stored_size(const std::vector<std::pair<std::string, uint64_t>>& files) {
    uint64_t off = 0, cd = 0;
    for (auto& [name, size] : files) {
        cd += 46 + name.size() + 9 + (off >= MAX32 ? 12 : 0);
        off += 30 + name.size() + 9 + size + 16;
    }
    bool z64 = off >= MAX32 || files.size() >= 0xFFFF;
    return off + cd + (z64 ? 76 : 0) + 22;
}

ZipReader::~ZipReader() { delete own_; }

bool ZipReader::read(uint64_t off, uint64_t n, std::string& out, std::string& err) {
    out.clear();
    if (off + n > size_) { err = "cut short"; return false; }
    if (!src_->read(off, n, [&](const char* p, size_t k) { out.append(p, k); }, err)) return false;
    if (out.size() != n) { err = "cut short"; return false; }
    return true;
}

bool ZipReader::open(const std::string& path, std::string& err) {
    auto* f = new FileSource();
    own_ = f;
    f->fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (f->fd < 0) { err = strerror(errno); return false; }
    // read from the device, not what is cached of the file
    posix_fadvise(f->fd, 0, 0, POSIX_FADV_DONTNEED);
    struct stat st;
    fstat(f->fd, &st);
    f->sz = st.st_size;
    return open(f, err);
}

bool ZipReader::open(RangeSource* src, std::string& err) {
    src_ = src;
    size_ = src->size();
    size_t tail = (size_t)std::min<uint64_t>(size_, 65557);
    std::string t, e2;
    if (tail < 22 || !read(size_ - tail, tail, t, e2)) { err = "not a zip archive" + (e2.empty() ? "" : " (" + e2 + ")"); return false; }
    const unsigned char* b = (const unsigned char*)t.data();
    size_t eocd = std::string::npos;
    for (size_t i = tail - 22 + 1; i-- > 0;) if (get32(b + i) == 0x06054b50) { eocd = i; break; }
    if (eocd == std::string::npos) { err = "not a zip archive (no end record)"; return false; }
    uint64_t n = get16(b + eocd + 10), cd_size = get32(b + eocd + 12), cd_off = get32(b + eocd + 16);
    if ((n == 0xFFFF || cd_off == MAX32 || cd_size == MAX32) && eocd >= 20 && get32(b + eocd - 20) == 0x07064b50) {
        uint64_t rec = get64(b + eocd - 20 + 8);
        std::string r;
        if (!read(rec, 56, r, e2) || get32((const unsigned char*)r.data()) != 0x06064b50) { err = "damaged zip64 end record"; return false; }
        const unsigned char* q = (const unsigned char*)r.data();
        n = get64(q + 32); cd_size = get64(q + 40); cd_off = get64(q + 48);
    }
    if (cd_off + cd_size > size_) { err = "damaged central directory"; return false; }
    std::string cd;
    if (!read(cd_off, cd_size, cd, e2)) { err = "can't read the central directory"; return false; }
    const unsigned char* p = (const unsigned char*)cd.data();
    size_t i = 0;
    for (uint64_t k = 0; k < n; k++) {
        if (i + 46 > cd.size() || get32(p + i) != 0x02014b50) { err = "damaged central directory"; return false; }
        ZipEntry e;
        e.flags = get16(p + i + 8);
        e.method = get16(p + i + 10);
        e.crc = get32(p + i + 16);
        e.csize = get32(p + i + 20);
        e.usize = get32(p + i + 24);
        size_t nl = get16(p + i + 28), xl = get16(p + i + 30), cl = get16(p + i + 32);
        e.offset = get32(p + i + 42);
        if (i + 46 + nl + xl + cl > cd.size()) { err = "damaged central directory"; return false; }
        e.name = cd.substr(i + 46, nl);
        // zip64 extra: the 32-bit fields that are 0xFFFFFFFF, in order
        size_t x = i + 46 + nl, xe = x + xl;
        while (x + 4 <= xe) {
            uint16_t id = get16(p + x), sz = get16(p + x + 2);
            if (id == 0x0001) {
                size_t q = x + 4;
                if (e.usize == MAX32 && q + 8 <= x + 4 + sz) { e.usize = get64(p + q); q += 8; }
                if (e.csize == MAX32 && q + 8 <= x + 4 + sz) { e.csize = get64(p + q); q += 8; }
                if (e.offset == MAX32 && q + 8 <= x + 4 + sz) { e.offset = get64(p + q); q += 8; }
            }
            x += 4 + sz;
        }
        entries_.push_back(e);
        i += 46 + nl + xl + cl;
    }
    return true;
}

const ZipEntry* ZipReader::find(const std::string& name) const {
    for (auto& e : entries_) if (e.name == name) return &e;
    return nullptr;
}

bool ZipReader::extract(const ZipEntry& e, const std::function<void(const char*, size_t)>& sink, std::string& err) {
    std::string h, e2;
    if (!read(e.offset, 30, h, e2) || get32((const unsigned char*)h.data()) != 0x04034b50) { err = e.name + ": damaged local header"; return false; }
    const unsigned char* hp = (const unsigned char*)h.data();
    uint64_t pos = e.offset + 30 + get16(hp + 26) + get16(hp + 28);
    if (pos + e.csize > size_) { err = e.name + ": cut short"; return false; }
    if (e.method != 0 && e.method != 8) { err = e.name + ": unknown compression"; return false; }
    if (e.csize == 0) {
        if (e.usize != 0 || e.crc != 0) { err = e.name + ": checksum (CRC) doesn't match"; return false; }
        return true;
    }
    uint32_t crc = crc32(0, nullptr, 0);
    uint64_t total = 0, got_in = 0;
    unsigned char o[65536];
    z_stream z{};
    if (e.method == 8 && inflateInit2(&z, -15) != Z_OK) { err = "zlib"; return false; }
    bool ok = true;
    int r = Z_OK;
    // one read of the whole entry: on a remote that is one request
    bool rd = src_->read(pos, e.csize, [&](const char* p, size_t n) {
        if (!ok) return;
        got_in += n;
        if (e.method == 0) { crc = crc32(crc, (const Bytef*)p, (uInt)n); sink(p, n); total += n; return; }
        z.next_in = (Bytef*)p;
        z.avail_in = (uInt)n;
        while (z.avail_in > 0 && r != Z_STREAM_END) {
            z.next_out = o;
            z.avail_out = sizeof o;
            r = inflate(&z, Z_NO_FLUSH);
            if (r != Z_OK && r != Z_STREAM_END) { err = e.name + ": damaged data"; ok = false; return; }
            size_t got = sizeof o - z.avail_out;
            crc = crc32(crc, o, (uInt)got);
            sink((const char*)o, got);
            total += got;
        }
    }, e2);
    if (e.method == 8) inflateEnd(&z);
    if (!ok) return false;
    if (!rd || got_in != e.csize) { err = e.name + ": read error" + (e2.empty() ? "" : " (" + e2 + ")"); return false; }
    if (total != e.usize || crc != e.crc) { err = e.name + ": checksum (CRC) doesn't match"; return false; }
    return true;
}

bool ZipReader::extract_all(const ZipEntry& e, std::string& out, std::string& err) {
    out.clear();
    return extract(e, [&](const char* p, size_t n) { out.append(p, n); }, err);
}
