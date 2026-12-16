// The character sheet (WBP_GM_CharacterSheet), on the character, skills, skill tree and pictos
// pages. Opening the character page (WBP_GM_CharacterOverview_C), or switching character, says
// the headline: name, level, experience, health. Its combat stats and attributes, which take no
// focus, are sections of the review buffer (review.cpp). The slots that take focus (weapon,
// pictos, skills) are described in focus.cpp.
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

}  // namespace

// The character page as it opens or switches character: level, experience, health. The name is
// said by the character selector (screens: WBP_CharacterSelector), so not again here.
std::string summary(Obj overview) {
    Obj sheet = sheet_of(overview);
    if (!sheet) return {};
    std::string h = headline(sheet);
    const std::string name = shown_text(engine::obj_prop(sheet, "CharacterName"));
    if (!name.empty() && h.starts_with(name + ", ")) h.erase(0, name.size() + 2);
    return h;
}

std::vector<review::Section> sections(Obj sheet) {
    if (!sheet) return {};
    std::vector<review::Section> out;
    out.push_back({"", {headline(sheet)}});

    Obj stats = engine::obj_prop(sheet, "WBP_CombatStatsPanel");
    review::Section combat{shown_text(named_widget(stats, "HeadingText")), {}};
    for (const char* name : {"HealthStat", "AttackPowerStat", "SpeedStat", "DefenseStat", "CriticalRateStat"}) {
        Obj s = engine::obj_prop(stats, name);
        const std::string label = shown_text(engine::obj_prop(s, "StatLabel"));
        if (label.empty()) continue;
        combat.lines.push_back(core::MessageBuilder().add(label).add(shown_text(engine::obj_prop(s, "StatValue"))).build());
    }
    if (!combat.lines.empty()) out.push_back(std::move(combat));

    Obj wheel = engine::obj_prop(sheet, "WBP_AttributesWheel");
    review::Section attrs{shown_text(named_widget(wheel, "CommonTextBlock_32")), {}};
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

}  // namespace e33::ui::sheet
