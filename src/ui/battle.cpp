// Combat, first pass. The battle manager component (AC_jRPG_BattleManager_C) holds the state we
// need, so we poll it on the tick rather than relying on Blueprint events:
//   - CurrentCharacter + TurnCount: whose turn it is
//   - the player controller's AC_jRPG_TargetingManager: the target under selection
//   - PlayerCharacters / Enemies: everyone's HP, through each actor's stats component
// The manager is found once per battle, when the battle HUD activates.
//
// The action wheel is read with its buttons every player turn; the skill, item and gradient wheels
// when they open or switch column (polled: they open through Blueprint calls the hook can't see).
// Timing and feedback cues, and free aim, are in combat_cues.cpp.
#include <algorithm>
#include <tuple>
#include <chrono>
#include <format>
#include <string>
#include <unordered_map>
#include <utility>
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
int g_gradient_charges = -1;  // the party's, as last seen this battle; -1 before the first look
// Noise control: the target (everyone in it, for a skill that hits a group) last spoken in this
// targeting, and the action wheel last read this battle.
std::vector<engine::Ref> g_target_spoken;
Clock::time_point g_targeting_since{};  // when this targeting was first seen; zero outside one
std::string g_tooltip_name;             // the chosen skill's name, once its tooltip shows
std::string g_wheel_spoken;
std::vector<engine::Ref> g_enemies;

struct HpWatch {
    double spoken = 0;
    double pending = 0;
    Clock::time_point since{};
    std::vector<double> hits;  // each drop since the last line, in order
    std::vector<std::string> words;  // what each of those hits' popups said ("Weakness!"), or empty
    std::vector<bool> crits;         // which of them were critical
    bool break_full = false;
};
core::DamageMode g_damage_mode = core::DamageMode::Each;
bool g_repeat_skills = false;  // [verbosity] repeat_skills
// Instant mode: who the last number was spoken for, and when, so a burst on one fighter names it once.
void* g_instant_who = nullptr;
std::chrono::steady_clock::time_point g_instant_at{};
std::string g_instant_word;  // the affinity said in that burst: repeated only when it changes
std::unordered_map<void*, HpWatch> g_hp;
// Affinity words and criticals from damage popups (on_damage_popup), waiting for the HP drop they
// belong to. One with no drop (nullified, absorbed, taken by a shield) is said on its own.
struct HitPopup {
    void* stats = nullptr;
    std::string who, word;
    bool crit = false;
    Clock::time_point at{};
};
std::vector<HitPopup> g_popups;
std::vector<std::string> g_damage_log;  // this battle's hits, newest first: a review list
constexpr size_t kDamageLogMax = 100;

// What the popups said of a fighter's hit just seen, and done with.
HitPopup take_popups(void* stats) {
    HitPopup out;
    for (const auto& a : g_popups) {
        if (a.stats != stats) continue;
        if (out.word.empty()) out.word = a.word;
        out.crit = out.crit || a.crit;
    }
    std::erase_if(g_popups, [&](const auto& a) { return a.stats == stats; });
    return out;
}

// Status effects as the HUD shows them: a buff counts only while one of its slot widgets on the
// portrait or overhead bar is visible (BuffSlotWidgets). Internal buffs the game uses for its own
// bookkeeping ("RemovesItselfAtTurnStart") have no slot and stay silent.
// A status as its icon shows it: the name, and the number some icons carry. Burn, Blight and
// Barbapapa put a counter widget (WBP_Buff_*StackCounter, in the slot's Overlay_CustomizationContainer)
// on their icon; its TextBlock_Count shows the stack total only when it is over 1 (UpdateCount).
// Foretell's (WBP_BuffWidget_Foretell) is named TextBlock_Counter and always shows. No other buff has one.
// No icon or panel shows turns left (WBP_jRPG_BuffSlot is an icon; WBP_BuffInfoPanel shows name,
// stat arrows and description), so turns are never read.
struct Status {
    void* buff = nullptr;
    std::string name;
    std::string count;  // as the icon shows it, or empty
    std::string spoken() const { return count.empty() ? name : strings::status_count(name, count); }
};
std::string icon_count(Obj slot) {
    for (Obj child : panel_children(engine::obj_prop(slot, "Overlay_CustomizationContainer"))) {
        if (!child || hidden(child)) continue;
        Obj text = engine::obj_prop(child, "TextBlock_Count");
        if (!text) text = engine::obj_prop(child, "TextBlock_Counter");
        if (text && !hidden(text)) return text_of(text);
    }
    return {};
}
std::vector<Status> shown_statuses(Obj stats) {
    std::vector<Status> out;
    for (Obj wrapper : engine::obj_array_prop(engine::obj_prop(stats, "BattleBuffComponent"), "ActiveBattleBuffs")) {
        Obj buff = engine::obj_prop(wrapper, "BattleBuffInstance");
        if (!buff) continue;
        Obj shown_slot;
        for (Obj slot : engine::obj_array_prop(buff, "BuffSlotWidgets")) {
            if (slot && !hidden(slot)) { shown_slot = slot; break; }
        }
        std::string name = engine::text_prop(buff, "Name").value_or("");
        if (shown_slot && !name.empty()) out.push_back({buff.p, std::move(name), icon_count(shown_slot)});
    }
    return out;
}
// Per fighter (stats component): the statuses last seen, to announce what's gained and what ends.
std::unordered_map<void*, std::vector<Status>> g_statuses;  // keyed by stats component pointer, validated each tick
// A status whose number is still moving, by buff: said once it holds, so a skill that spends one
// Foretell per hit gives where it ends, not a countdown.
struct MovingCount {
    std::string count;
    Clock::time_point since{};
};
std::unordered_map<void*, MovingCount> g_moving_counts;
constexpr auto kCountSettle = std::chrono::milliseconds(500);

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

// "Shield 2", or empty without one: the portrait's counter, and an icon for each on an enemy's health bar.
std::string shield_words(Obj stats) {
    const int n = engine::int_prop(stats, "CurrentShieldPoints").value_or(0);
    return n > 0 ? strings::shield(std::to_string(n)) : std::string();
}

// The targeted fighters. `groups` is the game's own list of what left and right step through, in
// screen order from the left, so the position is where the player is along it.
std::string describe_target(const std::vector<Obj>& targets, const std::vector<Obj>& groups, int type, Obj manager) {
    core::MessageBuilder mb;
    if (targets.size() > 1) {
        // E_jRPG_TargetingType: 3 AllEnemies, 10 AllEnemiesAlive, 4 AllAllies. 6, the fallen allies, is named.
        if (type == 3 || type == 10) return std::string(strings::all_enemies);
        if (type == 4) return std::string(strings::all_allies);
        for (Obj c : targets) mb.add(info_of(c).name);
        return mb.build();
    }
    const CharInfo i = info_of(targets[0]);
    mb.add(i.name).add(hp_words(targets[0], i.hp, i.max_hp, manager)).add(shield_words(stats_of(targets[0])));
    for (size_t k = 0; k < groups.size() && groups.size() > 1; ++k) {
        if (contains(engine::obj_array_prop(groups[k], "Characters"), targets[0])) {
            mb.add(strings::position(static_cast<int>(k), static_cast<int>(groups.size())));
            break;
        }
    }
    return mb.build();
}

// Enemies as they stand on screen, from the left. The battle spots are numbered from the middle
// (0 middle, 1 right of it, 2 left, 3 far right), and the game sorts targets with this function.
// From Enemies, not AllEnemyCharactersBySpotIndex: the game fills that one only when the battle starts
// (SpawnEnemies), so an enemy summoned later (SpawnEnemyOnSpot) is never in it (Orange Pétank's Luster,
// 2026-12-28). Enemies drops the dead, which every caller leaves out anyway.
std::vector<Obj> enemies_left_to_right(Obj manager) {
    std::vector<std::pair<double, Obj>> placed;
    for (Obj c : engine::obj_array_prop(manager, "Enemies")) {
        if (!c) continue;
        const auto place = engine::call_number(c, "GetBattleSpotIndexLeftToRight_(WhenFacingCharacters)", "ReturnValue");
        placed.emplace_back(place.value_or(0), c);
    }
    std::stable_sort(placed.begin(), placed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Obj> out;
    for (const auto& [place, c] : placed) out.push_back(c);
    return out;
}

Obj wheels_container() { return engine::obj_prop(engine::resolve(g_hud), "WBP_HUD_WheelsContainer"); }

// A wheel button's label: its text without the keyboard prompt letter the game puts first ("F, Attack").
std::string wheel_label(Obj button) {
    if (auto t = engine::text_prop(button, "CustomButtonText"); t && !t->empty()) return *t;
    std::string t = text_of(button);
    if (const size_t comma = t.find(", "); comma != std::string::npos && comma <= 2) t = t.substr(comma + 2);
    return t;
}

// The main wheel, each action with its button: "X, Attack; Square, Skills; ...". Every turn,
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
    speech::speak(text, speech::Kind::Event);  // follows the turn line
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
Obj shown_skill_tooltip();
void add_description(std::vector<std::string>& lines, Obj owner, std::string_view prop);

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
    // ESkillType 2 is a gradient attack, paid for in charges (ConsumeCharge takes this same number).
    const bool gradient = engine::byte_prop(engine::obj_prop(button, "WBP_HUD_AP_ICO"), "SkillCostType").value_or(0) == 2;
    if (!ap.empty()) mb.add(gradient ? strings::charge_cost(ap) : strings::ap_cost(ap));
    // Icons for the character's mechanic: the stains Lune's skill generates, the stance Maelle's
    // switches to... (BP_SkillDataComponent_*.ModifySkillButton). The description doesn't say these.
    for (Obj e : dynamic_entries(engine::obj_prop(button, "DynamicEntryBox_AdditionalEffects")))
        if (std::string icon = review::skill_extra(e); !icon.empty()) mb.add(icon);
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
        // The game shows one button, for the other column: R2 in the left one, L2 in the right one.
        const std::string shown = bindings::shown_by(engine::obj_prop(wheel, "WBP_ButtonBinding_ToggleColumn"));
        const std::string b = !shown.empty() ? shown
                                             : bindings::for_action(w.left ? "IA_Battle_SkillToggleColumnRight" : "IA_Battle_SkillToggleColumnLeft");
        log::write("battle", std::format("column prompt \"{}\"", shown));
        if (!b.empty()) text += ". " + strings::switch_column(b);
    }
    log::write("battle", std::format("{}: {}", w.widget, text));
    // Opened by a press, but shown only after the game's animation (130-280 ms, log 2026-12-16),
    // too late for speech's press window: so it says it interrupts. Likewise the chosen skill
    // and each target below.
    // Unchanged since it was last read this battle: just the wheel's name, unless the player wants it all every time.
    if (text == w.spoken && !g_repeat_skills) {
        speech::speak(w.title, speech::Kind::Answer);
        return;
    }
    w.spoken = text;
    speech::speak(text, speech::Kind::Answer);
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
    g_target_spoken.clear();
    g_turn_count = turn;
    if (!current) return;
    // Damage still waiting is spoken first; the turn queues behind it (automatic lines never interrupt).
    check_hp(manager, true);
    const CharInfo i = info_of(current);
    const bool player = contains(engine::obj_array_prop(manager, "PlayerCharacters"), current);
    log::write("battle", std::format("turn {}: {} ({}), HP {} / {}, AP {}", turn, i.name, player ? "party" : "enemy",
                                     i.hp, i.max_hp, i.ap));
    log_fighters(manager);
    if (player) {
        const std::string line = strings::player_turn(i.name, strings::hp(format_number(i.hp), i.max_hp), format_number(i.ap));
        speak_context(line, speech::Kind::Event);
        describe_action_wheel();
    } else {
        speech::speak(strings::enemy_turn(i.name), speech::Kind::Event);
    }
}

// Targeting: the targeting controls ("Select Target, Back") are active.
bool targeting() {
    Obj controls = engine::obj_prop(engine::resolve(g_hud), "WBP_HUD_TargetingControls");
    return engine::bool_prop(controls, "bIsActive").value_or(false);
}

// The target comes from the targeting manager, which changes the moment left or right is pressed and
// is what the action is sent to. Not from the battle manager's CurrentHoveredCharacter: that is
// whoever the mouse pointer's trace hits (UpdateMouseTargeting, every tick, on a controller too), so
// it followed only once the camera brought the target under the pointer, seconds late or never.
void check_target(Obj manager) {
    if (!targeting()) {
        g_target_spoken.clear();  // the next targeting reads its first target
        g_targeting_since = {};
        return;
    }
    const auto now = Clock::now();
    if (g_targeting_since == Clock::time_point{}) g_targeting_since = now;
    Obj tm = engine::obj_prop(engine::player_controller(), "AC_jRPG_TargetingManager");
    if (!engine::bool_prop(tm, "TargetingEnabled?").value_or(false) || engine::bool_prop(tm, "IsPretargeting").value_or(false)) return;
    std::vector<Obj> targets = engine::obj_array_prop(tm, "TargetedCharacters");
    std::erase_if(targets, [](Obj c) { return !c; });
    if (targets.empty()) return;
    std::vector<engine::Ref> refs;
    for (Obj c : targets) refs.push_back(engine::ref(c));
    if (refs == g_target_spoken) return;
    // A targeting's first target follows the chosen skill's name (check_skill_tooltip), so it queues
    // behind it; moving to another target answers the press and cuts off the last one. The name's
    // tooltip appears up to 0.22 s after targeting starts (logs, 2026-12-19 to 21) and would cut the
    // target off, so the target waits for it, though not for long in case none comes.
    const bool first = g_target_spoken.empty();
    if (first && g_tooltip_name.empty() && now - g_targeting_since < std::chrono::milliseconds(400)) return;
    g_target_spoken = std::move(refs);
    const std::string text = describe_target(targets, engine::obj_array_prop(tm, "TargetGroups"),
                                             engine::byte_prop(tm, "SelectedTargetingType").value_or(0), manager);
    log::write("battle", std::format("target -> \"{}\"", text));
    speech::speak(text, first ? speech::Kind::Event : speech::Kind::Answer);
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
    speak_context(strings::battle_start(names.build()), speech::Kind::Event);
}

// HP changes are spoken once the value has been steady for 1.5 s, so a multi-hit attack is one
// line with its total (as the game stacks its damage numbers), not one per hit. A new turn
// flushes whatever is waiting, so it's heard before the turn.
// A status gained or ended on anyone: "Gustave, Silence"; "Gustave, Silence ended". Queued.
// What a fighter has when first seen (battle start) is recorded without speaking.
void check_statuses(Obj manager) {
    std::vector<Obj> everyone = engine::obj_array_prop(manager, "PlayerCharacters");
    for (Obj e : engine::obj_array_prop(manager, "Enemies")) everyone.push_back(e);
    for (Obj c : everyone) {
        Obj stats = stats_of(c);
        if (!stats) continue;
        auto now = shown_statuses(stats);
        auto it = g_statuses.find(stats.p);
        if (it != g_statuses.end() && info_of(c).hp > 0) {
            const auto find = [](const std::vector<Status>& list, void* b) -> const Status* {
                for (const Status& x : list) if (x.buff == b) return &x;
                return nullptr;
            };
            core::MessageBuilder mb;
            // Gained, or its icon's number changed ("Burn 5" after "Burn 3") and has settled.
            std::vector<Status> said;
            for (const Status& x : now) {
                const Status* was = find(it->second, x.buff);
                if (was && was->count == x.count) {
                    g_moving_counts.erase(x.buff);
                    said.push_back(x);
                    continue;
                }
                if (!x.count.empty()) {
                    MovingCount& m = g_moving_counts[x.buff];
                    if (m.count != x.count) m = {x.count, Clock::now()};
                    if (Clock::now() - m.since < kCountSettle) {
                        if (was) said.push_back(*was);
                        continue;
                    }
                    g_moving_counts.erase(x.buff);
                }
                mb.add(x.spoken());
                said.push_back(x);
            }
            for (const Status& x : it->second) if (!find(now, x.buff)) mb.add(strings::status_ended(x.name));
            if (!mb.empty()) {
                const std::string line = core::MessageBuilder().add(info_of(c).name).add(mb.build()).build();
                log::write("battle", std::format("status {}", line));
                speech::speak(line, speech::Kind::Event);
            }
            now = std::move(said);
        }
        g_statuses[stats.p] = std::move(now);
    }
}

// The action banner: the name of the action being used, shown at the top of the screen as anyone
// acts (seen for the Mime's skills; for the party's attacks and skills still to be confirmed in the
// log, "action banner"). It's polled while shown; a banner shorter than one poll is caught when its
// Disappear runs, so no action is missed and none is said twice.
// The text spoken for the banner now showing. The banner can go straight from one action to the
// next without hiding (Gustave's attack, then the Mime's combo), so a new text is a new banner.
std::string g_banner_said;
// The text when Disappear last ran: if the widget still reads as shown afterwards (fading out),
// that's the same banner, not a new one. Cleared once it's seen hidden.
std::string g_banner_gone;

std::optional<std::string> banner_text(Obj banner, bool require_shown) {
    if (!banner) return std::nullopt;
    if (require_shown) {
        // ShowTooltip sets the banner SelfHitTestInvisible and Disappear collapses it; its animations
        // fade the parts inside, never the banner's own opacity (read from the asset).
        if (hidden(banner)) return std::nullopt;
    }
    std::string text = text_of_prop(banner, "TitleText");
    if (text.empty()) return std::nullopt;
    return text;
}

void speak_action(const std::string& text, const char* how) {
    log::write("battle", std::format("action banner ({}) -> \"{}\"", how, text));
    speech::speak(text, speech::Kind::Event);
    g_banner_said = text;
}

// The chosen skill's name, once, as its tooltip appears for targeting.
void check_skill_tooltip() {
    Obj tip = shown_skill_tooltip();
    const std::string name = tip ? text_of_prop(tip, "TooltipName") : std::string();
    if (name != g_tooltip_name) {
        g_tooltip_name = name;
        if (!name.empty()) {
            log::write("battle", std::format("skill tooltip -> \"{}\": {}", name, text_of_prop(tip, "TooltipDescription")));
            speech::speak(name, speech::Kind::Answer);
            g_review = {};  // the buffers change: the chosen skill comes first
        }
    }
}

void check_action_banner() {
    Obj banner = engine::obj_prop(engine::resolve(g_hud), "WBP_HUD_BattleActionTooltip");
    const auto text = banner_text(banner, true);
    if (!text) {
        g_banner_gone.clear();
        g_banner_said.clear();
        return;
    }
    if (*text == g_banner_gone) return;
    g_banner_gone.clear();
    if (*text != g_banner_said) speak_action(*text, "shown");
}

bool check_hp(Obj manager, bool flush) {
    bool spoke = false;
    const auto now = Clock::now();
    // The dead too: the manager moves a fighter from PlayerCharacters / Enemies to
    // DeadPlayerCharacters / DeadEnemies the moment it dies (OnEnemyKilled), so the killing blow
    // would otherwise go unseen.
    std::vector<Obj> everyone;
    for (const char* list : {"PlayerCharacters", "Enemies", "DeadPlayerCharacters", "DeadEnemies"}) {
        for (Obj c : engine::obj_array_prop(manager, list)) {
            if (c && !contains(everyone, c)) everyone.push_back(c);
        }
    }
    // Records last the whole battle (cleared in reset_battle): a fighter missing from every list
    // for a moment (dying) must not come back as new, its killing blow already in its HP.
    std::unordered_map<void*, HpWatch> next = g_hp;
    for (Obj c : everyone) {
        Obj stats = stats_of(c);
        if (!stats) continue;
        const double hp = engine::number_prop(stats, "CurrentHP").value_or(0);
        auto it = g_hp.find(stats.p);
        if (it == g_hp.end()) {
            if (hp <= 0) log::write("battle", std::format("hp watch: {} first seen at HP 0", info_of(c).name));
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
                speech::speak(line, speech::Kind::Event);
            }
            w.break_full = full;
        }
        if (hp != w.pending) {
            if (hp < w.pending) {
                w.hits.push_back(w.pending - hp);
                const HitPopup said = take_popups(stats.p);
                const std::string& word = said.word;
                w.words.push_back(word);
                w.crits.push_back(said.crit);
                if (g_damage_mode == core::DamageMode::Instant) {
                    // Each number as its popup appears. The fighter's name comes first unless the
                    // last number was for the same fighter moments ago.
                    const std::string number = format_number(w.pending - hp);
                    const bool same = g_instant_who == stats.p && now - g_instant_at < std::chrono::milliseconds(1500);
                    core::MessageBuilder hit;
                    if (!same) hit.add(info_of(c).name);
                    hit.add(said.crit ? strings::critical_hit(number) : number);
                    if (!same || word != g_instant_word) hit.add(word);
                    const std::string line = hit.build();
                    g_instant_word = word;
                    g_instant_who = stats.p;
                    g_instant_at = now;
                    log::write("battle", std::format("hit {}", line));
                    speech::speak(line, speech::Kind::Event);
                }
            }
            w.pending = hp;
            w.since = now;
        }
        // Settled for 1.5 s, or flushed: a flush also says a change seen on this very poll (the
        // last enemy's killing blow and the battle's end arrive together).
        if (w.pending != w.spoken && (flush || now - w.since >= std::chrono::milliseconds(1500))) {
            const CharInfo i = info_of(c);
            const double lost = w.spoken - hp;
            w.spoken = w.pending;
            // The damage numbers the game pops up over the character (party and enemies alike),
            // each hit or their total; a heal's amount.
            core::MessageBuilder mb;
            mb.add(i.name);
            if (lost > 0 && g_damage_mode != core::DamageMode::Instant) {  // instant: already said
                if (g_damage_mode == core::DamageMode::Each && !w.hits.empty()) {
                    // One part: the builder drops a part equal to the one before ("2, 2, 2").
                    std::vector<std::string> numbers;
                    for (size_t k = 0; k < w.hits.size(); ++k) {
                        const std::string n = format_number(w.hits[k]);
                        numbers.push_back(k < w.crits.size() && w.crits[k] ? strings::critical_hit(n) : n);
                    }
                    mb.add(core::hit_list(numbers, w.words));
                } else {
                    mb.add(format_number(lost));
                    const auto crits = static_cast<size_t>(std::count(w.crits.begin(), w.crits.end(), true));
                    if (crits) mb.add(strings::criticals(crits, w.hits.size()));
                    for (const std::string& word : w.words) mb.add(word);  // equal neighbours are said once
                }
            }
            w.hits.clear();
            w.words.clear();
            w.crits.clear();
            // Only the numbers the game popped up: the health itself is in the review lists, so it
            // isn't repeated. Instant mode said the damage numbers already.
            if (lost < 0) mb.add(strings::healed(format_number(-lost)));
            if (hp > 0 && (lost == 0 || (lost > 0 && g_damage_mode == core::DamageMode::Instant))) {
                next[stats.p] = w;
                continue;
            }
            if (hp <= 0) mb.add(strings::defeated);  // the killing blow's numbers, then "defeated"
            const std::string line = mb.build();
            log::write("battle", std::format("hp {}", line));
            speech::speak(line, speech::Kind::Event);
            spoke = true;
        }
        next[stats.p] = w;
    }
    g_hp = std::move(next);
    // Popups no HP drop claimed: the hit took no health, or its drop was read just before the popup.
    for (auto it = g_popups.begin(); it != g_popups.end();) {
        if (!flush && now - it->at < std::chrono::milliseconds(250)) {
            ++it;
            continue;
        }
        const HitPopup a = *it;
        it = g_popups.erase(it);
        if (auto w = g_hp.find(a.stats); w != g_hp.end() && !w->second.words.empty() && w->second.words.back().empty() &&
                                         g_damage_mode != core::DamageMode::Instant) {
            w->second.words.back() = a.word;  // its line is still to come
            if (a.crit) w->second.crits.back() = true;
            continue;
        }
        const bool same = g_instant_who == a.stats && now - g_instant_at < std::chrono::milliseconds(1500);
        const bool repeat = same && g_instant_word == a.word;
        g_instant_who = a.stats;
        g_instant_at = now;
        g_instant_word = a.word;
        if (repeat && !a.crit) continue;
        core::MessageBuilder mb;
        if (!same) mb.add(a.who);
        if (a.crit) mb.add(strings::critical);
        if (!repeat) mb.add(a.word);
        const std::string line = mb.build();
        log::write("battle", std::format("popup alone {}", line));
        speech::speak(line, speech::Kind::Event);
        spoke = true;
    }
    return spoke;
}

// ---- Review lists (Say the Spire style): one list per fighter, a line per detail ----
// Rebuilt from live data on every press. Only what the HUD shows (see docs/combat-reader.md).


// Party first (in spot order), then enemies from left to right; the defeated left out.
std::vector<std::string> review_lines(Obj fighter, Obj manager);
std::vector<std::string> timeline_lines(Obj manager);
std::vector<std::string> buffer_lines(Obj o, Obj manager) {
    if (o == manager) return timeline_lines(manager);
    if (o == engine::resolve(g_hud)) return g_damage_log;  // its name is said on cycling to it
    for (const auto& b : g_skill_buffers) {
        if (engine::resolve(b.button) == o) return b.lines;
    }
    if (engine::is_a(o, "WBP_Tooltip_BattleScreen_C")) {
        std::vector<std::string> lines{text_of_prop(o, "TooltipName")};
        add_description(lines, o, "TooltipDescription");
        return lines;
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

// A description widget's lines, from its raw rich text so the game's line breaks survive: the
// card puts each condition on its own line without a full stop ("1 hit.\n<Mark icon>: Applies 2
// more Burns\nConsumes <Ice Stain icon>: Increased damage."), which read as one run-on line once
// the breaks were flattened (Immolation, 2026-12-17).
void add_description(std::vector<std::string>& lines, Obj owner, std::string_view prop) {
    Obj w = engine::obj_prop(owner, prop);
    if (!w || hidden(w)) return;
    for (const std::string& part : text_parts(w)) {
        for (std::string& line : core::description_lines(part)) lines.push_back(std::move(line));
    }
}

// A skill buffer: the card's heading (button, name, cost, availability), then its description
// as the card shows it, a sentence per line.
std::vector<std::string> skill_lines(Obj button, int index) {
    std::vector<std::string> lines{describe_skill_button(button, index)};
    if (lines[0].empty()) return {};
    add_description(lines, button, "SkillDescription");
    return lines;
}

// The chosen skill's tooltip, shown with its name and description while you pick a target
// (confirmed by the player with OCR; the battle screen's ShowMenuTooltip fills it). The widget
// itself never hides: its appear animation shows and hides Canvas_MainContainer_ToolTip, which is
// what the game's own IsTooltipVisible checks (read from the asset with tools/assetdump).
// Null while it isn't showing.
Obj shown_skill_tooltip() {
    Obj tip = engine::obj_prop(engine::resolve(g_hud), "WBP_Tooltip_BattleScreen");
    Obj box = engine::obj_prop(tip, "Canvas_MainContainer_ToolTip");
    if (!tip || !box || hidden(tip) || hidden(box)) return {};
    if (text_of_prop(tip, "TooltipName").empty()) return {};
    return tip;
}

// The turn order the timeline shows, a line per portrait; enemies marked. The battle manager
// stands for it in the buffer list. The HUD's turn-order bar is given NextCharacterTurns as it is
// (AC_jRPG_BattleManager.UpdateCharacterNextTurns -> WBP_HUD_TurnOrder.SetCharacters) and shows
// its first entry as the one acting now, so that entry is the current turn: adding
// CurrentCharacter in front said it twice (2026-12-10).
std::vector<std::string> timeline_lines(Obj manager) {
    const auto party = engine::obj_array_prop(manager, "PlayerCharacters");
    auto name_of = [&](Obj c) {
        return core::MessageBuilder().add(info_of(c).name).add_if(!contains(party, c), strings::enemy).build();
    };
    std::vector<std::string> lines;
    for (Obj c : engine::obj_array_prop(manager, "NextCharacterTurns")) {
        if (!c) continue;
        lines.push_back(lines.empty() ? core::MessageBuilder().add(strings::timeline).add(name_of(c)).build() : name_of(c));
    }
    if (lines.empty()) lines.push_back(std::string(strings::timeline));
    return lines;
}

// Buffers in order. While a skill, item or gradient wheel is open: only its skills. Once a skill is
// chosen (its tooltip shows while you target): that skill, then the timeline and the fighters.
// Otherwise the timeline, then the fighters. The damage log comes last, once something was hit.
std::vector<Obj> review_fighters(Obj manager) {
    // In free aim the lists are for picking a target: the living enemies, nothing else.
    if (cues::battle_aiming()) {
        std::vector<Obj> enemies;
        for (Obj c : enemies_left_to_right(manager)) {
            if (info_of(c).hp > 0) enemies.push_back(c);
        }
        return enemies;
    }
    std::vector<Obj> out = open_wheel_buttons();
    if (!out.empty()) return out;
    if (Obj tip = shown_skill_tooltip()) out.push_back(tip);
    out.push_back(manager);
    for (Obj c : engine::obj_array_prop(manager, "AllPlayerCharactersBySpotIndex")) {
        if (c && info_of(c).hp > 0) out.push_back(c);
    }
    for (Obj c : enemies_left_to_right(manager)) {
        if (info_of(c).hp > 0) out.push_back(c);
    }
    // The damage log last, so one step back from the first entry reaches it; the HUD stands for it.
    if (Obj hud = engine::resolve(g_hud); hud && !g_damage_log.empty()) out.push_back(hud);
    return out;
}

// The gauge on a party member's portrait (WBP_HUD_Battle_CharacterPortrait.WBP_UniqueMecanic, the
// widget the character's unique mechanic component made), as the portrait shows it. Empty when the
// character has none. Each class read as its script draws it:
// - Overcharge (Gustave): its text, "3, /10".
// - Stances (Maelle): StanceText, the stance's display name.
// - Stains (Lune): four slots (left, top, right, bottom) coloured from StainComponentRef's
//   StainQueue, an EAttackType per slot; Invalid slots are hidden.
// - ForetellState (Sciel): Sun, Moon and Twilight counts, each overlay collapsed at zero.
// - Perfection letter (Verso): the component's rank letter, and the gauge's fill to the next rank
//   (CurrentPercentage, 0..1; set by SetPerfectionGauge).
// - Mask (Monoco): the TransformMaskComponent's CurrentMask, drawn as that mask's icon.
std::string mechanic_line(Obj fighter) {
    Obj mech = engine::obj_prop(engine::obj_prop(stats_of(fighter), "CharacterBattleSlotWidget"), "WBP_UniqueMecanic");
    if (!mech) return {};
    const auto named = [](std::string_view name, std::string_view value) { return strings::mechanic(name, value); };
    const auto pick = [](const auto& names, int v) -> std::string_view {
        return v > 0 && v < static_cast<int>(names.size()) ? names[static_cast<size_t>(v)] : std::string_view{};
    };
    if (engine::is_a(mech, "WBP_PortraitUniqueMechanic_Stains_C")) {
        // Each element counted: two Ice stains are two slots of the same colour ("2 Ice, Light").
        std::vector<std::string_view> stains;
        for (uint8_t e : engine::byte_array_prop(engine::obj_prop(mech, "StainComponentRef"), "StainQueue")) stains.push_back(pick(strings::elements, e));
        const std::string list = core::counted_list(stains);
        return named(strings::mech_stains, list.empty() ? strings::mech_none : std::string_view(list));
    }
    if (engine::is_a(mech, "WBP_UniqueMechanicForetellState_C")) {
        core::MessageBuilder mb;
        for (const auto& [text, overlay, kind] : {std::tuple{"SunChargesText", "SunOverlay", strings::charge_sun},
                                                  std::tuple{"MoonChargesText", "MoonOverlay", strings::charge_moon},
                                                  std::tuple{"TwilightChargesText", "TwilightOverlay", strings::charge_twilight}}) {
            if (hidden(engine::obj_prop(mech, overlay))) continue;
            const std::string n = text_of(engine::obj_prop(mech, text));
            if (!n.empty() && n != "0") mb.add(strings::charge(kind, n));
        }
        const std::string list = mb.build();
        return named(strings::mech_charges, list.empty() ? strings::mech_none : std::string_view(list));
    }
    if (engine::is_a(mech, "WBP_Perfection_Letter_Gauge_C")) {
        const std::string_view rank = pick(strings::ranks, engine::byte_prop(engine::obj_prop(mech, "PerfectionComponent"), "CurrentRank").value_or(0));
        if (rank.empty()) return {};
        const double fill = engine::number_prop(mech, "CurrentPercentage").value_or(0);
        return named(strings::mech_perfection, strings::rank_gauge(rank, static_cast<int>(std::clamp(fill, 0.0, 1.0) * 100 + 0.5)));
    }
    if (engine::is_a(mech, "WBP_MaskWidget_C")) {
        const std::string_view mask = pick(strings::masks, engine::byte_prop(engine::obj_prop(mech, "TransformMaskComponent"), "CurrentMask").value_or(0));
        return mask.empty() ? std::string() : named(strings::mech_mask, mask);
    }
    const std::string value = core::gauge_words(text_of(mech));
    if (value.empty()) return {};
    if (engine::is_a(mech, "WBP_PortraitUniqueMechanic_Overcharge_C")) return named(strings::mech_overcharge, value);
    if (engine::is_a(mech, "WBP_PortraitUniqueMechanic_Stances_C")) return named(strings::mech_stance, value);
    log::write("battle", std::format("unknown gauge widget {}: \"{}\"", engine::class_name(mech), value));
    return value;
}

// The gradient gauge: one for the whole party. Empty while the game doesn't show it (the battle
// screen collapses it until someone in the party has a gradient attack).
std::string gradient_line(Obj manager) {
    Obj gauge = engine::obj_prop(engine::resolve(g_hud), "WBP_GradientChargeGauge");
    Obj system = engine::obj_prop(manager, "GradientGaugeSystem");
    if (!gauge || !system || hidden(gauge)) return {};
    const int max = engine::int_prop(system, "MaxCharges").value_or(0);
    if (max <= 0) return {};
    return strings::gradient_gauge(engine::int_prop(system, "AvailableCharges").value_or(0), max,
                                   core::bar_percent(engine::number_prop(system, "CurrentProgress").value_or(0), 1.0));
}

std::vector<std::string> review_lines(Obj fighter, Obj manager) {
    std::vector<std::string> lines;
    Obj stats = stats_of(fighter);
    const CharInfo i = info_of(fighter);
    core::MessageBuilder head;
    head.add(i.name).add(hp_words(fighter, i.hp, i.max_hp, manager));
    lines.push_back(head.build());
    // In free aim, an enemy's lines are its aim points after the headline (the centre) and nothing
    // else, so up/down only picks what the aiming tone follows.
    if (cues::battle_aiming()) {
        for (auto& point : cues::aim_point_names(fighter)) lines.push_back(std::move(point));
        return lines;
    }
    const bool party = contains(engine::obj_array_prop(manager, "PlayerCharacters"), fighter);
    if (party) {
        lines.push_back(strings::ap_line(format_number(i.ap)));
        if (std::string g = gradient_line(manager); !g.empty()) lines.push_back(std::move(g));
    }
    if (const auto bmax = engine::int64_prop(stats, "StunBreakBarMax"); bmax && *bmax > 0 && !party) {
        lines.push_back(strings::break_bar(core::bar_percent(
            static_cast<double>(engine::int64_prop(stats, "StunBreakBarCurrent").value_or(0)), static_cast<double>(*bmax))));
    }
    if (std::string s = shield_words(stats); !s.empty()) lines.push_back(std::move(s));
    if (party) {
        if (std::string m = mechanic_line(fighter); !m.empty()) lines.push_back(std::move(m));
    }
    const auto statuses = shown_statuses(stats);
    for (const Status& x : statuses) lines.push_back(x.spoken());
    if (statuses.empty()) lines.push_back(std::string(strings::no_statuses));
    return lines;
}

}  // namespace

namespace battle {

void on_review_inner(core::Command c);
// Something about whoever's turn it is; on an enemy's turn, about every living party member, each
// with their name. `line` gives it for one fighter, or nothing. `shared` is the whole party's, said
// once at the end.
template <class Fn>
void speak_current(std::string_view what, std::string_view none, Fn&& line, const std::string& shared = {}) {
    Obj manager = engine::resolve(g_manager);
    if (!active()) {
        speech::speak(strings::not_in_battle, speech::Kind::Answer);
        return;
    }
    const auto party = engine::obj_array_prop(manager, "PlayerCharacters");
    Obj current = engine::obj_prop(manager, "CurrentCharacter");
    std::string text;
    if (contains(party, current)) {
        text = line(current);
    } else {
        for (Obj c : party) {
            const CharInfo i = info_of(c);
            if (i.hp <= 0) continue;
            const std::string m = line(c);
            if (m.empty()) continue;
            if (!text.empty()) text += ". ";
            text += strings::mechanic(i.name, m);
        }
    }
    if (text.empty()) text = none;
    if (!shared.empty()) text += ". " + shared;
    log::write("battle", std::format("{} -> \"{}\"", what, text));
    speech::speak(text, speech::Kind::Answer);
}

void speak_mechanic() { speak_current("gauge", strings::no_mechanic, mechanic_line); }

// Both as the party's portraits show them.
void speak_hp() {
    speak_current("hp key", strings::no_fighters, [](Obj c) {
        const CharInfo i = info_of(c);
        return strings::hp(format_number(i.hp), i.max_hp);
    });
}

void speak_ap() {
    speak_current("ap key", strings::no_fighters, [](Obj c) { return strings::ap_line(format_number(info_of(c).ap)); },
                  gradient_line(engine::resolve(g_manager)));
}

void on_review(core::Command c) {
    const auto t0 = Clock::now();
    on_review_inner(c);
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count();
    if (us >= 4000) log::write("perf", std::format("battle review: {:.1f} ms", us / 1000.0));
}
void on_review_inner(core::Command c) {
    Obj manager = engine::resolve(g_manager);
    if (!active()) {
        speech::speak(strings::not_in_battle, speech::Kind::Answer);
        return;
    }
    const auto fighters = review_fighters(manager);
    if (fighters.empty()) {
        speech::speak(strings::no_fighters, speech::Kind::Answer);
        return;
    }
    // Free aim starting or ending changes what the lists hold: start over from the first entry.
    static bool reviewed_aiming = false;
    if (cues::battle_aiming() != reviewed_aiming) {
        reviewed_aiming = cues::battle_aiming();
        g_review = {};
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
        if (cues::battle_aiming()) cues::choose_aim_line(fighters[k], 0);
        if (moving_fighter || it == fighters.end()) {
            core::MessageBuilder mb;
            if (fighters[k] == engine::resolve(g_hud)) mb.add(strings::damage_log);
            mb.add(buffer_lines(fighters[k], manager)[0]);
            if (n > 1) mb.add(strings::position(static_cast<int>(k), static_cast<int>(n)));
            const std::string text = mb.build();
            log::write("battle", std::format("review fighter -> \"{}\"", text));
            speech::speak(text, speech::Kind::Answer);
            if (moving_fighter) return;
        }
    }
    Obj f = engine::resolve(g_review.fighter);
    const auto lines = buffer_lines(f, manager);
    if (cues::battle_aiming()) g_review.line = cues::aim_line(f);  // a spent target shifts the lines
    if (c == core::Command::NextLine && g_review.line + 1 < lines.size()) ++g_review.line;
    if (c == core::Command::PreviousLine && g_review.line > 0) --g_review.line;
    g_review.line = std::min(g_review.line, lines.size() - 1);
    if (cues::battle_aiming()) cues::choose_aim_line(f, g_review.line);
    log::write("battle", std::format("review line {} -> \"{}\"", g_review.line, lines[g_review.line]));
    speech::speak(lines[g_review.line], speech::Kind::Answer);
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
    g_gradient_charges = -1;
    g_target_spoken.clear();
    g_targeting_since = {};
    g_wheel_spoken.clear();
    g_review = {};
    g_enemies.clear();
    g_hp.clear();
    g_popups.clear();
    g_damage_log.clear();
    g_instant_who = nullptr;
    g_instant_word.clear();
    g_skill_buffers.clear();
    g_statuses.clear();
    g_moving_counts.clear();
    g_banner_said.clear();
    g_banner_gone.clear();
    g_tooltip_name.clear();
    cues::reset();
    press_cue::reset();
}

}  // namespace

namespace battle {

void set_config(const core::Config& config) {
    g_damage_mode = config.damage;
    g_repeat_skills = config.repeat_skills;
}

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

// The gradient gauge changed (its widget was told), or a battle began: say a charge just gained.
// Spending is the player's own choice, and a gauge the game doesn't show isn't spoken of.
void on_gradient_gauge() {
    Obj manager = engine::resolve(g_manager);
    Obj system = engine::obj_prop(manager, "GradientGaugeSystem");
    if (!system) return;
    const int now = engine::int_prop(system, "AvailableCharges").value_or(0);
    const int before = std::exchange(g_gradient_charges, now);
    if (now == before) return;
    log::write("battle", std::format("gradient charges {} -> {}", before, now));
    if (before < 0 || now < before || gradient_line(manager).empty()) return;
    speech::speak(strings::gradient_gained(now, engine::int_prop(system, "MaxCharges").value_or(0)), speech::Kind::Event);
}

void log_damage(const std::string& line) {
    g_damage_log.insert(g_damage_log.begin(), line);
    if (g_damage_log.size() > kDamageLogMax) g_damage_log.pop_back();
    // Reading the log: stay on the same hit as newer ones push it down.
    if (g_review.fighter == g_hud) ++g_review.line;
}

// The number over a fighter that was healed (WBP_JRPG_HPHealing). A hit the target absorbs has no
// damage number, only this one, with "Absorbed" beside it (EHealReason 4). The word is said as the
// first hit lands, even at full health; the amount follows as any heal's does, from the health.
void on_heal_popup(Obj widget) {
    if (engine::byte_prop(widget, "Reason").value_or(0) != 4) return;
    Obj who = engine::obj_prop(widget, "Actor_Reference");
    Obj stats = stats_of(who);
    if (!stats) return;
    std::string word = engine::text_prop(engine::obj_prop(widget, "TextBlock_SecondFeedback_Weak"), "Text").value_or("");
    if (word.empty()) word = strings::affinities[5];
    const std::string name = info_of(who).name;
    core::MessageBuilder mb;
    mb.add(name);
    mb.add(strings::healed(format_number(engine::number_prop(widget, "HealValue").value_or(0))));
    mb.add(word);
    const std::string line = mb.build();
    log::write("battle", std::format("heal popup: {}", line));
    log_damage(line);
    g_popups.push_back({stats.p, name, word, false, Clock::now()});
}

// The number over a fighter that was hit (WBP_HUD_DamageFeedback, one per hit). Beside it the game
// writes how the target takes that element, from BaseTypeAffinity: "Weakness!" in its own text,
// "Resistant", "Nullified" or "Absorbed" in another; nothing when neutral. Construct fills both
// before this runs, so the words are the game's, in its language. A critical's number is gold, and
// an element other than Physical has its icon beside it. All of it goes to the damage log; speech
// leaves the element out (user, 2026-12-19).
void on_damage_popup(Obj widget) {
    if (engine::is_a(widget, "WBP_JRPG_HPHealing_C")) return on_heal_popup(widget);
    if (!engine::is_a(widget, "WBP_HUD_DamageFeedback_C")) return;
    Obj damages = engine::obj_prop(widget, "BattleDamages");
    const int affinity = engine::byte_prop(damages, "BaseTypeAffinity").value_or(0);
    Obj who = engine::obj_prop(widget, "Actor_Reference");
    Obj stats = stats_of(who);
    if (!stats) return;
    if (engine::byte_prop(damages, "DamageReason").value_or(0) == 1) press_cue::on_outcome(who, "damage");
    std::string word;
    if (affinity >= 2 && affinity < static_cast<int>(strings::affinities.size())) {
        Obj block = engine::obj_prop(widget, affinity == 2 ? "TextBlock_SecondFeedback_Weak" : "TextBlock_SecondFeedback_Resistant");
        word = engine::text_prop(block, "Text").value_or("");
        if (word.empty()) word = strings::affinities[static_cast<size_t>(affinity)];
    }
    const std::string number = text_of_prop(widget, "DamageText");  // hidden (empty) at 0
    const bool crit = !number.empty() && engine::bool_prop(damages, "IsCriticalHit").value_or(false);
    Obj icon = engine::obj_prop(widget, "Element_Picture");
    // No icon means Physical; any other element without one isn't named.
    size_t e = engine::byte_prop(damages, "FinalAttackElement").value_or(0);
    if (e != 1 && (!icon || hidden(icon))) e = 0;
    const std::string_view element = e < strings::elements.size() ? strings::elements[e] : std::string_view{};
    const std::string name = info_of(who).name;
    // Who did it, as the battle shows it. Not for a status or a Lumina (EDamageReason 2 BuffEffect, 6
    // Lumina): nobody is seen hitting then, and a status's popup says its own name ("Burn").
    const std::string cause = text_of_prop(widget, "TextBlock_ReasonFeedback");
    const int reason = engine::byte_prop(damages, "DamageReason").value_or(0);
    Obj source = engine::obj_prop(damages, "SourceCharacter");
    const std::string by = source && !(source == stats) && cause.empty() && reason != 2 && reason != 6
                               ? engine::text_prop(source, "CharacterDisplayName").value_or("") : std::string();
    core::MessageBuilder mb;
    mb.add(by.empty() ? name : strings::hit_by(by, name));
    mb.add(cause);
    if (number.empty()) mb.add(element);
    else mb.add(element.empty() ? number : strings::elemental(number, element));
    if (crit) mb.add(strings::critical);
    mb.add(word);
    const std::string line = mb.build();
    log::write("battle", std::format("damage popup: {} (affinity {}, element {}, reason {})", line, affinity, e, reason));
    if (!number.empty() || !word.empty()) log_damage(line);
    if (crit || !word.empty()) g_popups.push_back({stats.p, name, word, crit, Clock::now()});
}

void on_action_banner_hidden(Obj banner) {
    if (!engine::is_a(banner, "WBP_HUD_BattleActionTooltip_C")) return;
    log::write("battle", "action banner Disappear");
    // The game calls Disappear several times in a row; only the first counts.
    const std::string text = banner_text(banner, false).value_or("");
    if (!text.empty() && text == g_banner_gone) return;
    if (!text.empty() && text != g_banner_said) speak_action(text, "caught on hide");
    g_banner_gone = text;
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
            for (Obj e : engine::obj_array_prop(manager, "DeadEnemies")) {
                log::write("battle", std::format("dead enemy {}: HP {}", info_of(e).name, info_of(e).hp));
            }
            check_hp(manager, true);  // the last enemy's killing blow, said before letting go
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
    if (g_gradient_charges < 0) on_gradient_gauge();  // what the battle starts with, unspoken
    timed("enemies", [&] { check_enemies(manager); });
    timed("turn", [&] { check_turn(manager); });
    timed("wheels", [&] { check_skill_wheels(); });
    timed("tooltip", [&] { check_skill_tooltip(); });  // the skill's name before its target
    timed("target", [&] { check_target(manager); });
    timed("hp", [&] { check_hp(manager); });
    timed("statuses", [&] { check_statuses(manager); });
    timed("action", [&] { check_action_banner(); });
}

bool active() {
    Obj manager = engine::resolve(g_manager);
    return manager && !engine::obj_array_prop(manager, "Enemies").empty();
}
Obj manager() { return active() ? engine::resolve(g_manager) : Obj{}; }
Obj reviewed_fighter() {
    Obj f = engine::resolve(g_review.fighter);
    return engine::is_a(f, "BP_jRPG_Character_Battle_Base_C") ? f : Obj{};
}


}  // namespace battle

}  // namespace e33::ui
