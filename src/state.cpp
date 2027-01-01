// The snapshot (every file on the stick with size, date and checksum) and the state (alarms,
// accepted files, read speeds, targets), both kept as self-checked pairs on the stick (store.cpp)
#include "unflash.h"

#include <cstdlib>

std::string snapshot_body(const Snapshot& s) {
    std::string b;
    for (auto& [path, e] : s)
        b += e.sha + "\t" + std::to_string(e.size) + "\t" + std::to_string(e.mtime) + "\t" + esc_field(path) + (e.fresh ? "\tfresh" : "") + "\n";
    return b;
}

bool parse_snapshot(const std::string& body, Snapshot& s) {
    s.clear();
    for (auto& line : split(body, '\n')) {
        if (line.empty()) continue;
        auto f = split(line, '\t');
        if (f.size() != 4 && !(f.size() == 5 && f[4] == "fresh")) return false;
        Entry e;
        e.sha = f[0];
        e.size = strtoull(f[1].c_str(), nullptr, 10);
        e.mtime = strtoll(f[2].c_str(), nullptr, 10);
        e.fresh = f.size() == 5;
        s[unesc_field(f[3])] = e;
    }
    return true;
}

bool load_snapshot(Snapshot& s, StoreInfo* info) {
    std::string body;
    if (!store_read("snapshot", body, info)) return false;
    return parse_snapshot(body, s);
}

bool save_snapshot(const Snapshot& s, std::string& err) { return store_write("snapshot", snapshot_body(s), err); }

static std::string row(std::initializer_list<std::string> f) {
    std::string r;
    for (auto& x : f) r += (r.empty() ? "" : "\t") + esc_field(x);
    return r + "\n";
}

bool save_state(const State& st, std::string& err) {
    std::string b = row({"last", std::to_string(st.last_quick), std::to_string(st.last_full), std::to_string(st.last_full_ok),
                         std::to_string(st.files), std::to_string(st.bytes), st.last_full_result, st.content,
                         std::to_string(st.content_since)});
    for (auto& [k, a] : st.alarms)
        b += row({"alarm", a.key, a.kind, a.path, a.text, std::to_string(a.first), std::to_string(a.notified), a.warning ? "1" : "0"});
    for (auto& [p, h] : st.accepted) b += row({"accepted", p, h});
    for (auto& [t, v] : st.speeds) { char x[32]; snprintf(x, sizeof x, "%.2f", v); b += row({"speed", std::to_string(t), x}); }
    for (auto& [id, n] : st.pinned) b += row({"pinned", std::to_string(id), n});
    for (auto& [id, t] : st.targets)
        b += row({"target", std::to_string(id), std::to_string(t.last_try), std::to_string(t.last_ok), std::to_string(t.last_verify),
                  t.ok ? "1" : "0", t.last_result, t.content, t.verify_ok ? "1" : "0", t.verify_result});
    for (auto& [id, t] : st.targets)
        for (auto& v : t.versions)
            b += row({"version", std::to_string(id), v.name, std::to_string(v.time), std::to_string(v.size), std::to_string((int)v.status),
                      v.full < 0 ? "" : std::to_string(v.full)});
    return store_write("state", b, err);
}

bool load_state(State& st, std::string& note) {
    st = State();
    std::string body;
    StoreInfo info;
    if (!store_read("state", body, &info)) { note = info.note; return false; }
    note = info.note;
    for (auto& line : split(body, '\n')) {
        if (line.empty()) continue;
        auto raw = split(line, '\t');
        std::vector<std::string> f;
        for (auto& x : raw) f.push_back(unesc_field(x));
        auto n = [&](size_t i) { return i < f.size() ? strtoll(f[i].c_str(), nullptr, 10) : 0; };
        auto s = [&](size_t i) { return i < f.size() ? f[i] : std::string(); };
        if (f[0] == "last") {
            st.last_quick = n(1); st.last_full = n(2); st.last_full_ok = n(3);
            st.files = n(4); st.bytes = n(5); st.last_full_result = s(6);
            st.content = s(7); st.content_since = n(8);
        } else if (f[0] == "alarm") {
            Alarm a;
            a.key = s(1); a.kind = s(2); a.path = s(3); a.text = s(4); a.first = n(5); a.notified = n(6); a.warning = s(7) == "1";
            st.alarms[a.key] = a;
        } else if (f[0] == "accepted") st.accepted[s(1)] = s(2);
        else if (f[0] == "speed") st.speeds.push_back({n(1), atof(s(2).c_str())});
        else if (f[0] == "pinned") st.pinned[(int)n(1)] = s(2);
        else if (f[0] == "target") {
            TargetState t;
            t.last_try = n(2); t.last_ok = n(3); t.last_verify = n(4); t.ok = s(5) == "1"; t.last_result = s(6); t.content = s(7);
            t.verify_ok = s(8) != "0"; t.verify_result = s(9);
            // older versions kept a failed verify as the backup's result
            if (!t.ok && starts_with(t.last_result, "Not verified")) { t.verify_ok = false; t.verify_result = t.last_result; t.ok = true; t.last_result.clear(); }
            t.versions = st.targets[(int)n(1)].versions;
            st.targets[(int)n(1)] = t;
        } else if (f[0] == "version") {
            Version v;
            v.name = s(2); v.time = n(3); v.size = n(4);
            int k = (int)n(5);
            v.status = k == 1 ? Version::OK : k == 2 ? Version::DAMAGED : Version::UNVERIFIED;
            v.full = s(6).empty() ? -1 : (int)n(6);
            st.targets[(int)n(1)].versions.push_back(v);
        }
    }
    return true;
}

// an alarm about the stick's content (not a warning): backups stop, nothing is pruned
bool has_damage_alarm(const State& st) {
    for (auto& [k, a] : st.alarms) if (!a.warning) return true;
    return false;
}
