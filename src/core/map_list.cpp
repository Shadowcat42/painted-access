#include "core/map_list.h"

#include <algorithm>
#include <charconv>
#include <format>

namespace e33::core {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// Takes the text up to `end` off the front.
std::string_view cut(std::string_view& s, std::string_view end) {
    const size_t at = s.find_first_of(end);
    const auto out = s.substr(0, at);
    s = at == std::string_view::npos ? std::string_view{} : s.substr(at + 1);
    return out;
}

template <class T>
bool number(std::string_view s, T& out) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return !s.empty() && r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

}  // namespace

std::string ListedMap::level() const { return file.substr(0, file.find('.')); }

bool map_file_name(std::string_view name) {
    if (!name.ends_with(".map") || name.size() < 5 || name.size() > 120 || name.front() == '.' || name.find("..") != std::string_view::npos) return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

std::optional<std::vector<ListedMap>> parse_map_list(std::string_view text) {
    std::vector<ListedMap> out;
    while (!text.empty()) {
        auto line = trim(cut(text, "\n"));
        if (line.empty() || line.front() == '#') continue;
        ListedMap m;
        m.sha256 = lower(cut(line, " \t"));
        line = trim(line);
        const auto bytes = cut(line, " \t");
        line = trim(line);
        const auto rules = cut(line, " \t");
        m.file = trim(line);
        if (m.sha256.size() != 64 || m.sha256.find_first_not_of("0123456789abcdef") != std::string::npos || !number(bytes, m.bytes) ||
            !number(rules, m.rules) || !map_file_name(m.file)) {
            return std::nullopt;
        }
        out.push_back(std::move(m));
    }
    if (out.empty()) return std::nullopt;
    return out;
}

std::string map_list_text(const std::vector<ListedMap>& maps) {
    std::string out;
    for (const auto& m : maps) out += std::format("{}  {}  {}  {}\n", m.sha256, m.bytes, m.rules, m.file);
    return out;
}

uint64_t MapPlan::bytes() const {
    uint64_t n = 0;
    for (const auto& m : fetch) n += m.bytes;
    return n;
}

MapPlan plan_maps(const std::vector<ListedMap>& listed, const std::vector<LocalMap>& here,
                  const std::function<bool(std::string_view level, uint32_t rules)>& usable) {
    MapPlan p;
    for (const auto& m : listed) {
        const auto same = [&](const LocalMap& l) { return lower(l.file) == lower(m.file) && l.sha256 == m.sha256; };
        if (usable(m.level(), m.rules) && std::none_of(here.begin(), here.end(), same)) p.fetch.push_back(m);
    }
    for (const auto& l : here) {
        const auto named = [&](const ListedMap& m) { return lower(l.file) == lower(m.file); };
        if (std::none_of(listed.begin(), listed.end(), named)) p.remove.push_back(l.file);
    }
    return p;
}

MapAnswer parse_map_answer(std::string_view text) {
    MapAnswer a;
    while (!text.empty()) {
        auto line = trim(cut(text, "\n"));
        if (line.empty() || line.front() == '#' || line.find('=') == std::string_view::npos) continue;
        const auto key = trim(cut(line, "="));
        const auto value = trim(line);
        if (key == "wanted" && (value == "yes" || value == "no")) a.wanted = value == "yes";
        else if (key == "asked") a.asked = value;
        else if (key == "when") a.before = value == "before";
        else if (key == "complete") a.complete = value == "yes";
    }
    return a;
}

std::string map_answer_text(const MapAnswer& a) {
    std::string out = "# Whether Painted Access downloads its ready-made maps. Delete this file to be asked again.\n";
    if (a.wanted) out += std::format("wanted = {}\n", *a.wanted ? "yes" : "no");
    if (!a.asked.empty()) out += "asked = " + a.asked + "\n";
    if (a.wanted.value_or(false)) out += std::format("when = {}\n", a.before ? "before" : "playing");
    if (a.complete) out += "complete = yes\n";
    return out;
}

bool ask_for_maps(const MapAnswer& a, std::string_view version) { return !a.wanted || (!*a.wanted && a.asked != version); }

bool wait_for_maps(const MapAnswer& a) { return a.wanted.value_or(false) && a.before && !a.complete; }

bool fetch_maps(const MapAnswer& a, bool update_check) { return a.wanted.value_or(false) && (update_check || !a.complete); }

}  // namespace e33::core
