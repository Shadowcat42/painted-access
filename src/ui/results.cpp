// The victory screen (WBP_HUD_GM_EndBattle_Panel_C). Opening it says the headline: the header,
// XP gained, the no-damage bonus, Chroma and level-ups. Everything is in sections reviewed with
// the battle review commands, as fighters are in battle: the headline, party, loot, kills, stats.
//
// Layout, from the game's Blueprints (WBP_HUD_GM_EndBattle_Panel and its children):
// - WBP_VictoryHeader.LevelName: "Victory".
// - WBP_ShowExperience: TextBlock_ExperienceNumber and its "XP" label; counts up for about a second.
// - NoDamageBox: "No Damage", "+ 20 %"; shown when no damage was taken and XP was gained.
// - WBP_BattleLoot_Box: PictosHeading ("Battle Loot"), WBP_GoldAmount.ValueText (Chroma; the
//   game shows an icon), and DynamicEntryBox_Items / _Pictos / _WeaponsCustos, one entry each.
// - WBP_EndBattle_CharacterBox.DynamicEntryBox_Character: one entry per party member (name,
//   level, XP bar text, "Level Up", Lumina learnt, pictos).
// - WBP_EnemyKill_Box: PictosHeading ("Kills"), DynamicEntryBox_Kills: a portrait per enemy kind
//   (no name on screen) with a count "x2" shown only above one.
// - WBP_BattleStats_Box: label and value pairs ("Highest Damage:", "413").
#include <algorithm>
#include <format>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::results {

namespace {

engine::Ref g_panel;
size_t g_section = 0;
size_t g_line = 0;
bool g_reviewing = false;

struct Section {
    std::string name;
    std::vector<std::string> lines;
};

Obj child(Obj owner, const char* path) {
    Obj o = owner;
    std::string_view p = path;
    while (o && !p.empty()) {
        const size_t dot = p.find('.');
        o = engine::obj_prop(o, std::string(p.substr(0, dot)));
        p = dot == std::string_view::npos ? std::string_view{} : p.substr(dot + 1);
    }
    return o;
}

std::string text_at(Obj panel, const char* path) {
    Obj w = child(panel, path);
    return w && !hidden(w) ? text_of(w) : std::string();
}

std::string strip_colon(std::string s) {
    while (!s.empty() && (s.back() == ':' || s.back() == ' ')) s.pop_back();
    return s;
}

std::string entry_line(Obj e);

// Each entry of a DynamicEntryBox, as one line.
void add_entries(std::vector<std::string>& lines, Obj box) {
    if (!box || hidden(box)) return;
    for (Obj e : dynamic_entries(box)) {
        if (hidden(e)) continue;
        if (std::string t = entry_line(e); !t.empty()) lines.push_back(std::move(t));
    }
}

std::string header(Obj panel) {
    std::string h = text_at(panel, "WBP_VictoryHeader");
    return h.empty() ? std::string(strings::results_summary) : h;
}

// What opening the screen says after the header: XP, the no-damage bonus, Chroma, level-ups.
std::vector<std::string> headline(Obj panel) {
    std::vector<std::string> out;
    const auto xp = text_parts(child(panel, "WBP_ShowExperience"));  // "1", "XP"
    if (xp.size() >= 2) out.push_back(std::format("{} {}", xp[0], xp[1]));
    else if (!xp.empty()) out.push_back(xp[0]);
    if (std::string bonus = text_at(panel, "NoDamageBox"); !bonus.empty()) out.push_back(std::move(bonus));
    if (std::string chroma = text_at(panel, "WBP_BattleLoot_Box.WBP_GoldAmount.ValueText"); !chroma.empty()) {
        out.push_back(strings::chroma(chroma));
    }
    // Level-ups, which the screen marks on the party member.
    for (Obj e : dynamic_entries(child(panel, "WBP_EndBattle_CharacterBox.DynamicEntryBox_Character"))) {
        const std::string up = text_at(e, "WBP_BattleEnd_ExperienceBar.LevelUpText");
        if (!up.empty()) out.push_back(std::format("{} {}", text_at(e, "CharacterName"), up));
    }
    return out;
}

// An entry's texts, with a label and the number after it joined: "Level", "1" -> "Level 1".
std::string entry_line(Obj e) {
    const auto parts = text_parts(e);
    core::MessageBuilder mb;
    for (size_t i = 0; i < parts.size(); ++i) {
        const bool number_next = i + 1 < parts.size() && !parts[i + 1].empty() &&
                                 parts[i + 1].find_first_not_of("0123456789") == std::string::npos &&
                                 parts[i].find_first_of("0123456789") == std::string::npos;
        if (number_next) {
            mb.add(std::format("{} {}", parts[i], parts[i + 1]));
            ++i;
        } else {
            mb.add(parts[i]);
        }
    }
    return mb.build();
}

std::vector<Section> sections(Obj panel) {
    std::vector<Section> out;
    if (auto h = headline(panel); !h.empty()) out.push_back({header(panel), std::move(h)});

    Section party{std::string(strings::results_party), {}};
    add_entries(party.lines, child(panel, "WBP_EndBattle_CharacterBox.DynamicEntryBox_Character"));
    if (!party.lines.empty()) out.push_back(std::move(party));

    Obj loot = child(panel, "WBP_BattleLoot_Box");
    Section items{text_at(loot, "PictosHeading"), {}};
    if (items.name.empty()) items.name = strings::results_loot;
    for (const char* box : {"DynamicEntryBox_Items", "DynamicEntryBox_Pictos", "DynamicEntryBox_WeaponsCustos"}) {
        add_entries(items.lines, engine::obj_prop(loot, box));
    }
    if (!items.lines.empty()) out.push_back(std::move(items));

    // Kills: the screen shows portraits, not names, so the number of enemies defeated.
    Obj kills_box = child(panel, "WBP_EnemyKill_Box");
    int kills = 0;
    for (Obj e : dynamic_entries(engine::obj_prop(kills_box, "DynamicEntryBox_Kills"))) {
        int n = 1;
        if (Obj count = engine::obj_prop(e, "Count"); count && !hidden(count)) {
            const std::string t = text_of(count);  // "x2"
            const size_t digit = t.find_first_of("0123456789");
            if (digit != std::string::npos) n = std::max(1, std::atoi(t.c_str() + digit));
        }
        kills += n;
    }
    if (kills > 0) {
        std::string heading = text_at(kills_box, "PictosHeading");
        if (heading.empty()) heading = strings::results_kills;
        out.push_back({heading, {std::to_string(kills)}});
    }

    // Stats: label and value pairs, read as "Highest Damage 413".
    Section stats{std::string(strings::results_stats), {}};
    const auto parts = text_parts(child(panel, "WBP_BattleStats_Box"));
    for (size_t i = 0; i + 1 < parts.size(); i += 2) {
        stats.lines.push_back(std::format("{} {}", strip_colon(parts[i]), parts[i + 1]));
    }
    if (!stats.lines.empty()) out.push_back(std::move(stats));
    return out;
}

Obj live_panel() {
    Obj p = engine::resolve(g_panel);
    if (!p || hidden(p)) return {};
    engine::Call in_viewport(p, "IsInViewport");
    if (in_viewport && in_viewport.invoke() && !in_viewport.boolean().value_or(true)) return {};
    return p;
}

}  // namespace

std::string summary(Obj panel) {
    if (hidden(panel)) return {};
    // Called on every screen tick, so only a new panel starts the review afresh.
    if (const engine::Ref r = engine::ref(panel); !(r == g_panel)) {
        g_panel = r;
        g_reviewing = false;
    }
    core::MessageBuilder mb;
    mb.add(header(panel));
    for (const auto& line : headline(panel)) mb.add(line);
    return mb.build();
}

bool open() { return static_cast<bool>(live_panel()); }

// Next/previous fighter: the next section, said with its first line (the first is the headline);
// next/previous line: the lines within it, stopping at the ends.
void on_review(core::Command c) {
    Obj panel = live_panel();
    if (!panel) return;
    const auto secs = sections(panel);
    if (secs.empty()) return;
    const size_t n = secs.size();
    const bool moving_section = c == core::Command::NextFighter || c == core::Command::PreviousFighter;
    if (!g_reviewing || moving_section) {
        if (!g_reviewing) g_section = c == core::Command::PreviousFighter ? n - 1 : 0;
        else g_section = c == core::Command::PreviousFighter ? (g_section + n - 1) % n : (g_section + 1) % n;
        g_reviewing = true;
        g_line = 0;
        const Section& s = secs[std::min(g_section, n - 1)];
        const std::string text = core::MessageBuilder().add(s.name).add(s.lines.front()).build();
        log::write("results", std::format("section -> \"{}\"", text));
        speech::speak(text);
        return;
    }
    g_section = std::min(g_section, n - 1);
    const auto& lines = secs[g_section].lines;
    if (c == core::Command::NextLine && g_line + 1 < lines.size()) ++g_line;
    if (c == core::Command::PreviousLine && g_line > 0) --g_line;
    g_line = std::min(g_line, lines.size() - 1);
    log::write("results", std::format("line {} -> \"{}\"", g_line, lines[g_line]));
    speech::speak(lines[g_line]);
}

}  // namespace e33::ui::results
