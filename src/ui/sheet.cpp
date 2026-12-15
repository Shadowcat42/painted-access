// The character page of the game menu (WBP_GM_CharacterOverview_C). Opening it, or switching
// character, says the headline: name, level, experience, health. Its combat stats and attributes,
// which take no focus, are in sections reviewed with the battle review commands, as on the
// victory screen. The slots that take focus (weapon, pictos, skills) are described in focus.cpp.
//
// Layout, from the game's Blueprints:
// - WBP_GM_CharacterOverview.WBP_GM_CharacterSheet (WBP_GM_CharacterSheet):
//   - CharacterName (WBP_HeadingText): "Gustave".
//   - WBP_ExperienceBar: CharacterLevel ("Level", "1") and ExperienceBar ("8 / 50").
//   - WBP_HealthBar: "150 / 150".
//   - WBP_CombatStatsPanel: HeadingText ("Combat Stats") and five WBP_CombatStat (StatLabel,
//     StatValue; a percent for critical rate). Values are set after the page activates.
//   - WBP_AttributesWheel: a "Attributes" heading and five WBP_AttributeStat (AttributeLabel,
//     AttributeValue, and AttributeScaling, a grade letter shown beside some).
#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::sheet {

namespace {

engine::Ref g_overview;
size_t g_section = 0;
size_t g_line = 0;
bool g_reviewing = false;

struct Section {
    std::string name;
    std::vector<std::string> lines;
};

std::string shown_text(Obj w) { return w && !hidden(w) ? text_of(w) : std::string(); }

// "Level, 1" -> "Level 1": a label and its value, said as one.
std::string joined(Obj w) {
    if (!w || hidden(w)) return {};
    std::string out;
    for (const std::string& p : text_parts(w)) out += (out.empty() ? "" : " ") + p;
    return out;
}

Obj sheet_of(Obj overview) { return engine::obj_prop(overview, "WBP_GM_CharacterSheet"); }

std::string headline(Obj sheet) {
    Obj xp = engine::obj_prop(sheet, "WBP_ExperienceBar");
    const std::string name = shown_text(engine::obj_prop(sheet, "CharacterName"));
    if (name.empty()) return {};
    core::MessageBuilder mb;
    mb.add(name).add(joined(engine::obj_prop(xp, "CharacterLevel")));
    if (std::string e = shown_text(engine::obj_prop(xp, "ExperienceBar")); !e.empty())
        mb.add(std::format("{} {}", strings::experience, e));
    if (std::string h = shown_text(engine::obj_prop(sheet, "WBP_HealthBar")); !h.empty())
        mb.add(std::format("{} {}", strings::health, h));
    return mb.build();
}

std::vector<Section> sections(Obj sheet) {
    std::vector<Section> out;
    out.push_back({"", {headline(sheet)}});

    Obj stats = engine::obj_prop(sheet, "WBP_CombatStatsPanel");
    Section combat{shown_text(named_widget(stats, "HeadingText")), {}};
    for (const char* name : {"HealthStat", "AttackPowerStat", "SpeedStat", "DefenseStat", "CriticalRateStat"}) {
        Obj s = engine::obj_prop(stats, name);
        const std::string label = shown_text(engine::obj_prop(s, "StatLabel"));
        if (label.empty()) continue;
        combat.lines.push_back(core::MessageBuilder().add(label).add(shown_text(engine::obj_prop(s, "StatValue"))).build());
    }
    if (!combat.lines.empty()) out.push_back(std::move(combat));

    Obj wheel = engine::obj_prop(sheet, "WBP_AttributesWheel");
    Section attrs{shown_text(named_widget(wheel, "CommonTextBlock_32")), {}};
    for (const char* name : {"VitalityStat", "MightStat", "AgilityStat", "DefenseStat", "LuckStat"}) {
        Obj s = engine::obj_prop(wheel, name);
        const std::string label = shown_text(engine::obj_prop(s, "AttributeLabel"));
        if (label.empty()) continue;
        core::MessageBuilder mb;
        mb.add(std::format("{} {}", label, shown_text(engine::obj_prop(s, "AttributeValue"))));
        // The grade letter shows only where the equipped weapon scales with the attribute.
        if (std::string grade = shown_text(engine::obj_prop(s, "AttributeScaling")); !grade.empty())
            mb.add(std::format("{} {}", strings::scaling, grade));
        attrs.lines.push_back(mb.build());
    }
    if (!attrs.lines.empty()) out.push_back(std::move(attrs));
    return out;
}

Obj live_overview() {
    Obj o = engine::resolve(g_overview);
    if (!o || hidden(o) || !engine::bool_prop(o, "bIsActive").value_or(true)) return {};
    return o;
}

}  // namespace

std::string summary(Obj overview) {
    if (engine::ref(overview) != g_overview) {
        g_overview = engine::ref(overview);
        g_reviewing = false;
    }
    Obj sheet = sheet_of(overview);
    return sheet ? headline(sheet) : std::string();
}

bool open() { return static_cast<bool>(live_overview()); }

// Next/previous fighter: the next section, said with its first line (the first is the headline);
// next/previous line: the lines within it, stopping at the ends.
void on_review(core::Command c) {
    Obj overview = live_overview();
    if (!overview) return;
    const auto secs = sections(sheet_of(overview));
    const size_t n = secs.size();
    const bool moving_section = c == core::Command::NextFighter || c == core::Command::PreviousFighter;
    if (!g_reviewing || moving_section) {
        if (!g_reviewing) g_section = c == core::Command::PreviousFighter ? n - 1 : 0;
        else g_section = c == core::Command::PreviousFighter ? (g_section + n - 1) % n : (g_section + 1) % n;
        g_reviewing = true;
        g_line = 0;
        const Section& s = secs[std::min(g_section, n - 1)];
        const std::string text = core::MessageBuilder().add(s.name).add(s.lines.front()).build();
        log::write("sheet", std::format("section -> \"{}\"", text));
        speech::speak(text);
        return;
    }
    g_section = std::min(g_section, n - 1);
    const auto& lines = secs[g_section].lines;
    if (c == core::Command::NextLine && g_line + 1 < lines.size()) ++g_line;
    if (c == core::Command::PreviousLine && g_line > 0) --g_line;
    g_line = std::min(g_line, lines.size() - 1);
    log::write("sheet", std::format("line {} -> \"{}\"", g_line, lines[g_line]));
    speech::speak(lines[g_line]);
}

}  // namespace e33::ui::sheet
