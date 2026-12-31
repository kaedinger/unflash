// Zip archives: written in one pass while the check reads the stick (data descriptors, as Unraid's
// own streamed flash backup), read back for verifying and for restoring single files
#pragma once
#include "unflash.h"

struct ZipEntryOut;

// A file to read from at any offset: a local file, or a file on an rclone remote
struct RangeSource {
    virtual ~RangeSource() {}
    virtual uint64_t size() = 0;
    // n bytes from off into sink (n = 0: to the end)
    virtual bool read(uint64_t off, uint64_t n, const std::function<void(const char*, size_t)>& sink, std::string& err) = 0;
};

// a file in a target's place
struct PlaceSource : RangeSource {
    Place* p;
    std::string name;
    uint64_t sz;
    PlaceSource(Place* pl, const std::string& n, uint64_t s) : p(pl), name(n), sz(s) {}
    uint64_t size() override { return sz; }
    bool read(uint64_t off, uint64_t n, const std::function<void(const char*, size_t)>& sink, std::string& err) override;
};

// the exact size of a zip that ZipWriter writes with stored_all, for these files (name, size), without its comment
uint64_t zip_stored_size(const std::vector<std::pair<std::string, uint64_t>>& files);

class ZipWriter : public FileSink {
  public:
    ZipWriter(int fd, bool skip_bz) : fd_(fd), skip_bz_(skip_bz) {}
    // nothing deflated; with a size, the zip's comment fills it up to exactly that size (an upload
    // that announces its size first), or finish() fails if what was read doesn't fit
    void stored_all(uint64_t exact_size) { stored_all_ = true; exact_ = exact_size; }
    ~ZipWriter();
    bool wants(const std::string& rel) override;
    void begin(const std::string& rel, uint64_t size, int64_t mtime) override;
    void data(const char* p, size_t n) override;
    void end(bool ok) override;
    void add(const std::string& name, const std::string& content, int64_t mtime);
    bool finish();                  // central directory; flushes
    bool failed() const { return !err_.empty(); }
    const std::string& error() const { return err_; }
    std::string sha256() { return whole_.hex(); }   // of the whole archive, after finish()
    uint64_t size() const { return off_; }
  private:
    void out(const void* p, size_t n);
    void flush();
    int fd_;
    bool skip_bz_;
    bool stored_all_ = false;
    uint64_t exact_ = 0;
    uint64_t off_ = 0;
    std::string buf_, err_;
    Sha256 whole_;
    struct Cd { std::string name; uint16_t method, flags; uint32_t crc, dos; uint64_t csize, usize, offset; int64_t mtime; };
    std::vector<Cd> cd_;
    Cd cur_{};
    void* z_ = nullptr;   // z_stream while deflating
    bool open_ = false;
};

struct ZipEntry {
    std::string name;
    uint16_t method = 0, flags = 0;
    uint32_t crc = 0;
    uint64_t csize = 0, usize = 0, offset = 0;
};

class ZipReader {
  public:
    bool open(const std::string& path, std::string& err);
    bool open(RangeSource* src, std::string& err);   // src stays the caller's
    ~ZipReader();
    const std::vector<ZipEntry>& entries() const { return entries_; }
    const ZipEntry* find(const std::string& name) const;
    // the entry's content into sink; checks its CRC
    bool extract(const ZipEntry& e, const std::function<void(const char*, size_t)>& sink, std::string& err);
    bool extract_all(const ZipEntry& e, std::string& out, std::string& err);
  private:
    bool read(uint64_t off, uint64_t n, std::string& out, std::string& err);
    RangeSource* src_ = nullptr;
    RangeSource* own_ = nullptr;
    uint64_t size_ = 0;
    std::vector<ZipEntry> entries_;
};
