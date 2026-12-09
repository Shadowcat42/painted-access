// Combat, first pass. The battle manager component (AC_jRPG_BattleManager_C) holds the state we
// need, so we poll it on the tick rather than relying on Blueprint events:
//   - CurrentCharacter + TurnCount: whose turn it is
//   - CurrentHoveredCharacter: the target under selection
//   - PlayerCharacters / Enemies: everyone's HP, through each actor's stats component
// The manager is found once per battle, when the battle HUD activates.
//
// The action wheel is read with its buttons every player turn; the skill, item and gradient wheels
// when they open or switch column (polled: they open through Blueprint calls the hook can't see).
// No attack-timing cues: the game's sound design gives the timing.
#include <algorithm>
#include <chrono>
#include <format>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "core/text.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"

namespace e33::ui {

namespace {

using Clock = std::chrono::steady_clock;

engine::Ref g_manager;
engine::Ref g_hud;

engine::Ref g_turn_char;
int32_t g_turn_count = -1;
engine::Ref g_hovered;
// Noise control: the target last spoken this turn (the game clears and re-sets the hovered target
// as you confirm, which read the same enemy again), and the action wheel last read this battle.
engine::Ref g_target_spoken;
std::string g_wheel_spoken;
std::vector<engine::Ref> g_enemies;

struct HpWatch {
    double spoken = 0;
    double pending = 0;
    Clock::time_point since{};
    std::vector<double> hits;  // each drop since the last line, in order
    bool break_full = false;
};
bool g_damage_per_hit = true;
std::unordered_map<void*, HpWatch> g_hp;  // keyed by stats component pointer, validated each tick

struct CharInfo {
    std::string name;
    double hp = 0;
    std::string max_hp;  // formatted, or empty if unknown
    double ap = 0;
};

Obj stats_of(Obj character) { return engine::obj_prop(character, "AC_jRPG_CharacterStats"); }

CharInfo info_of(Obj character) {
    CharInfo i;
    Obj stats = stats_of(character);
    if (!stats) return i;
    i.name = engine::text_prop(stats, "CharacterDisplayName").value_or("");
    i.hp = engine::number_prop(stats, "CurrentHP").value_or(0);
    i.ap = engine::number_prop(stats, "CurrentAP").value_or(0);
    if (auto m = engine::call_number(stats, "GetMaxHP", "MaxHP")) i.max_hp = format_number(*m);
    return i;
}

bool contains(const std::vector<Obj>& v, Obj o) { return std::find(v.begin(), v.end(), o) != v.end(); }

// HP as the HUD shows it: party portraits show numbers ("150 / 150"); enemies only a bar
// (see docs/combat-reader.md, "HP on screen"), so for them how full the bar is.
std::string hp_words(Obj character, double hp, const std::string& max_hp, Obj manager) {
    if (!contains(engine::obj_array_prop(manager, "Enemies"), character)) return strings::hp(format_number(hp), max_hp);
    const auto max = engine::call_number(stats_of(character), "GetMaxHP", "MaxHP");
    return max ? strings::hp_bar(core::bar_percent(hp, *max)) : std::string();
}

std::string describe_target(Obj target, Obj manager) {
    const CharInfo i = info_of(target);
    core::MessageBuilder mb;
    mb.add(i.name).add(hp_words(target, i.hp, i.max_hp, manager));
    // Position among the living enemies (or allies), in spot order.
    for (const char* list : {"AllEnemyCharactersBySpotIndex", "AllPlayerCharactersBySpotIndex"}) {
        std::vector<Obj> all = engine::obj_array_prop(manager, list);
        std::erase_if(all, [](Obj c) { return !c; });
        for (size_t k = 0; k < all.size(); ++k) {
            if (all[k] == target && all.size() > 1) mb.add(strings::position(static_cast<int>(k), static_cast<int>(all.size())));
        }
    }
    return mb.build();
}

Obj wheels_container() { return engine::obj_prop(engine::resolve(g_hud), "WBP_HUD_WheelsContainer"); }

// A wheel button's label: its text without the keyboard prompt letter the game puts first ("F, Attack").
std::string wheel_label(Obj button) {
    if (auto t = engine::text_prop(button, "CustomButtonText"); t && !t->empty()) return *t;
    std::string t = text_of(button);
    if (const size_t comma = t.find(", "); comma != std::string::npos && comma <= 2) t = t.substr(comma + 2);
    return t;
}

// The main wheel, each action with its button: "Cross, Attack; Square, Skills; ...". Every turn,
// queued after the turn announcement.
void describe_action_wheel() {
    Obj wheel = engine::obj_prop(wheels_container(), "WBP_BattleWheel_Action");
    if (!wheel) return;
    struct Entry {
        const char* widget;
        const char* action;
    };
    static constexpr Entry kEntries[] = {
        {"WBP_BattleWheel_Button_Attack", "IA_Battle_Main_Attack"},
        {"WBP_BattleWheel_Button_Skills", "IA_Battle_Main_Skills"},
        {"WBP_BattleWheel_Button_Items", "IA_Battle_Main_Items"},
        {"WBP_BattleWheel_Button_Aim", "IA_Battle_Main_FreeAim"},
        {"WBP_BattleWheel_Button_Gradient", "IA_Battle_Main_Gradient"},
    };
    std::string text;
    for (const auto& e : kEntries) {
        Obj button = engine::obj_prop(wheel, e.widget);
        if (!button || hidden(button)) continue;
        std::string label = wheel_label(button);
        if (label.empty() && std::string_view(e.widget).ends_with("Gradient")) label = strings::gradient_attack;
        if (label.empty()) continue;
        const std::string b = bindings::for_action(e.action);
        if (!text.empty()) text += "; ";
        text += b.empty() ? label : strings::binding(b, label);
    }
    log::write("battle", std::format("wheel: {}", text));
    // Once per battle: the layout is the same every turn. Read again only if it changes.
    if (text.empty() || text == g_wheel_spoken) return;
    g_wheel_spoken = text;
    speech::speak(text, false);
}

// ---- Skill, item and gradient wheels ----

struct WheelWatch {
    const char* widget;
    std::string_view title;
    bool open = false;
    bool left = true;
    bool logged_state = false;
    std::string spoken;  // last full reading this battle
};
struct Review {
    engine::Ref fighter;  // the buffer: a character, or a skill button while a wheel is open
    size_t line = 0;
} g_review;

// The open wheel's cards, read once when it opens or switches column; review presses use these.
struct SkillBuffer {
    engine::Ref button;
    std::vector<std::string> lines;
};
std::vector<SkillBuffer> g_skill_buffers;
std::vector<std::string> skill_lines(Obj button, int index);

WheelWatch g_wheels[] = {
    {"WBP_HUD_SkillWheel_Skills", strings::wheel_skills},
    {"WBP_HUD_SkillWheel_Items", strings::wheel_items},
    {"WBP_HUD_SkillWheel_GradientAttacks", strings::wheel_gradient},
};

std::string describe_skill_button(Obj button, int index) {
    if (!button || hidden(button)) return {};
    const auto id = engine::name_prop(button, "SkillID");
    const std::string title = text_of_prop(button, "TextBlock_Title");
    std::string action = engine::name(engine::obj_field(engine::struct_prop(button, "InputBindingParameters"), "EnhancedInputAction"));
    if (action.empty()) {
        static constexpr const char* kByIndex[] = {"IA_Battle_FirstSkill", "IA_Battle_SecondSkill", "IA_Battle_ThirdSkill"};
        action = kByIndex[index];
    }
    const std::string b = bindings::for_action(action);
    core::MessageBuilder mb;
    mb.add(b);
    if (title.empty() || (id && *id == "None")) {
        mb.add(strings::empty_slot);
        return mb.build();
    }
    mb.add(title);
    const std::string ap = text_of_prop(button, "WBP_HUD_AP_ICO");
    if (!ap.empty()) mb.add(strings::ap_cost(ap));
    // The count sits in Overlay_ItemCountContainer; when that's hidden the number isn't on screen
    // even though the text block itself is "visible" (skills were reading a stray "2 left").
    Obj stock = engine::obj_prop(button, "TextBlock_ItemStock_Value");
    Obj stock_box = engine::obj_prop(button, "Overlay_ItemCountContainer");
    if (stock && !hidden(stock) && stock_box && !hidden(stock_box)) mb.add(strings::stock(text_of(stock)));
    mb.add_if(engine::bool_prop(button, "IsSkillLocked").value_or(false), strings::locked);
    mb.add_if(!engine::bool_prop(button, "IsSkillAvailable").value_or(true), strings::unavailable);
    return mb.build();
}

void describe_skill_wheel(Obj wheel, WheelWatch& w) {
    const bool two = engine::bool_prop(wheel, "HasTwoColumns").value_or(false);
    // The game's names have a hyphen ("WBP_HUD_SkillList-Left"); the SDK dump shows it as an underscore.
    const char* list_name = w.left || !two ? "WBP_HUD_SkillList-Left" : "WBP_HUD_SkillList-Right";
    Obj list = engine::obj_prop(wheel, list_name);
    if (!list) log::write("battle", std::format("{}: no {}", w.widget, list_name));
    std::string text(w.title);
    if (two) text += ", " + strings::column(w.left ? 0 : 1, 2);
    text += ". ";
    std::string buttons;
    for (int i = 0; i < 3; ++i) {
        const std::string d = describe_skill_button(engine::obj_prop(list, std::format("WBP_HUD_SkillButton_Big_{}", i + 1)), i);
        if (d.empty()) continue;
        if (!buttons.empty()) buttons += "; ";
        buttons += d;
    }
    text += buttons;
    if (two) {
        const std::string l = bindings::for_action("IA_Battle_SkillToggleColumnLeft");
        const std::string r = bindings::for_action("IA_Battle_SkillToggleColumnRight");
        if (!l.empty() && !r.empty()) text += ". " + strings::switch_columns(l, r);
    }
    log::write("battle", std::format("{}: {}", w.widget, text));
    // Unchanged since it was last read this battle: just the wheel's name.
    if (text == w.spoken) {
        speech::speak(w.title, true);
        return;
    }
    w.spoken = text;
    speech::speak(text, true);
}

void check_skill_wheels() {
    Obj container = wheels_container();
    for (auto& w : g_wheels) {
        Obj wheel = engine::obj_prop(container, w.widget);
        const bool input = engine::bool_prop(wheel, "IsInputEnabled").value_or(false);
        const bool open = wheel && !hidden(wheel) && input;
        const bool left = engine::bool_prop(wheel, "IsLeftColumnActive").value_or(true);
        if (open != w.open) {
            log::write("battle", std::format("{} {} (hidden {}, input {})", w.widget, open ? "opened" : "closed", hidden(wheel), input));
        }
        const bool changed = open && (!w.open || left != w.left);
        // The review buffers change with the wheel (its skills come first), so start over.
        if (open != w.open || changed) g_review = {};
        if (w.open && !open) g_skill_buffers.clear();
        w.open = open;
        w.left = left;
        if (changed) {
            describe_skill_wheel(wheel, w);
            g_skill_buffers.clear();
            const bool two = engine::bool_prop(wheel, "HasTwoColumns").value_or(false);
            Obj list = engine::obj_prop(wheel, left || !two ? "WBP_HUD_SkillList-Left" : "WBP_HUD_SkillList-Right");
            for (int i = 0; i < 3; ++i) {
                Obj b = engine::obj_prop(list, std::format("WBP_HUD_SkillButton_Big_{}", i + 1));
                if (!b) continue;
                auto lines = skill_lines(b, i);
                if (!lines.empty() && !lines[0].empty()) g_skill_buffers.push_back({engine::ref(b), std::move(lines)});
            }
        }
    }
}

// Diagnostics, not speech: what the game exposes per fighter, so the combat reader is built on
// fields seen in a real battle rather than guessed from the SDK dump (which was taken outside battle).
void log_fighter(Obj character, bool party) {
    Obj stats = stats_of(character);
    if (!stats) return;
    const CharInfo i = info_of(character);
    log::write("inspect", std::format("{} {}: HP {} / {}, AP {}, shield {}, break {} / {}, stun {}, overdrive {}, boss {}, flying {}",
                                      party ? "party" : "enemy", i.name, i.hp, i.max_hp, i.ap,
                                      engine::int_prop(stats, "CurrentShieldPoints").value_or(-1),
                                      engine::int64_prop(stats, "StunBreakBarCurrent").value_or(-1),
                                      engine::int64_prop(stats, "StunBreakBarMax").value_or(-1),
                                      engine::bool_prop(stats, "IsStun").value_or(false),
                                      engine::number_prop(stats, "CurrentOverdrive").value_or(-1),
                                      engine::bool_prop(stats, "IsBoss").value_or(false),
                                      engine::bool_prop(stats, "IsFlying").value_or(false)));
    for (Obj wrapper : engine::obj_array_prop(engine::obj_prop(stats, "BattleBuffComponent"), "ActiveBattleBuffs")) {
        Obj buff = engine::obj_prop(wrapper, "BattleBuffInstance");
        if (!buff) continue;
        log::write("inspect", std::format("  buff {} [{}]: stacks {}, turns {}, permanent {}, type {}, description \"{}\"",
                                          engine::text_prop(buff, "Name").value_or("?"), engine::class_name(buff),
                                          engine::int_prop(buff, "StackCount").value_or(-1),
                                          engine::int_prop(buff, "TurnDuration").value_or(-1),
                                          engine::bool_prop(buff, "IsPermanent").value_or(false),
                                          engine::byte_prop(buff, "Type").value_or(255),
                                          engine::text_prop(buff, "Description").value_or("")));
    }
    Obj portrait = engine::obj_prop(stats, "CharacterBattleSlotWidget");
    if (Obj mech = engine::obj_prop(portrait, "WBP_UniqueMecanic")) {
        log::write("inspect", std::format("  mechanic widget [{}]: text \"{}\"", engine::class_name(mech), text_of(mech)));
        for (const auto& [prop, text] : engine::text_props(mech)) log::write("inspect", std::format("    {} = \"{}\"", prop, text));
    }
}

void log_fighters(Obj manager) {
    for (Obj c : engine::obj_array_prop(manager, "PlayerCharacters")) log_fighter(c, true);
    for (Obj c : engine::obj_array_prop(manager, "Enemies")) log_fighter(c, false);
}

bool check_hp(Obj manager, bool flush = false);

void check_turn(Obj manager) {
    Obj current = engine::obj_prop(manager, "CurrentCharacter");
    const int32_t turn = engine::int_prop(manager, "TurnCount").value_or(-1);
    const engine::Ref r = engine::ref(current);
    if (r == g_turn_char && turn == g_turn_count) return;
    g_turn_char = r;
    g_target_spoken = {};
    g_turn_count = turn;
    if (!current) return;
    // Damage still waiting is spoken first, and then the turn queues behind it instead of cutting it off.
    const bool damage_spoken = check_hp(manager, true);
    const CharInfo i = info_of(current);
    const bool player = contains(engine::obj_array_prop(manager, "PlayerCharacters"), current);
    log::write("battle", std::format("turn {}: {} ({}), HP {} / {}, AP {}", turn, i.name, player ? "party" : "enemy",
                                     i.hp, i.max_hp, i.ap));
    log_fighters(manager);
    if (player) {
        const std::string line = strings::player_turn(i.name, strings::hp(format_number(i.hp), i.max_hp), format_number(i.ap));
        if (damage_spoken) speech::speak(line, false);
        else speak_context(line);
        describe_action_wheel();
    } else {
        speech::speak(strings::enemy_turn(i.name), !damage_spoken);
    }
}

// The hovered character also moves during enemy turns and attack animations (the camera's
// subject), so it's spoken only while the player is choosing a target: the targeting controls
// ("Select Target, Back") are active.
bool targeting() {
    Obj controls = engine::obj_prop(engine::resolve(g_hud), "WBP_HUD_TargetingControls");
    return engine::bool_prop(controls, "bIsActive").value_or(false);
}

void check_target(Obj manager) {
    if (!targeting()) {
        g_target_spoken = {};  // the next targeting reads its first target
        return;
    }
    Obj hovered = engine::obj_prop(manager, "CurrentHoveredCharacter");
    const engine::Ref r = engine::ref(hovered);
    g_hovered = r;
    if (!hovered || r == g_target_spoken) return;
    g_target_spoken = r;
    const std::string text = describe_target(hovered, manager);
    log::write("battle", std::format("target -> \"{}\"", text));
    speech::speak(text, true);
}

void check_enemies(Obj manager) {
    std::vector<Obj> enemies = engine::obj_array_prop(manager, "Enemies");
    std::vector<engine::Ref> refs;
    for (Obj e : enemies) refs.push_back(engine::ref(e));
    if (refs == g_enemies) return;
    const bool battle_started = g_enemies.empty() && !refs.empty();
    g_enemies = std::move(refs);
    if (!battle_started) return;
    core::MessageBuilder names;
    for (Obj e : enemies) names.add(info_of(e).name);
    log::write("battle", std::format("start: {}", names.build()));
    speak_context(strings::battle_start(names.build()));
}

// HP changes are spoken once the value has been steady for 1.5 s, so a multi-hit attack is one
// line with its total (as the game stacks its damage numbers), not one per hit. A new turn
// flushes whatever is waiting, so it's heard before the turn.
bool check_hp(Obj manager, bool flush) {
    bool spoke = false;
    const auto now = Clock::now();
    std::vector<Obj> everyone = engine::obj_array_prop(manager, "PlayerCharacters");
    for (Obj e : engine::obj_array_prop(manager, "Enemies")) everyone.push_back(e);
    std::unordered_map<void*, HpWatch> next;
    for (Obj c : everyone) {
        Obj stats = stats_of(c);
        if (!stats) continue;
        const double hp = engine::number_prop(stats, "CurrentHP").value_or(0);
        auto it = g_hp.find(stats.p);
        if (it == g_hp.end()) {
            next[stats.p] = {hp, hp, now};
            continue;
        }
        HpWatch w = it->second;
        // Break bar: said once when it fills (the bar under the enemy's health).
        if (const auto bmax = engine::int64_prop(stats, "StunBreakBarMax"); bmax && *bmax > 0) {
            const bool full = engine::int64_prop(stats, "StunBreakBarCurrent").value_or(0) >= *bmax;
            if (full && !w.break_full) {
                const std::string line = core::MessageBuilder().add(info_of(c).name).add(strings::break_full).build();
                log::write("battle", std::format("break {}", line));
                speech::speak(line, false);
            }
            w.break_full = full;
        }
        if (hp != w.pending) {
            if (hp < w.pending) w.hits.push_back(w.pending - hp);
            w.pending = hp;
            w.since = now;
        } else if (w.pending != w.spoken && (flush || now - w.since >= std::chrono::milliseconds(1500))) {
            const CharInfo i = info_of(c);
            const double lost = w.spoken - hp;
            w.spoken = w.pending;
            // The damage numbers the game pops up over the character (party and enemies alike),
            // each hit or their total, then the HP as the HUD shows it.
            core::MessageBuilder mb;
            mb.add(i.name);
            if (lost > 0) {
                if (g_damage_per_hit && !w.hits.empty()) {
                    // One part: the builder drops a part equal to the one before ("2, 2, 2").
                    std::string each;
                    for (double h : w.hits) each += (each.empty() ? "" : ", ") + format_number(h);
                    mb.add(each);
                } else {
                    mb.add(format_number(lost));
                }
            }
            w.hits.clear();
            mb.add(hp_words(c, hp, i.max_hp, manager));
            const std::string line = hp <= 0 ? strings::defeated(i.name) : mb.build();
            log::write("battle", std::format("hp {}", line));
            speech::speak(line, false);
            spoke = true;
        }
        next[stats.p] = w;
    }
    g_hp = std::move(next);
    return spoke;
}

// ---- Review lists (Say the Spire style): one list per fighter, a line per detail ----
// Rebuilt from live data on every press. Only what the HUD shows (see docs/combat-reader.md).


// Party first, then enemies, each in screen (spot) order; the defeated left out.
std::vector<std::string> review_lines(Obj fighter, Obj manager);
std::vector<std::string> buffer_lines(Obj o, Obj manager) {
    for (const auto& b : g_skill_buffers) {
        if (engine::resolve(b.button) == o) return b.lines;
    }
    return review_lines(o, manager);
}

// The open wheel's cards, as read when it opened.
std::vector<Obj> open_wheel_buttons() {
    std::vector<Obj> out;
    for (const auto& b : g_skill_buffers) {
        if (Obj o = engine::resolve(b.button)) out.push_back(o);
    }
    return out;
}

// A skill buffer: the card's heading (button, name, cost, availability), then its description
// as the card shows it, a sentence per line.
std::vector<std::string> skill_lines(Obj button, int index) {
    std::vector<std::string> lines{describe_skill_button(button, index)};
    if (lines[0].empty()) return {};
    const std::string desc = text_of_prop(button, "SkillDescription");
    size_t start = 0;
    while (start < desc.size()) {
        size_t end = desc.find(". ", start);
        const std::string part = core::MessageBuilder().add(desc.substr(start, end == std::string::npos ? std::string::npos : end + 1 - start)).build();
        if (!part.empty()) lines.push_back(part);
        if (end == std::string::npos) break;
        start = end + 2;
    }
    return lines;
}

// Buffers in order: while a skill, item or gradient wheel is open its skills, then the fighters.
std::vector<Obj> review_fighters(Obj manager) {
    std::vector<Obj> out = open_wheel_buttons();
    for (const char* list : {"AllPlayerCharactersBySpotIndex", "AllEnemyCharactersBySpotIndex"}) {
        for (Obj c : engine::obj_array_prop(manager, list)) {
            if (c && info_of(c).hp > 0) out.push_back(c);
        }
    }
    return out;
}

// "Overcharge" from WBP_PortraitUniqueMechanic_Overcharge_C.
std::string mechanic_name(Obj widget) {
    std::string n = engine::class_name(widget);
    constexpr std::string_view prefix = "WBP_PortraitUniqueMechanic_";
    if (n.starts_with(prefix)) n = n.substr(prefix.size());
    if (n.ends_with("_C")) n.resize(n.size() - 2);
    return n;
}

std::vector<std::string> review_lines(Obj fighter, Obj manager) {
    std::vector<std::string> lines;
    Obj stats = stats_of(fighter);
    const CharInfo i = info_of(fighter);
    core::MessageBuilder head;
    head.add(i.name).add(hp_words(fighter, i.hp, i.max_hp, manager));
    lines.push_back(head.build());
    const bool party = contains(engine::obj_array_prop(manager, "PlayerCharacters"), fighter);
    if (party) lines.push_back(strings::ap_line(format_number(i.ap)));
    // The portrait's shield counter shows only when there is a shield.
    if (const auto bmax = engine::int64_prop(stats, "StunBreakBarMax"); bmax && *bmax > 0 && !party) {
        lines.push_back(strings::break_bar(core::bar_percent(
            static_cast<double>(engine::int64_prop(stats, "StunBreakBarCurrent").value_or(0)), static_cast<double>(*bmax))));
    }
    if (const int shield = engine::int_prop(stats, "CurrentShieldPoints").value_or(0); shield > 0) {
        lines.push_back(strings::shield(std::to_string(shield)));
    }
    if (party) {
        Obj mech = engine::obj_prop(engine::obj_prop(stats, "CharacterBattleSlotWidget"), "WBP_UniqueMecanic");
        const std::string value = mech ? core::gauge_words(text_of(mech)) : std::string();
        if (!value.empty()) lines.push_back(strings::mechanic(mechanic_name(mech), value));
    }
    size_t statuses = 0;
    for (Obj wrapper : engine::obj_array_prop(engine::obj_prop(stats, "BattleBuffComponent"), "ActiveBattleBuffs")) {
        Obj buff = engine::obj_prop(wrapper, "BattleBuffInstance");
        const std::string name = buff ? engine::text_prop(buff, "Name").value_or("") : std::string();
        if (name.empty()) continue;
        lines.push_back(name);
        ++statuses;
    }
    if (statuses == 0) lines.push_back(std::string(strings::no_statuses));
    return lines;
}

}  // namespace

namespace battle {

void on_review_inner(core::Command c);
void on_review(core::Command c) {
    const auto t0 = Clock::now();
    on_review_inner(c);
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count();
    if (us >= 4000) log::write("perf", std::format("battle review: {:.1f} ms", us / 1000.0));
}
void on_review_inner(core::Command c) {
    Obj manager = engine::resolve(g_manager);
    if (!active()) {
        speech::speak(strings::not_in_battle, true);
        return;
    }
    const auto fighters = review_fighters(manager);
    if (fighters.empty()) {
        speech::speak(strings::no_fighters, true);
        return;
    }
    Obj current = engine::resolve(g_review.fighter);
    auto it = std::find(fighters.begin(), fighters.end(), current);
    const bool moving_fighter = c == core::Command::NextFighter || c == core::Command::PreviousFighter;
    if (it == fighters.end() || moving_fighter) {
        size_t k = 0;
        const size_t n = fighters.size();
        if (it == fighters.end()) {
            k = c == core::Command::PreviousFighter ? n - 1 : 0;
        } else {
            const size_t at = static_cast<size_t>(it - fighters.begin());
            k = c == core::Command::PreviousFighter ? (at + n - 1) % n : (at + 1) % n;
        }
        g_review.fighter = engine::ref(fighters[k]);
        g_review.line = 0;
        if (moving_fighter || it == fighters.end()) {
            core::MessageBuilder mb;
            mb.add(buffer_lines(fighters[k], manager)[0]);
            if (n > 1) mb.add(strings::position(static_cast<int>(k), static_cast<int>(n)));
            const std::string text = mb.build();
            log::write("battle", std::format("review fighter -> \"{}\"", text));
            speech::speak(text, true);
            if (moving_fighter) return;
        }
    }
    Obj f = engine::resolve(g_review.fighter);
    const auto lines = buffer_lines(f, manager);
    if (c == core::Command::NextLine && g_review.line + 1 < lines.size()) ++g_review.line;
    if (c == core::Command::PreviousLine && g_review.line > 0) --g_review.line;
    g_review.line = std::min(g_review.line, lines.size() - 1);
    log::write("battle", std::format("review line {} -> \"{}\"", g_review.line, lines[g_review.line]));
    speech::speak(lines[g_review.line], true);
}

}  // namespace battle

namespace {

void reset_battle() {
    for (auto& w : g_wheels) {
        w.open = false;
        w.spoken.clear();
    }
    g_turn_char = {};
    g_turn_count = -1;
    g_hovered = {};
    g_target_spoken = {};
    g_wheel_spoken.clear();
    g_review = {};
    g_enemies.clear();
    g_hp.clear();
    g_skill_buffers.clear();
}

}  // namespace

namespace battle {

void set_config(const core::Config& config) { g_damage_per_hit = config.damage_per_hit; }

void on_activated(Obj screen) {
    if (!engine::is_a(screen, "WBP_HUD_BattleScreen_C")) return;
    g_hud = engine::ref(screen);
}

// The manager whose functions run is the live one. An old manager can outlive its battle (the mime
// fight after Sophie's duel was missed when the mod kept the old one), so a new one replaces it.
void on_manager_event(Obj self) {
    if (!engine::is_a(self, "AC_jRPG_BattleManager_C")) return;
    const engine::Ref r = engine::ref(self);
    if (r == g_manager) return;
    log::write("battle", "battle manager announced itself");
    reset_battle();
    g_manager = r;
}

void tick() {
    Obj manager = engine::resolve(g_manager);
    if (!manager) {
        if (g_manager.p) {
            g_manager = {};
            reset_battle();
        }
        return;
    }
    if (engine::obj_array_prop(manager, "Enemies").empty()) {
        // Battle over (or not started yet): once it has had enemies, let the manager go; the next
        // battle's manager announces itself.
        if (!g_enemies.empty()) {
            log::write("battle", "end");
            reset_battle();
            g_manager = {};
        }
        return;
    }
    // Each step timed: a step over 4 ms is logged, to find what stalls the frame.
    const auto timed = [](const char* what, auto&& fn) {
        const auto t0 = Clock::now();
        fn();
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count();
        if (us >= 4000) log::write("perf", std::format("battle {}: {:.1f} ms", what, us / 1000.0));
    };
    timed("enemies", [&] { check_enemies(manager); });
    timed("turn", [&] { check_turn(manager); });
    timed("wheels", [&] { check_skill_wheels(); });
    timed("target", [&] { check_target(manager); });
    timed("hp", [&] { check_hp(manager); });
}

bool active() {
    Obj manager = engine::resolve(g_manager);
    return manager && !engine::obj_array_prop(manager, "Enemies").empty();
}

void speak_timeline() {
    Obj manager = engine::resolve(g_manager);
    if (!active()) {
        speech::speak(strings::not_in_battle, true);
        return;
    }
    const auto party = engine::obj_array_prop(manager, "PlayerCharacters");
    auto name_of = [&](Obj c) {
        core::MessageBuilder mb;
        mb.add(info_of(c).name);
        mb.add_if(!contains(party, c), strings::enemy);
        return mb.build();
    };
    std::string next;
    for (Obj c : engine::obj_array_prop(manager, "NextCharacterTurns")) {
        if (!c) continue;
        if (!next.empty()) next += "; ";
        next += name_of(c);
    }
    const std::string text = strings::timeline(name_of(engine::obj_prop(manager, "CurrentCharacter")), next);
    log::write("battle", std::format("timeline: {}", text));
    speech::speak(text, true);
}

}  // namespace battle

}  // namespace e33::ui
