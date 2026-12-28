#include "core/update.h"

#include <algorithm>
#include <charconv>
#include <format>

#include "core/json.h"
#include "core/strings.h"

namespace e33::core::update {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::optional<int> to_int(std::string_view s) {
    if (s.empty() || (s.size() > 1 && s[0] == '0')) return std::nullopt;
    int v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || end != s.data() + s.size()) return std::nullopt;
    return v;
}

bool all_digits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == sep) {
            out.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return out;
}

// PowerShell single-quoted string: nothing inside is expanded; a quote is doubled.
std::string ps_quote(std::string_view s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "''";
        else out += c;
    }
    out += '\'';
    return out;
}

}  // namespace

std::string Version::str() const {
    std::string s = std::format("{}.{}.{}", major, minor, patch);
    if (!pre.empty()) s += "-" + pre;
    return s;
}

std::optional<Version> parse_version(std::string_view text) {
    text = trim(text);
    if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) text.remove_prefix(1);
    std::string_view core = text;
    std::string_view pre;
    if (const size_t dash = text.find('-'); dash != std::string_view::npos) {
        core = text.substr(0, dash);
        pre = text.substr(dash + 1);
        if (pre.empty()) return std::nullopt;
        for (auto id : split(pre, '.')) {
            if (id.empty()) return std::nullopt;
            for (char c : id) {
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-')) return std::nullopt;
            }
        }
    }
    const auto parts = split(core, '.');
    if (parts.size() != 3) return std::nullopt;
    const auto a = to_int(parts[0]), b = to_int(parts[1]), c = to_int(parts[2]);
    if (!a || !b || !c) return std::nullopt;
    return Version{*a, *b, *c, std::string(pre)};
}

int compare(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.pre == b.pre) return 0;
    if (a.pre.empty()) return 1;   // a release outranks its pre-releases
    if (b.pre.empty()) return -1;
    const auto x = split(a.pre, '.'), y = split(b.pre, '.');
    for (size_t i = 0; i < x.size() && i < y.size(); ++i) {
        if (x[i] == y[i]) continue;
        const bool xn = all_digits(x[i]), yn = all_digits(y[i]);
        if (xn && yn) {
            if (x[i].size() != y[i].size()) return x[i].size() < y[i].size() ? -1 : 1;
            return x[i] < y[i] ? -1 : 1;
        }
        if (xn != yn) return xn ? -1 : 1;  // numeric identifiers sort first
        return x[i] < y[i] ? -1 : 1;
    }
    if (x.size() == y.size()) return 0;
    return x.size() < y.size() ? -1 : 1;
}

std::string spoken_version(const Version& v) {
    std::string s;
    std::string_view pre = v.pre;
    if (v.dev()) {
        s = strings::test_build;
        pre.remove_prefix(3);  // "dev"
    } else {
        s = std::format("{}.{}", v.major, v.minor);
        if (v.patch) s += std::format(".{}", v.patch);
        if (!pre.empty()) s += ' ';
    }
    for (char c : pre) s += c == '.' ? ' ' : c;
    return s;
}

const Asset* Release::asset(std::string_view name) const {
    for (const auto& a : assets) {
        if (a.name == name) return &a;
    }
    return nullptr;
}

std::optional<std::vector<Release>> parse_releases(std::string_view json_text, std::string* error) {
    const auto doc = json::parse(json_text, error);
    if (!doc) return std::nullopt;
    if (!doc->is_array()) {
        if (error) *error = "not a list of releases";
        return std::nullopt;
    }
    std::vector<Release> out;
    for (const auto& r : doc->items()) {
        if (r["draft"].boolean()) continue;
        const auto v = parse_version(r["tag_name"].str());
        if (!v) continue;
        Release rel;
        rel.version = *v;
        rel.prerelease = r["prerelease"].boolean();
        rel.notes = r["body"].str();
        for (const auto& a : r["assets"].items()) {
            rel.assets.push_back({a["name"].str(), a["browser_download_url"].str()});
        }
        out.push_back(std::move(rel));
    }
    return out;
}

std::string plain_notes(std::string_view markdown) {
    std::vector<std::string> paras;
    bool in_bullet = false;
    for (auto raw : split(markdown, '\n')) {
        const auto line = trim(raw);
        if (line.empty()) {
            in_bullet = false;
            continue;
        }
        const bool indented = raw.starts_with(' ') || raw.starts_with('\t');
        if (line.starts_with("- ") || line.starts_with("* ")) {
            paras.emplace_back(trim(line.substr(2)));
            in_bullet = true;
        } else if (line.starts_with('#')) {
            const size_t text = line.find_first_not_of('#');
            if (text != std::string_view::npos) paras.emplace_back(trim(line.substr(text)));
            in_bullet = false;
        } else if (in_bullet && indented && !paras.empty()) {
            paras.back() += " ";
            paras.back() += line;  // a bullet's wrapped line
        } else {
            paras.emplace_back(line);
            in_bullet = false;
        }
    }
    std::string out;
    for (const auto& p : paras) {
        if (!out.empty()) out += "\r\n";
        out += p;
    }
    return out;
}

std::optional<Offer> choose(const std::vector<Release>& releases, const Version& installed,
                            const std::optional<Version>& skipped) {
    std::vector<const Release*> newer;
    for (const auto& r : releases) {
        if (r.prerelease || !r.version.stable()) continue;
        if (compare(r.version, installed) > 0) newer.push_back(&r);
    }
    if (newer.empty()) return std::nullopt;
    std::sort(newer.begin(), newer.end(), [](const Release* a, const Release* b) { return compare(a->version, b->version) > 0; });
    if (skipped && compare(newer.front()->version, *skipped) <= 0) return std::nullopt;

    Offer offer{*newer.front(), {}};
    for (const Release* r : newer) {
        if (!offer.changelog.empty()) offer.changelog += "\r\n\r\n";
        offer.changelog += strings::update_version_heading(r->version.str());
        const auto notes = plain_notes(r->notes);
        if (!notes.empty()) offer.changelog += "\r\n" + notes;
    }
    return offer;
}

std::string installer_name(const Version& v) { return std::format("PaintedAccess-Setup-{}.exe", v.str()); }

std::optional<std::string> sha256_for(std::string_view sums, std::string_view file) {
    for (auto raw : split(sums, '\n')) {
        const auto line = trim(raw);
        const size_t space = line.find_first_of(" \t");
        if (space == std::string_view::npos) continue;
        const auto hex = line.substr(0, space);
        auto name = trim(line.substr(space));
        if (name.starts_with('*')) name.remove_prefix(1);  // binary-mode marker
        if (name != file || hex.size() != 64) continue;
        std::string out;
        for (char c : hex) {
            if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return std::nullopt;
            out += c;
        }
        return out;
    }
    return std::nullopt;
}

State parse_state(std::string_view text) {
    State s;
    for (auto raw : split(text, '\n')) {
        const auto line = trim(raw);
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const auto key = trim(line.substr(0, eq));
        if (key == "april") s.april = to_int(trim(line.substr(eq + 1)));
        const auto v = parse_version(line.substr(eq + 1));
        if (key == "skipped") s.skipped = v;
        else if (key == "installing") s.installing = v;
        else if (key == "requested") s.requested = v;
    }
    return s;
}

std::string state_text(const State& s) {
    std::string out = "# Painted Access updater state. Delete this file to forget a skipped version.\n";
    if (s.skipped) out += "skipped = " + s.skipped->str() + "\n";
    if (s.installing) out += "installing = " + s.installing->str() + "\n";
    if (s.requested) out += "requested = " + s.requested->str() + "\n";
    if (s.april) out += std::format("april = {}\n", *s.april);
    return out;
}

bool april_fools(int year, int month, int day, const State& s) {
    return month == 4 && day == 1 && (!s.april || *s.april != year);
}

std::string helper_script(const HelperPlan& p) {
    const std::string args =
        std::format("/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR=\"{}\" /LOG=\"{}\"", p.game_root, p.install_log);
    std::string s;
    s += "$ErrorActionPreference = 'SilentlyContinue'\n";
    s += std::format("Wait-Process -Id {}\n", p.pid);
    s += std::format("try {{ Start-Process -FilePath {} -ArgumentList {} -Verb RunAs -Wait }} catch {{}}\n",
                     ps_quote(p.installer), ps_quote(args));
    s += std::format("Remove-Item -LiteralPath {} -Force\n", ps_quote(p.installer));
    if (p.relaunch_args.empty()) s += std::format("Start-Process {}\n", ps_quote(p.relaunch));
    else s += std::format("Start-Process -FilePath {} -ArgumentList {}\n", ps_quote(p.relaunch), ps_quote(p.relaunch_args));
    return s;
}

std::string base64(std::string_view bytes) {
    static constexpr char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 3 <= bytes.size(); i += 3) {
        const uint32_t n = (static_cast<uint8_t>(bytes[i]) << 16) | (static_cast<uint8_t>(bytes[i + 1]) << 8) | static_cast<uint8_t>(bytes[i + 2]);
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += kTable[(n >> 6) & 63];
        out += kTable[n & 63];
    }
    if (const size_t rest = bytes.size() - i) {
        uint32_t n = static_cast<uint8_t>(bytes[i]) << 16;
        if (rest == 2) n |= static_cast<uint8_t>(bytes[i + 1]) << 8;
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += rest == 2 ? kTable[(n >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

}  // namespace e33::core::update
