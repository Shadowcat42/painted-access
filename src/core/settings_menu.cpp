#include "core/settings_menu.h"

#include <algorithm>
#include <cctype>
#include <format>

#include "core/message.h"
#include "core/strings.h"

namespace e33::core {

namespace {

constexpr int kEscape = 0x1B;
constexpr int kBackspace = 0x08;

bool is_stick(Button b) {
    return b == Button::RStickUp || b == Button::RStickDown || b == Button::RStickLeft || b == Button::RStickRight;
}

std::string command_label(Command c) {
    std::string s(strings::command_names[static_cast<size_t>(c)]);
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

}  // namespace

SettingsMenu::SettingsMenu(Config c) : cfg_(std::move(c)) {
    cats_.push_back({std::string(strings::cat_speech),
                     {},
                     {{std::string(strings::group_general), {{Id::Dialogue}, {Id::Subtitles}, {Id::AnnounceLayer}, {Id::ButtonNames}}, {}},
                      {std::string(strings::group_speech_battle), {{Id::RepeatSkills}, {Id::Damage}}, {}},
                      {std::string(strings::cat_navigation),
                       {{Id::SayDistance}, {Id::SaySearch}, {Id::SayFacing}, {Id::SayPace}, {Id::SayRideCamp}, {Id::SayFlags}, {Id::PromptTargets}, {Id::CharacterSwitch}},
                       {}}}});
    cats_.push_back({std::string(strings::cat_controller), {{Id::ModButton}, {Id::HoldMs}}});
    cats_.push_back({std::string(strings::cat_navigation),
                     {{Id::AutoMoves}, {Id::LedgeGuard}, {Id::GuideDirections}, {Id::ScanRange}, {Id::Directions}, {Id::ClimbGuide},
                      {Id::Explore}, {Id::ExplorePings}, {Id::ExploreWalls}, {Id::ExploreThings}, {Id::ExplorePeople}, {Id::ExploreExits},
                      {Id::ExploreWays}, {Id::ExploreEnemies}, {Id::ExploreTraversal}, {Id::ExploreBreakables}}});
    cats_.push_back({std::string(strings::cat_assists), {{Id::WiderWindows}, {Id::PressCue}, {Id::PressLead}, {Id::StrikeReach}, {Id::StrikePing}, {Id::EnemiesStay}, {Id::Awareness}, {Id::JumpHelp}, {Id::MapTravel}, {Id::AutoAim}}});
    // Commands, in groups by where they're used.
    struct Group {
        std::string_view name;
        std::vector<Command> cmds;
    };
    const std::vector<Group> groups = {
        {strings::group_navigation,
         {Command::NextItem, Command::PreviousItem, Command::NextCategory, Command::PreviousCategory, Command::WhereIsItem, Command::HideItem, Command::Travel, Command::WhereAmI, Command::Unexplored,
          Command::Guide, Command::AutoWalk, Command::Facing, Command::SnapCamera, Command::SnapCameraLeft,
          Command::SnapCameraRight, Command::LedgeGuard, Command::Objective}},
        {strings::group_explore, {Command::Explore, Command::DropMark, Command::DeleteMark, Command::RenameMark}},
        {strings::group_battle, {Command::NextFighter, Command::PreviousFighter, Command::NextLine, Command::PreviousLine,
                                 Command::Hp, Command::Ap, Command::Mechanic, Command::Resource, Command::Describe}},
        {strings::group_general, {Command::Settings, Command::ScreenButtons, Command::RepeatLast, Command::ResetSpeech, Command::Help}},
    };
    for (const Id id : {Id::PadCommand, Id::KeyCommand}) {
        Category cat{std::string(id == Id::PadCommand ? strings::cat_pad_commands : strings::cat_key_commands), {}, {}};
        for (const auto& g : groups) {
            Category sub{std::string(g.name), {}, {}};
            for (Command cmd : g.cmds) sub.items.push_back({id, cmd});
            cat.groups.push_back(std::move(sub));
        }
        cats_.push_back(std::move(cat));
    }
    // The volume for all sounds, then every sound cue by name, in groups: Confirm plays it, left and right change its volume.
    static_assert(glossary_sounds.size() == strings::cue_names.size());
    Category glossary{std::string(strings::cat_glossary), {{Id::CueVolume}}, {}};
    struct Sounds {
        std::string_view name;
        std::vector<size_t> cues;  // indexes into cue_names
    };
    const std::vector<Sounds> sound_groups = {
        {strings::sounds_guide, {4, 41, 5, 2, 3}},
        {strings::sounds_ground, {0, 1, 28, 29, 30, 6, 31, 32}},
        {strings::sounds_explore, {17, 18, 19, 20, 27, 24, 21, 22, 23, 13, 14, 15, 16, 37, 38}},
        {strings::sounds_battle, {7, 8, 9, 10, 25, 26, 11, 12}},
        {strings::sounds_volley, {33, 34, 35, 36}},
        {strings::sounds_cutscenes, {39, 40}},
    };
    for (const auto& g : sound_groups) {
        Category sub{std::string(g.name), {}, {}};
        for (const size_t i : g.cues) sub.items.push_back({Id::GlossaryCue, Command::Count, i});
        glossary.groups.push_back(std::move(sub));
    }
    cats_.push_back(std::move(glossary));
    cats_.push_back({std::string(strings::cat_updates), {{Id::UpdateCheck}, {Id::CheckNow}, {Id::DownloadMaps}}});
}

std::string SettingsMenu::label(const Item& it) const {
    switch (it.id) {
        case Id::AnnounceLayer: return std::string(strings::set_announce_layer);
        case Id::Dialogue: return std::string(strings::set_dialogue);
        case Id::Subtitles: return std::string(strings::set_subtitles);
        case Id::RepeatSkills: return std::string(strings::set_repeat_skills);
        case Id::PromptTargets: return std::string(strings::set_prompt_targets);
        case Id::SayDistance: return std::string(strings::set_say_distance);
        case Id::SaySearch: return std::string(strings::set_say_search);
        case Id::SayFacing: return std::string(strings::set_say_facing);
        case Id::SayPace: return std::string(strings::set_say_pace);
        case Id::SayRideCamp: return std::string(strings::set_say_ride_camp);
        case Id::SayFlags: return std::string(strings::set_say_flags);
        case Id::CharacterSwitch: return std::string(strings::set_character_switch);
        case Id::GlossaryCue: {
            std::string s(strings::cue_names[it.cue]);
            if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
            return s;
        }
        case Id::ButtonNames: return std::string(strings::set_button_names);
        case Id::ModButton: return std::string(strings::set_mod_button);
        case Id::HoldMs: return std::string(strings::set_hold_ms);
        case Id::Damage: return std::string(strings::set_damage);
        case Id::AutoMoves: return std::string(strings::set_auto_moves);
        case Id::LedgeGuard: return std::string(strings::set_ledge_guard);
        case Id::GuideDirections: return std::string(strings::set_guide_directions);
        case Id::CueVolume: return std::string(strings::set_cue_volume);
        case Id::ScanRange: return std::string(strings::set_scan_range);
        case Id::Directions: return std::string(strings::set_directions);
        case Id::ClimbGuide: return std::string(strings::set_climb_guide);
        case Id::Explore: return std::string(strings::set_explore);
        case Id::ExploreWalls: return std::string(strings::set_explore_walls);
        case Id::ExploreThings: return std::string(strings::set_explore_things);
        case Id::ExplorePeople: return std::string(strings::set_explore_people);
        case Id::ExploreExits: return std::string(strings::set_explore_exits);
        case Id::ExploreTraversal: return std::string(strings::set_explore_traversal);
        case Id::ExplorePings: return std::string(strings::set_explore_pings);
        case Id::ExploreEnemies: return std::string(strings::set_explore_enemies);
        case Id::ExploreBreakables: return std::string(strings::set_explore_breakables);
        case Id::ExploreWays: return std::string(strings::set_explore_ways);
        case Id::WiderWindows: return std::string(strings::set_wider_windows);
        case Id::PressCue: return std::string(strings::set_press_cue);
        case Id::PressLead: return std::string(strings::set_press_lead);
        case Id::StrikeReach: return std::string(strings::set_strike_reach);
        case Id::StrikePing: return std::string(strings::set_strike_ping);
        case Id::EnemiesStay: return std::string(strings::set_enemies_stay);
        case Id::Awareness: return std::string(strings::set_awareness);
        case Id::JumpHelp: return strings::set_jump_help(cfg_.jump_key.empty() ? cfg_.button_name(cfg_.jump_button) : std::string_view(cfg_.jump_key));
        case Id::MapTravel: return std::string(strings::set_map_travel);
        case Id::AutoAim: return std::string(strings::set_auto_aim);
        case Id::UpdateCheck: return std::string(strings::set_update_check);
        case Id::CheckNow: return std::string(strings::set_check_now);
        case Id::DownloadMaps: return std::string(strings::set_download_maps);
        case Id::PadCommand:
        case Id::KeyCommand: return command_label(it.cmd);
    }
    return {};
}

std::string SettingsMenu::value(const Item& it) const {
    const auto onoff = [](bool b) { return std::string(b ? strings::state_on : strings::state_off); };
    switch (it.id) {
        case Id::AnnounceLayer: return onoff(cfg_.announce_mod_layer);
        case Id::Dialogue: return onoff(cfg_.read_dialogue);
        case Id::Subtitles: return onoff(cfg_.read_subtitles);
        case Id::RepeatSkills: return onoff(cfg_.repeat_skills);
        case Id::PromptTargets: return onoff(cfg_.prompt_targets);
        case Id::SayDistance: return onoff(cfg_.say_distance);
        case Id::SaySearch: return onoff(cfg_.say_search);
        case Id::SayFacing: return onoff(cfg_.say_facing);
        case Id::SayPace: return onoff(cfg_.say_pace);
        case Id::SayRideCamp: return onoff(cfg_.say_ride_camp);
        case Id::SayFlags: return onoff(cfg_.say_flags);
        case Id::CharacterSwitch: return onoff(cfg_.character_switch);
        case Id::GlossaryCue: {
            const int v = cfg_.sound_volumes[sound_index(glossary_sounds[it.cue])];
            return v ? strings::percent(v) : std::string(strings::state_off);
        }
        case Id::ButtonNames:
            return std::string(cfg_.names == ButtonNames::Xbox ? strings::names_xbox : strings::names_playstation);
        case Id::ModButton: return std::string(cfg_.button_name(cfg_.mod_button));
        case Id::HoldMs: return strings::milliseconds(cfg_.hold_ms);
        case Id::Damage:
            return std::string(cfg_.damage == DamageMode::Total     ? strings::damage_total
                               : cfg_.damage == DamageMode::Instant ? strings::damage_instant
                                                                    : strings::damage_each);
        case Id::AutoMoves: return onoff(cfg_.nav.auto_moves);
        case Id::LedgeGuard: return onoff(cfg_.nav.ledge_guard);
        case Id::GuideDirections: return std::string(strings::guide_directions_values[static_cast<size_t>(cfg_.nav.guide)]);
        case Id::CueVolume:
            if (cfg_.nav.cue_volume == 0) return std::string(strings::state_off);
            return strings::percent(cfg_.nav.cue_volume);
        case Id::ScanRange: return strings::metres(cfg_.nav.scan_range);
        case Id::Directions:
            return std::string(cfg_.nav.directions == DirectionWords::Compass ? strings::directions_compass : strings::directions_camera);
        case Id::ClimbGuide: return std::string(strings::climb_guide_values[static_cast<size_t>(cfg_.nav.climb_guide)]);
        case Id::Explore: return onoff(cfg_.nav.explore);
        case Id::ExploreWalls: return onoff(cfg_.nav.explore_walls);
        case Id::ExploreThings: return onoff(cfg_.nav.explore_things);
        case Id::ExplorePeople: return onoff(cfg_.nav.explore_people);
        case Id::ExploreExits: return onoff(cfg_.nav.explore_exits);
        case Id::ExploreTraversal: return onoff(cfg_.nav.explore_traversal);
        case Id::ExplorePings: return std::string(strings::explore_pings_values[static_cast<size_t>(cfg_.nav.explore_pings)]);
        case Id::ExploreEnemies: return onoff(cfg_.nav.explore_enemies);
        case Id::ExploreBreakables: return onoff(cfg_.nav.explore_breakables);
        case Id::ExploreWays: return onoff(cfg_.nav.explore_ways);
        case Id::WiderWindows: return onoff(cfg_.assists.wider_windows);
        case Id::StrikeReach: return onoff(cfg_.assists.strike_reach);
        case Id::PressCue: return onoff(cfg_.assists.press_cue);
        case Id::PressLead: return strings::milliseconds(cfg_.assists.press_lead);
        case Id::StrikePing: return onoff(cfg_.assists.strike_ping);
        case Id::EnemiesStay: return onoff(cfg_.assists.enemies_stay);
        case Id::JumpHelp: return onoff(cfg_.assists.jump_help);
        case Id::MapTravel: return onoff(cfg_.assists.map_travel);
        case Id::AutoAim: return onoff(cfg_.assists.auto_aim);
        case Id::Awareness: return std::string(strings::awareness_values[static_cast<size_t>(cfg_.assists.awareness)]);
        case Id::UpdateCheck: return onoff(cfg_.update_check);
        case Id::CheckNow: return {};
        case Id::DownloadMaps: return download_ ? strings::maps_percent(*download_) : std::string();
        case Id::PadCommand: {
            const auto& b = cfg_.pad[static_cast<size_t>(it.cmd)];
            return b ? cfg_.chord_name(*b) : std::string(strings::unbound);
        }
        case Id::KeyCommand: {
            const int vk = cfg_.keys[static_cast<size_t>(it.cmd)];
            return vk ? key_spoken_name(vk) : std::string(strings::unbound);
        }
    }
    return {};
}

const SettingsMenu::Category& SettingsMenu::current() const {
    const Category& c = cats_[cat_];
    return in_group_ ? c.groups[grp_ - c.items.size()] : c;
}

std::string SettingsMenu::describe_group(size_t i) const {
    const Category& c = cats_[cat_];
    if (i < c.items.size()) return describe_item(i);
    return MessageBuilder()
        .add(c.groups[i - c.items.size()].name)
        .add(strings::position(static_cast<int>(i), static_cast<int>(c.items.size() + c.groups.size())))
        .build();
}

std::string SettingsMenu::map_download(std::optional<int> percent, uint64_t now_ms) {
    download_ = percent;
    const bool here = in_category_ && (cats_[cat_].groups.empty() || in_group_) && current().items[item_].id == Id::DownloadMaps;
    if (!here || !percent) {
        download_said_ = -1;
        return {};
    }
    const int tenth = *percent / 10;
    if (download_said_ < 0) {  // just come to it: that said where it stands
        download_said_ = tenth;
        download_said_at_ = now_ms;
        return {};
    }
    if (tenth <= download_said_ || now_ms - download_said_at_ < 3000) return {};
    download_said_ = tenth;
    download_said_at_ = now_ms;
    return strings::percent(*percent);
}

std::string SettingsMenu::describe_item(size_t i) const {
    const auto& items = current().items;
    return MessageBuilder()
        .add(label(items[i]))
        .add(value(items[i]))
        .add(strings::position(static_cast<int>(i), static_cast<int>(items.size() + current().groups.size())))
        .build();
}

// Categories, then Help.
std::string SettingsMenu::describe_category(size_t i) const {
    const std::string name = i < cats_.size() ? cats_[i].name : std::string(strings::settings_help);
    return MessageBuilder().add(name).add(strings::position(static_cast<int>(i), static_cast<int>(cats_.size() + 1))).build();
}

MenuReply SettingsMenu::open() {
    in_category_ = false;
    in_group_ = false;
    cat_ = 0;
    grp_ = 0;
    item_ = 0;
    capture_ = Capture::None;
    down_.reset();
    return {MessageBuilder().add(strings::settings_title).add(describe_category(0)).build()};
}

MenuReply SettingsMenu::press(MenuKey k) {
    if (capture_ != Capture::None) {
        // Only the capture's own keys get here (the UI routes the rest to pad_button / key).
        return {};
    }
    if (!in_category_) {
        const size_t count = cats_.size() + 1;
        switch (k) {
            case MenuKey::Up:
                if (cat_ > 0) --cat_;
                return {describe_category(cat_)};
            case MenuKey::Down:
                if (cat_ + 1 < count) ++cat_;
                return {describe_category(cat_)};
            case MenuKey::Confirm:
            case MenuKey::Right:
                if (cat_ == cats_.size()) return {{}, false, false, true};  // Help
                in_category_ = true;
                in_group_ = false;
                grp_ = 0;
                item_ = 0;
                if (!cats_[cat_].groups.empty()) return {MessageBuilder().add(cats_[cat_].name).add(describe_group(0)).build()};
                return {MessageBuilder().add(cats_[cat_].name).add(describe_item(0)).build()};
            case MenuKey::Back: return {std::string(strings::settings_closed), false, true};
            default: return {};
        }
    }
    // A category's list of groups, after the items of its own if it has any.
    const size_t own = cats_[cat_].items.size();
    const bool listed = !cats_[cat_].groups.empty() && !in_group_;
    const bool on_own = listed && grp_ < own;
    if (on_own) item_ = grp_;
    if (listed && (!on_own || k == MenuKey::Up || k == MenuKey::Down || k == MenuKey::Back)) {
        const size_t count = own + cats_[cat_].groups.size();
        switch (k) {
            case MenuKey::Up:
                if (grp_ > 0) --grp_;
                return {describe_group(grp_)};
            case MenuKey::Down:
                if (grp_ + 1 < count) ++grp_;
                return {describe_group(grp_)};
            case MenuKey::Confirm:
            case MenuKey::Right:
                in_group_ = true;
                item_ = 0;
                return {MessageBuilder().add(current().name).add(describe_item(0)).build()};
            case MenuKey::Back:
                in_category_ = false;
                return {describe_category(cat_)};
            default: return {};
        }
    }
    const auto& items = current().items;
    const Item& it = items[item_];
    switch (k) {
        case MenuKey::Up:
            if (item_ > 0) --item_;
            return {describe_item(item_)};
        case MenuKey::Down:
            if (item_ + 1 < items.size()) ++item_;
            return {describe_item(item_)};
        case MenuKey::Left: return adjust(it, -1);
        case MenuKey::Right: return adjust(it, +1);
        case MenuKey::Confirm:
            if (it.id == Id::GlossaryCue) {
                MenuReply r;
                r.play_cue = static_cast<int>(it.cue);
                return r;
            }
            if (it.id == Id::CheckNow) {
                MenuReply r;
                r.check_updates = true;
                return r;
            }
            if (it.id == Id::DownloadMaps) {
                MenuReply r;
                r.download_maps = true;
                return r;
            }
            if (it.id == Id::PadCommand || it.id == Id::KeyCommand || it.id == Id::ModButton) return start_capture(it);
            return adjust(it, +1);
        case MenuKey::Clear:
            if (it.id == Id::PadCommand) return bind_pad(it.cmd, std::nullopt);
            if (it.id == Id::KeyCommand) return bind_key(it.cmd, 0);
            return {};
        case MenuKey::Back:
            if (in_group_) {
                in_group_ = false;
                return {describe_group(grp_)};
            }
            in_category_ = false;
            return {describe_category(cat_)};
    }
    return {};
}

MenuReply SettingsMenu::adjust(const Item& it, int dir) {
    auto step = [&](int v, int lo, int hi, int by) { return std::clamp(v + dir * by, lo, hi); };
    switch (it.id) {
        case Id::AnnounceLayer: cfg_.announce_mod_layer = !cfg_.announce_mod_layer; break;
        case Id::Dialogue: cfg_.read_dialogue = !cfg_.read_dialogue; break;
        case Id::Subtitles: cfg_.read_subtitles = !cfg_.read_subtitles; break;
        case Id::RepeatSkills: cfg_.repeat_skills = !cfg_.repeat_skills; break;
        case Id::PromptTargets: cfg_.prompt_targets = !cfg_.prompt_targets; break;
        case Id::SayDistance: cfg_.say_distance = !cfg_.say_distance; break;
        case Id::SaySearch: cfg_.say_search = !cfg_.say_search; break;
        case Id::SayFacing: cfg_.say_facing = !cfg_.say_facing; break;
        case Id::SayPace: cfg_.say_pace = !cfg_.say_pace; break;
        case Id::SayRideCamp: cfg_.say_ride_camp = !cfg_.say_ride_camp; break;
        case Id::SayFlags: cfg_.say_flags = !cfg_.say_flags; break;
        case Id::CharacterSwitch: cfg_.character_switch = !cfg_.character_switch; break;
        case Id::GlossaryCue: {
            // Heard at each step, at the end of the scale too.
            int& now = cfg_.sound_volumes[sound_index(glossary_sounds[it.cue])];
            const int v = step(now, 0, kSoundVolumeMax, 10);
            MenuReply r;
            r.changed = v != now;
            now = v;
            r.speech = value(it);
            r.play_cue = static_cast<int>(it.cue);
            return r;
        }
        case Id::CheckNow:
        case Id::DownloadMaps: return {};
        case Id::ButtonNames:
            apply_button_names(cfg_, cfg_.names == ButtonNames::Xbox ? ButtonNames::PlayStation : ButtonNames::Xbox);
            break;
        case Id::HoldMs: {
            const int v = step(cfg_.hold_ms, 50, 1000, 50);
            if (v == cfg_.hold_ms) return {value(it)};
            cfg_.hold_ms = v;
            break;
        }
        case Id::Damage: {
            const int n = (static_cast<int>(cfg_.damage) + dir + 3) % 3;
            cfg_.damage = static_cast<DamageMode>(n);
            break;
        }
        case Id::AutoMoves: cfg_.nav.auto_moves = !cfg_.nav.auto_moves; break;
        case Id::LedgeGuard: cfg_.nav.ledge_guard = !cfg_.nav.ledge_guard; break;
        case Id::GuideDirections:
            cfg_.nav.guide = static_cast<core::GuideDirections>((static_cast<int>(cfg_.nav.guide) + dir + 3) % 3);
            break;
        case Id::UpdateCheck: cfg_.update_check = !cfg_.update_check; break;
        case Id::Explore: cfg_.nav.explore = !cfg_.nav.explore; break;
        case Id::ExploreWalls: cfg_.nav.explore_walls = !cfg_.nav.explore_walls; break;
        case Id::ExploreThings: cfg_.nav.explore_things = !cfg_.nav.explore_things; break;
        case Id::ExplorePeople: cfg_.nav.explore_people = !cfg_.nav.explore_people; break;
        case Id::ExploreExits: cfg_.nav.explore_exits = !cfg_.nav.explore_exits; break;
        case Id::ExploreTraversal: cfg_.nav.explore_traversal = !cfg_.nav.explore_traversal; break;
        case Id::ExplorePings:
            cfg_.nav.explore_pings = cfg_.nav.explore_pings == ExplorePings::Together ? ExplorePings::InTurn : ExplorePings::Together;
            break;
        case Id::ExploreEnemies: cfg_.nav.explore_enemies = !cfg_.nav.explore_enemies; break;
        case Id::ExploreBreakables: cfg_.nav.explore_breakables = !cfg_.nav.explore_breakables; break;
        case Id::ExploreWays: cfg_.nav.explore_ways = !cfg_.nav.explore_ways; break;
        case Id::WiderWindows: cfg_.assists.wider_windows = !cfg_.assists.wider_windows; break;
        case Id::StrikeReach: cfg_.assists.strike_reach = !cfg_.assists.strike_reach; break;
        case Id::StrikePing: cfg_.assists.strike_ping = !cfg_.assists.strike_ping; break;
        case Id::JumpHelp: cfg_.assists.jump_help = !cfg_.assists.jump_help; break;
        case Id::MapTravel: cfg_.assists.map_travel = !cfg_.assists.map_travel; break;
        case Id::AutoAim: cfg_.assists.auto_aim = !cfg_.assists.auto_aim; break;
        case Id::EnemiesStay: cfg_.assists.enemies_stay = !cfg_.assists.enemies_stay; break;
        case Id::PressCue: cfg_.assists.press_cue = !cfg_.assists.press_cue; break;
        case Id::PressLead: {
            const int v = step(cfg_.assists.press_lead, 100, 800, 25);
            if (v == cfg_.assists.press_lead) return {value(it)};
            cfg_.assists.press_lead = v;
            break;
        }
        case Id::Awareness:
            cfg_.assists.awareness = static_cast<Awareness>((static_cast<int>(cfg_.assists.awareness) + dir + 3) % 3);
            break;
        case Id::Directions:
            cfg_.nav.directions = cfg_.nav.directions == DirectionWords::Compass ? DirectionWords::Camera : DirectionWords::Compass;
            break;
        case Id::ClimbGuide:
            cfg_.nav.climb_guide = static_cast<ClimbGuide>((static_cast<int>(cfg_.nav.climb_guide) + dir + 4) % 4);
            break;
        case Id::CueVolume: {
            const int v = step(cfg_.nav.cue_volume, 0, 100, 10);
            if (v == cfg_.nav.cue_volume) return {value(it)};
            cfg_.nav.cue_volume = v;
            break;
        }
        case Id::ScanRange: {
            const int v = step(cfg_.nav.scan_range, kScanRangeStep, kScanRangeMax, kScanRangeStep);
            if (v == cfg_.nav.scan_range) return {value(it)};
            cfg_.nav.scan_range = v;
            break;
        }
        // Bindings are set by pressing the input (Confirm), not by stepping through every button.
        case Id::ModButton:
        case Id::PadCommand:
        case Id::KeyCommand: return {value(it)};
    }
    return {value(it), true};
}

MenuReply SettingsMenu::start_capture(const Item& it) {
    if (it.id == Id::KeyCommand) {
        capture_ = Capture::Key;
        return {strings::press_key_for(label(it))};
    }
    capture_ = Capture::PadButton;
    down_.reset();
    const std::string cancel(cfg_.button_name(cfg_.mod_button));
    if (it.id == Id::ModButton) return {strings::press_new_mod_button(cancel)};
    return {strings::press_button_for(label(it), cancel)};
}

MenuReply SettingsMenu::pad_down(Button b, uint64_t now_ms) {
    if (capture_ != Capture::PadButton || down_) return {};
    if (b == cfg_.mod_button || current().items[item_].id == Id::ModButton) return pad_button(b);
    down_ = b;
    down_at_ = now_ms;
    return {};
}

MenuReply SettingsMenu::pad_up(Button b) { return down_ == b ? pad_button(b) : MenuReply{}; }

MenuReply SettingsMenu::pad_time(uint64_t now_ms) {
    return down_ && now_ms - down_at_ >= kChordHoldMs ? pad_button({*down_, true}) : MenuReply{};
}

MenuReply SettingsMenu::pad_button(Chord chord) {
    down_.reset();
    if (capture_ != Capture::PadButton) return {};
    const Button b = chord.button;
    const Item& it = current().items[item_];
    if (b == cfg_.mod_button) {
        capture_ = Capture::None;
        return {std::string(strings::cancelled)};
    }
    if (it.id == Id::ModButton) {
        if (is_stick(b)) return {std::string(strings::not_a_mod_button)};
        capture_ = Capture::None;
        return set_mod_button(b);
    }
    capture_ = Capture::None;
    return bind_pad(it.cmd, chord);
}

MenuReply SettingsMenu::key(int key) {
    const int vk = key_code(key);
    if (capture_ != Capture::Key) return {};
    const Item& it = current().items[item_];
    if (vk == kEscape) {
        capture_ = Capture::None;
        return {std::string(strings::cancelled)};
    }
    if (vk == kBackspace) {
        capture_ = Capture::None;
        return bind_key(it.cmd, 0);
    }
    if (arrow_key(key) && !key_mods(key)) return {std::string(strings::arrow_needs_modifier)};
    if (!bindable_key(key)) return {std::string(strings::key_not_bindable)};
    capture_ = Capture::None;
    return bind_key(it.cmd, key);
}

MenuReply SettingsMenu::cancel() {
    if (capture_ == Capture::None) return {};
    capture_ = Capture::None;
    down_.reset();
    return {std::string(strings::cancelled)};
}

// The new input moves from any command it clashes with; that command gets this one's old input.
MenuReply SettingsMenu::bind_pad(Command c, std::optional<Chord> b) {
    const size_t i = static_cast<size_t>(c);
    const std::optional<Chord> old = cfg_.pad[i];
    if (old == b) return {value({Id::PadCommand, c})};
    MessageBuilder mb;
    cfg_.pad[i] = b;
    mb.add(value({Id::PadCommand, c}));
    for (size_t j = 0; b && j < kCommandCount; ++j) {
        const auto other = static_cast<Command>(j);
        if (j == i || cfg_.pad[j] != b || !contexts_clash(c, other)) continue;
        cfg_.pad[j] = old;
        mb.add(strings::swapped_with(command_label(other), value({Id::PadCommand, other})));
    }
    return {mb.build(), true};
}

MenuReply SettingsMenu::bind_key(Command c, int vk) {
    const size_t i = static_cast<size_t>(c);
    const int old = cfg_.keys[i];
    if (old == vk) return {value({Id::KeyCommand, c})};
    MessageBuilder mb;
    cfg_.keys[i] = vk;
    mb.add(value({Id::KeyCommand, c}));
    for (size_t j = 0; vk && j < kCommandCount; ++j) {
        const auto other = static_cast<Command>(j);
        if (j == i || cfg_.keys[j] != vk || !contexts_clash(c, other)) continue;
        cfg_.keys[j] = old;
        mb.add(strings::swapped_with(command_label(other), value({Id::KeyCommand, other})));
    }
    return {mb.build(), true};
}

// A command on the new mod button could never be pressed: it takes the old mod button instead.
MenuReply SettingsMenu::set_mod_button(Button b) {
    const Button old = cfg_.mod_button;
    cfg_.mod_button = b;
    MessageBuilder mb;
    mb.add(cfg_.button_name(b));
    for (size_t j = 0; j < kCommandCount; ++j) {
        if (!cfg_.pad[j] || cfg_.pad[j]->button != b) continue;
        cfg_.pad[j]->button = old;
        mb.add(strings::swapped_with(command_label(static_cast<Command>(j)), cfg_.chord_name(*cfg_.pad[j])));
    }
    return {mb.build(), true};
}

}  // namespace e33::core
