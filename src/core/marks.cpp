#include "core/marks.h"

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

}  // namespace e33::core
