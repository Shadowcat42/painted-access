#include "core/marks.h"

#include <algorithm>
#include <charconv>
#include <format>

#include "core/strings.h"

namespace e33::core {

namespace {

std::string clean(std::string_view name) {
    std::string s(name);
    for (char& c : s) {
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
    }
    const size_t a = s.find_first_not_of(' ');
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(' ');
    return s.substr(a, b - a + 1);
}

bool number(std::string_view s, double& out) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

}  // namespace

std::vector<size_t> Marks::in_level(std::string_view level) const {
    std::vector<size_t> out;
    for (size_t i = 0; i < marks_.size(); ++i) {
        if (marks_[i].level == level) out.push_back(i);
    }
    return out;
}

std::string Marks::default_name(std::string_view level) const {
    for (int n = 1;; ++n) {
        const std::string name = strings::numbered(strings::mark, n);
        bool used = false;
        for (const auto& m : marks_) used = used || (m.level == level && m.name == name);
        if (!used) return name;
    }
}

size_t Marks::add(Mark m) {
    m.name = clean(m.name);
    if (m.name.empty()) m.name = default_name(m.level);
    marks_.push_back(std::move(m));
    return marks_.size() - 1;
}

void Marks::remove(size_t index) {
    if (index < marks_.size()) marks_.erase(marks_.begin() + static_cast<std::ptrdiff_t>(index));
}

void Marks::rename(size_t index, std::string_view name) {
    if (index >= marks_.size()) return;
    std::string n = clean(name);
    marks_[index].name = n.empty() ? marks_[index].name : std::move(n);
}

std::string Marks::text() const {
    std::string s = "# Painted Access marks: level, x, y, z, camera yaw, name (tab-separated).\n";
    for (const auto& m : marks_) s += std::format("{}\t{:.0f}\t{:.0f}\t{:.0f}\t{:.0f}\t{}\n", m.level, m.x, m.y, m.z, m.yaw, m.name);
    return s;
}

Marks Marks::parse(std::string_view text, int* bad) {
    Marks out;
    int skipped = 0;
    while (!text.empty()) {
        const size_t eol = text.find('\n');
        std::string_view line = text.substr(0, eol);
        text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.starts_with("\xEF\xBB\xBF")) line.remove_prefix(3);
        if (line.empty() || line.front() == '#') continue;
        std::vector<std::string_view> f;
        for (size_t at = 0; f.size() < 5;) {
            const size_t tab = line.find('\t', at);
            if (tab == std::string_view::npos) break;
            f.push_back(line.substr(at, tab - at));
            at = tab + 1;
            if (f.size() == 5) f.push_back(line.substr(at));
        }
        Mark m;
        if (f.size() != 6 || f[0].empty() || !number(f[1], m.x) || !number(f[2], m.y) || !number(f[3], m.z) || !number(f[4], m.yaw)) {
            ++skipped;
            continue;
        }
        m.level = std::string(f[0]);
        m.name = clean(f[5]);
        if (m.name.empty()) {
            ++skipped;
            continue;
        }
        out.marks_.push_back(std::move(m));
    }
    if (bad) *bad = skipped;
    return out;
}

// ---- Hidden things ----

const HiddenThing* HiddenThings::find(std::string_view level, std::string_view id) const {
    for (const auto& t : things_) {
        if (t.id == id && t.level == level) return &t;
    }
    return nullptr;
}

bool HiddenThings::any_in(std::string_view level) const {
    return std::any_of(things_.begin(), things_.end(), [&](const HiddenThing& t) { return t.level == level; });
}

void HiddenThings::add(HiddenThing t) {
    t.name = clean(t.name);
    remove(t.level, t.id);
    things_.push_back(std::move(t));
}

bool HiddenThings::remove(std::string_view level, std::string_view id) {
    return std::erase_if(things_, [&](const HiddenThing& t) { return t.id == id && t.level == level; }) > 0;
}

std::string HiddenThings::text(std::string_view what) const {
    std::string s = std::format("# Painted Access {}: level, id, x, y, z, name (tab-separated).\n", what);
    for (const auto& t : things_) s += std::format("{}\t{}\t{:.0f}\t{:.0f}\t{:.0f}\t{}\n", t.level, t.id, t.x, t.y, t.z, t.name);
    return s;
}

HiddenThings HiddenThings::parse(std::string_view text, int* bad) {
    HiddenThings out;
    int skipped = 0;
    while (!text.empty()) {
        const size_t eol = text.find('\n');
        std::string_view line = text.substr(0, eol);
        text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.starts_with("\xEF\xBB\xBF")) line.remove_prefix(3);
        if (line.empty() || line.front() == '#') continue;
        std::vector<std::string_view> f;
        size_t at = 0;
        for (size_t tab; f.size() < 5 && (tab = line.find('\t', at)) != std::string_view::npos; at = tab + 1) f.push_back(line.substr(at, tab - at));
        HiddenThing t;
        if (f.size() != 5 || f[0].empty() || f[1].empty() || !number(f[2], t.x) || !number(f[3], t.y) || !number(f[4], t.z)) {
            ++skipped;
            continue;
        }
        t.level = std::string(f[0]);
        t.id = std::string(f[1]);
        t.name = std::string(line.substr(at));
        out.add(std::move(t));
    }
    if (bad) *bad = skipped;
    return out;
}

// ---- Numbers for shared names ----

namespace {
// "Gestral Kid 2" -> "Gestral Kid"; empty if the name has no number at its end.
std::string_view before_number(std::string_view name) {
    const size_t cut = name.find_last_not_of("0123456789");
    if (cut == std::string_view::npos || cut == 0 || cut + 1 == name.size() || name[cut] != ' ') return {};
    return name.substr(0, cut);
}
}  // namespace

bool NameNumbers::meet(std::string_view level, const std::vector<Person>& people) {
    bool changed = false;
    const auto entry = [&](std::string_view id) {
        return std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.number > 0 && e.id == id && e.level == level; });
    };
    const auto taken = [&](std::string_view name, int n) {
        return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.number == n && e.name == name && e.level == level; });
    };
    const auto lowest = [&](std::string_view name) {
        int n = 1;
        while (taken(name, n)) ++n;
        return n;
    };
    for (const Person& p : people) {
        const std::string stem(before_number(clean(p.name)));
        if (stem.empty() || taken(stem, 0)) continue;
        entries_.push_back({std::string(level), {}, 0, stem});
        changed = true;
    }
    for (const Person& p : people) {
        const std::string name = clean(p.name);
        if (p.id.empty() || name.empty()) continue;
        if (const auto e = entry(p.id); e != entries_.end()) {
            if (e->name == name) continue;
            // Called something else now, such as in another language: the same number if nobody has it.
            const int n = taken(name, e->number) ? lowest(name) : e->number;
            e->name = name;
            e->number = n;
            changed = true;
            continue;
        }
        const bool shared = std::any_of(people.begin(), people.end(), [&](const Person& o) { return o.id != p.id && clean(o.name) == name; }) ||
                            std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.number > 0 && e.name == name && e.level == level; });
        if (!shared) continue;
        entries_.push_back({std::string(level), p.id, lowest(name), name});
        changed = true;
    }
    return changed;
}

std::string NameNumbers::label(std::string_view level, std::string_view id, std::string_view name) const {
    const Entry* mine = nullptr;
    for (const Entry& e : entries_) {
        if (!id.empty() && e.number > 0 && e.id == id && e.level == level) mine = &e;
    }
    if (!mine) return std::string(name);
    const bool games = !before_number(mine->name).empty() || std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) {
        return e.number == 0 && e.name == mine->name && e.level == level;
    });
    return games ? strings::own_number(mine->name, mine->number) : strings::numbered(mine->name, mine->number);
}

std::string NameNumbers::text() const {
    std::string s = "# Painted Access numbers for people who share a name: level, id, number, name (tab-separated).\n";
    for (const auto& e : entries_) s += std::format("{}\t{}\t{}\t{}\n", e.level, e.id, e.number, e.name);
    return s;
}

NameNumbers NameNumbers::parse(std::string_view text, int* bad) {
    NameNumbers out;
    int skipped = 0;
    while (!text.empty()) {
        const size_t eol = text.find('\n');
        std::string_view line = text.substr(0, eol);
        text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.starts_with("\xEF\xBB\xBF")) line.remove_prefix(3);
        if (line.empty() || line.front() == '#') continue;
        std::vector<std::string_view> f;
        size_t at = 0;
        for (size_t tab; f.size() < 3 && (tab = line.find('\t', at)) != std::string_view::npos; at = tab + 1) f.push_back(line.substr(at, tab - at));
        Entry e;
        double n = -1;
        if (f.size() == 3 && number(f[2], n) && n >= 0 && n < 100000) e = {std::string(f[0]), std::string(f[1]), static_cast<int>(n), clean(line.substr(at))};
        // Nobody twice, and no number twice for a name.
        const bool twice = std::any_of(out.entries_.begin(), out.entries_.end(), [&](const Entry& o) {
            return o.level == e.level && ((o.number == e.number && o.name == e.name) || (!e.id.empty() && o.id == e.id));
        });
        if (n < 0 || e.level.empty() || e.name.empty() || (e.number == 0) != e.id.empty() || twice) {
            ++skipped;
            continue;
        }
        out.entries_.push_back(std::move(e));
    }
    if (bad) *bad = skipped;
    return out;
}

std::string lasting_id(std::string_view name, std::string_view level_part) {
    if (name.empty()) return {};
    if (name.find("_UAID_") != std::string_view::npos) return std::string(name);
    double n = 0;
    if (const size_t cut = name.rfind('_'); cut != std::string_view::npos && number(name.substr(cut + 1), n) && n > 2.0e9) return {};
    return std::format("{}/{}", level_part, name);
}

}  // namespace e33::core
