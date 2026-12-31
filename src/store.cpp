// Unflash's own files on the stick (snapshot, state, log), each kept twice: NAME.a and NAME.b.
// Every copy starts with a header holding its generation and the SHA-256 of its body, so a copy
// cut short or changed on the stick is recognised and never used. A new generation always
// replaces the older copy (even generations go to .a, odd ones to .b), so the newer one stays
// whole while writing. A damaged copy is rewritten from the good one when it is read.
#include "unflash.h"

#include <cstdlib>

bool g_page_read = false;

static std::string slot(const std::string& name, uint64_t gen) {
    return g_paths.data + "/" + name + (gen % 2 == 0 ? ".a" : ".b");
}

static std::string header(const std::string& name, uint64_t gen, const std::string& body) {
    return "UNFLASH " + name + " gen=" + std::to_string(gen) + " len=" + std::to_string(body.size()) +
           " sha256=" + sha256_hex(body) + "\n";
}

// a copy: its body and generation, if its header and checksum hold
static bool read_copy(const std::string& path, const std::string& name, std::string& body, uint64_t& gen) {
    std::string all, err;
    if (g_page_read ? !read_file(path, all) : !read_uncached_all(path, all, err)) return false;
    size_t nl = all.find('\n');
    if (nl == std::string::npos) return false;
    std::string head = all.substr(0, nl);
    auto f = split(head, ' ');
    if (f.size() != 5 || f[0] != "UNFLASH" || f[1] != name || !starts_with(f[2], "gen=") ||
        !starts_with(f[3], "len=") || !starts_with(f[4], "sha256="))
        return false;
    body = all.substr(nl + 1);
    if (std::to_string(body.size()) != f[3].substr(4)) return false;
    if (sha256_hex(body) != f[4].substr(7)) return false;
    gen = strtoull(f[2].c_str() + 4, nullptr, 10);
    return true;
}

static bool read_pair(const std::string& name, std::string& body, StoreInfo* info, bool repair) {
    std::string ba, bb;
    uint64_t ga = 0, gb = 0;
    std::string pa = g_paths.data + "/" + name + ".a", pb = g_paths.data + "/" + name + ".b";
    bool va = read_copy(pa, name, ba, ga), vb = read_copy(pb, name, bb, gb);
    bool ea = exists(pa), eb = exists(pb);
    StoreInfo i;
    i.valid = va + vb;
    if (!va && !vb) {
        if (ea || eb) i.note = "both copies of " + name + " are damaged";
        if (info) *info = i;
        return false;
    }
    bool use_a = va && (!vb || ga > gb);
    body = use_a ? ba : bb;
    i.gen = use_a ? ga : gb;
    if (!(va && vb) && repair && !g_page_read && i.gen > 0) {
        // the other copy is damaged, or not there yet (after the first write): written as the
        // generation before, so the next write goes to it and the good one stays
        bool damaged = use_a ? eb : ea;
        std::string err;
        if (write_verified(slot(name, i.gen - 1), header(name, i.gen - 1, body) + body, err)) {
            i.repaired = damaged;
            if (damaged) i.note = "one copy of " + name + " was damaged and has been rewritten";
        } else if (damaged) i.note = "one copy of " + name + " is damaged and can't be rewritten: " + err;
    }
    if (info) *info = i;
    return true;
}

bool store_read(const std::string& name, std::string& body, StoreInfo* info) { return read_pair(name, body, info, true); }

bool store_write(const std::string& name, const std::string& body, std::string& err) {
    if (!mkdirs(g_paths.data)) { err = "can't create " + g_paths.data; return false; }
    std::string cur;
    StoreInfo i;
    uint64_t gen = read_pair(name, cur, &i, false) ? i.gen + 1 : 1;   // goes over the older or damaged copy
    // if both copies are damaged, gen 1 goes to .b and .a stays damaged until the next write
    return write_verified(slot(name, gen), header(name, gen, body) + body, err);
}
