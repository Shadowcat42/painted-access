// Says who the player has switched to while exploring ([speech] character_switch).
//
// BP_jRPG_Character_World's switch button calls CharacterSwitch, which, if switching is allowed just then, writes the
// new character to the game instance (CurrentCharacterWorld, CurrentCharacterWorldEnum) at once. Cutscenes and some
// conversations change it the same way, so only a change next to a press counts as the player's own (core::OwnSwitch).
#include <chrono>
#include <format>
#include <string>

#include "core/play_state.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::switching {

namespace {

bool g_on = true;
core::OwnSwitch g_switch(1000);

uint64_t now_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The name the party has in the game's menus.
std::string name_of(Obj gi, int who) {
    engine::Call id = engine::Call::on_class("BP_FL_CharacterDataHelpers_C", "ToHardcodedName");
    if (!id || !id.number_arg("Character", who).obj_arg("__WorldContext", engine::player_pawn()).invoke()) return {};
    engine::Call data(gi, "GetCharacterByID");
    if (!data || !data.name_arg("CharacterId", id, "HardcodedName").invoke()) return {};
    return character_name(data.obj("CharacterData"));
}

}  // namespace

void set_config(const core::Config& c) { g_on = c.character_switch; }

void on_pressed() { g_switch.pressed(now_ms()); }

void frame() {
    Obj gi = engine::obj_prop(engine::world(), "OwningGameInstance");
    const auto who = gi ? engine::byte_prop(gi, "CurrentCharacterWorldEnum") : std::nullopt;
    if (!who) return;
    const int now = static_cast<int>(*who);
    if (!g_switch.update(now_ms(), now)) return;
    const std::string name = name_of(gi, now);
    log::write("switch", std::format("now character {}: \"{}\"{}", now, name, g_on ? "" : ", not said: turned off"));
    if (g_on && !name.empty()) speech::speak(name, speech::Kind::Answer);
}

}  // namespace e33::ui::switching
