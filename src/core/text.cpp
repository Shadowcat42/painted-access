#include <algorithm>
#include <cctype>
#include <format>
#include "core/strings.h"
#include "core/text.h"

namespace e33::core {

namespace {

bool is_ascii_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

IconResolver g_icons = nullptr;

}  // namespace

void set_icon_resolver(IconResolver r) { g_icons = r; }

namespace {
// Game icons with a fixed meaning, named from their id: Lune's stains in skill descriptions
// (`<img id="Stain_Earth"/>` -> "Earth Stain", Stain_Generic -> "Stain"). Only `img` tags: a
// `<keyword id="StatusEffect_Burn">Burn</>` styles its own word, which is read as it is (naming
// it too said "Burn Burn", 2026-12-15).
std::string game_icon(std::string_view tag) {
    if (!tag.starts_with("img")) return {};
    const size_t id = tag.find("id=\"");
    if (id == std::string_view::npos) return {};
    const size_t start = id + 4, end = tag.find('"', start);
    if (end == std::string_view::npos) return {};
    const std::string_view v = tag.substr(start, end - start);
    if (v == "Stain_Generic") return "Stain";
    if (v.starts_with("Stain_")) return std::string(v.substr(6)) + " Stain";
    // Skill cards put a condition's icon before its effect: "<Mark>: Applies 2 more Burns",
    // "<Rank B>: Increased damage", "<Offensive stance>: Applies 2 more Burn" (ST_MainCharacters_Skills).
    if (v == "StatusEffect_Mark") return "Marked";
    if (v.starts_with("Rank_")) return "Rank " + std::string(v.substr(5));
    if (v.starts_with("Stance_")) return std::string(v.substr(7)) + " Stance";
    return {};
}
}  // namespace

constexpr std::string_view kFromWeapon = "[<img id=\"FromWeapon\"";

std::string strip_rich_text(std::string_view in) {
    std::string last_icon;
    size_t last_icon_start = 0, last_icon_end = 0;
    int icon_count = 0;
    std::string out;
    out.reserve(in.size());
    size_t i = 0;
    while (i < in.size()) {
        const char c = in[i];
        // "[<img id="FromWeapon"></>]" (FL_UIHelpers.ParseSkillDescriptionText): the brackets only
        // frame the icon, so they go with it. Only combat's short descriptions have it; the menus'
        // long ones say "Uses weapon's element." (all 18 such skills), which is enough (user, 2026-12-20).
        if (in.substr(i).starts_with(kFromWeapon)) {
            if (const size_t close = in.find(']', i); close != std::string_view::npos) {
                out.push_back(' ');
                i = close + 1;
                continue;
            }
        }
        if (c == '<' && i + 1 < in.size()) {
            const char next = in[i + 1];
            // Tags start with a letter (`<Bold>`, `<img .../>`) or are the closer `</>` / `</Bold>`.
            if (is_ascii_alpha(next) || next == '/') {
                const size_t close = in.find('>', i + 1);
                if (close != std::string_view::npos) {
                    // An image tag stands for an icon; leave a space so neighbouring words don't merge.
                    out.push_back(' ');
                    const std::string_view tag = in.substr(i + 1, close - i - 1);
                    // Icons are self-closing (`<img id="x"/>`) or carry attributes; plain style tags
                    // (`<Bold>`) and closers don't.
                    const bool icon = next != '/' && (tag.ends_with('/') || tag.find('=') != std::string_view::npos);
                    if (icon) {
                        const std::string_view body = tag.ends_with('/') ? tag.substr(0, tag.size() - 1) : tag;
                        std::string words = game_icon(body);
                        if (words.empty() && g_icons) words = g_icons(body);
                        // "Rank <img Rank_S>" (the text says Rank itself): "Rank S", not "Rank Rank S".
                        if (const size_t sp = words.find(' '); sp != std::string::npos) {
                            const std::string_view first = std::string_view(words).substr(0, sp);
                            const size_t e = out.find_last_not_of(' ');
                            if (e != std::string::npos && e + 1 >= first.size() &&
                                std::string_view(out).substr(e + 1 - first.size(), first.size()) == first) {
                                words.erase(0, sp + 1);
                            }
                        }
                        if (!words.empty()) {
                            // The same icon twice in a row ("Earth Stain Earth Stain") is a count:
                            // "2 Earth Stains".
                            if (words == last_icon && out.find_first_not_of(' ', last_icon_end) == std::string::npos) {
                                ++icon_count;
                                out.resize(last_icon_start);
                                out += std::format("{} {}s", icon_count, words);
                            } else {
                                icon_count = 1;
                                last_icon_start = out.size();
                                out += words;
                            }
                            last_icon = words;
                            last_icon_end = out.size();
                            out.push_back(' ');
                        }
                    }
                    i = close + 1;
                    continue;
                }
            }
        }
        out.push_back(c);
        ++i;
    }
    return out;
}

std::string collapse_whitespace(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    bool pending_space = false;
    for (const char c : in) {
        if (is_space(c)) {
            pending_space = !out.empty();
            continue;
        }
        // A removed tag leaves a space before punctuation ("Burn ."): drop it.
        const bool closing = c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?';
        if (pending_space && !closing) out.push_back(' ');
        pending_space = false;
        out.push_back(c);
    }
    return out;
}

std::string clean_game_text(std::string_view in) {
    return collapse_whitespace(strip_rich_text(in));
}

bool contains_ignoring_case(std::string_view whole, std::string_view part) {
    if (part.empty()) return true;
    for (size_t i = 0; i + part.size() <= whole.size(); ++i) {
        if (iequals(whole.substr(i, part.size()), part)) return true;
    }
    return false;
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (ascii_lower(a[i]) != ascii_lower(b[i])) return false;
    }
    return true;
}

std::string gauge_words(std::string_view in) {
    auto digits = [](std::string_view d) {
        return !d.empty() && d.find_first_not_of("0123456789") == std::string_view::npos;
    };
    const size_t sep = in.find(", /");
    if (sep == std::string_view::npos) return std::string(in);
    const std::string_view a = in.substr(0, sep), b = in.substr(sep + 3);
    if (!digits(a) || !digits(b)) return std::string(in);
    return std::string(a) + " of " + std::string(b);
}

int bar_percent(double current, double max) {
    if (max <= 0 || current <= 0) return 0;
    if (current >= max) return 100;
    const int p = static_cast<int>(current * 100.0 / max + 0.5);
    return p < 1 ? 1 : (p > 99 ? 99 : p);
}

std::string element_from_texture(std::string_view texture) {
    // GetAttackElementTypeIcon's textures, by EAttackType: T_HUD_Icon_Element_PHYSICAL ... _VOID.
    constexpr std::string_view prefix = "T_HUD_Icon_Element_";
    if (!texture.starts_with(prefix) || texture.size() == prefix.size()) return {};
    std::string out(texture.substr(prefix.size()));
    for (size_t i = 1; i < out.size(); ++i) out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(out[i])));
    return out;
}

std::string tint_from_texture(std::string_view texture) {
    constexpr std::string_view prefix = "T_UI_";
    if (!texture.starts_with(prefix) || texture.size() < prefix.size() + 2) return {};
    const char grade = texture.back();
    const std::string_view kind = texture.substr(prefix.size(), texture.size() - prefix.size() - 1);
    const std::string_view name = kind == "HealingTint"  ? strings::healing_tint
                                  : kind == "EnergyTint" ? strings::energy_tint
                                  : kind == "ReviveTint" ? strings::revive_tint
                                                         : std::string_view{};
    if (name.empty()) return {};
    if (grade == 'A') return std::string(name);
    if (grade == 'B') return std::format("{} {}", strings::tint_small, name);
    if (grade == 'S') return std::format("{} {}", strings::tint_strong, name);
    return {};
}

std::string skill_icon(std::string_view texture) {
    // BP_SkillDataComponent_*.ModifySkillButton. Maelle's icon is the one stance the skill can switch
    // to (CanSwitchToStances; none when there are several): FL_jRPG_CustomFunctionLibrary.GetStanceIcon.
    static constexpr std::pair<std::string_view, std::string_view> kStances[] = {
        {"T_UI_Offensive", "Offensive Stance"}, {"T_UI_Defensive", "Defensive Stance"},
        {"T_UI_Virtuose", "Virtuose Stance"},   {"T_UI_Stanceless", "Stanceless"}};
    for (const auto& [tex, name] : kStances)
        if (texture == tex) return strings::switches_to(name);
    static constexpr std::pair<std::string_view, std::string_view> kOther[] = {
        {"T_UI_ScielCard_Sun", "Sun"}, {"T_UI_ScielCard_Moon", "Moon"}, {"T_UI_ScielCard_Twilight", "Twilight"},
        {"T_UI_ICON_Break", "Break"}};
    for (const auto& [tex, name] : kOther)
        if (texture == tex) return std::string(name);
    constexpr std::string_view rank = "T_UI_VersoRank_";
    if (texture.starts_with(rank)) return "Rank " + std::string(texture.substr(rank.size()));
    return {};
}

std::string stains_from_textures(const std::vector<std::string>& textures) {
    // The icon textures WBP_GenericElement_StainIconeOnly draws, by EAttackType (its SetStainType):
    // Fire, Ice (the texture says WATER), Lightning, Earth, Light.
    static constexpr std::pair<std::string_view, std::string_view> kTex[] = {
        {"T_UI_LuneStain_FIRE", "Fire"},           {"T_UI_LuneStain_WATER", "Ice"}, {"T_UI_LuneStain_LIGHTNING", "Lightning"},
        {"T_UI_LuneStain_EARTH", "Earth"},         {"T_UI_LuneStain_LIGHT", "Light"}};
    std::vector<std::pair<std::string_view, int>> runs;  // the game draws one icon per stain
    for (const std::string& t : textures)
        for (const auto& [tex, element] : kTex)
            if (t == tex) {
                if (!runs.empty() && runs.back().first == element) ++runs.back().second;
                else runs.push_back({element, 1});
            }
    std::string out;
    for (const auto& [element, n] : runs)
        out += (out.empty() ? "" : ", ") + (n == 1 ? std::format("{} Stain", element) : std::format("{} {} Stains", n, element));
    return out;
}

std::vector<std::string> description_lines(std::string_view raw) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= raw.size()) {
        size_t end = raw.find('\n', start);
        if (end == std::string_view::npos) end = raw.size();
        for (auto& s : sentences(clean_game_text(raw.substr(start, end - start)))) out.push_back(std::move(s));
        start = end + 1;
    }
    return out;
}

std::optional<long long> shown_number(std::string_view in) {
    std::optional<long long> n;
    for (const char c : in)
        if (c >= '0' && c <= '9') n = n.value_or(0) * 10 + (c - '0');
    return n;
}

std::vector<std::string> changed_lines(const std::vector<std::string>& before, const std::vector<std::string>& after) {
    std::vector<std::string> out;
    if (before.size() != after.size()) {
        for (const auto& l : after)
            if (std::find(before.begin(), before.end(), l) == before.end()) out.push_back(l);
        return out;
    }
    const std::string lock = std::string(strings::locked) + ", ";
    for (size_t i = 0; i < after.size(); ++i) {
        const std::string& a = before[i];
        const std::string& b = after[i];
        if (a == b) continue;
        if (a == lock + b) {
            out.push_back(strings::unlocks(b));
            continue;
        }
        // Up to the last word both begin with.
        size_t same = 0;
        for (size_t k = 0; k < a.size() && k < b.size() && a[k] == b[k]; ++k)
            if (a[k] == ' ') same = k + 1;
        std::string old = a.substr(same);
        while (!old.empty() && (old.back() == ',' || old.back() == ' ')) old.pop_back();
        // "Vitality, C" gaining a bonus, "Vitality, C, (+1)": nothing changed, something was added.
        out.push_back(same == 0 || b.starts_with(a) ? b : a.substr(0, same) + strings::value_to(old, b.substr(same)));
    }
    return out;
}

std::vector<std::string> sentences(std::string_view in) {
    std::vector<std::string> out;
    std::string cur;
    const auto flush = [&] {
        const size_t a = cur.find_first_not_of(' ');
        if (a != std::string::npos) out.push_back(cur.substr(a, cur.find_last_not_of(' ') - a + 1));
        cur.clear();
    };
    for (size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '\n' || c == '\r') {
            flush();
            continue;
        }
        cur.push_back(c);
        if ((c == '.' || c == '!' || c == '?') && (i + 1 == in.size() || in[i + 1] == ' ')) flush();
    }
    flush();
    return out;
}

}  // namespace e33::core
