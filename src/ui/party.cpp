// The game menu's first page (WBP_GM_TeamOverview3D_Page): a card per character, and a button that puts
// the focused one in the party or takes them out.
//
// From the scripts: the card (WBP_TeamCard_CharacterStatus) shows PartyIndicatorOverlay on those in
// the party and hides it, dimming the card, on the others (OnAddedToGroup, OnRemovedFromGroup). The
// button's press (named after BackToExploration, but it's the toggle's) adds while fewer than three
// are in, and removes while someone else alive stays; otherwise the prompt shakes and nothing changes.
//
// The mod sees that press after the game has handled it, and its own tick can run in between. So a
// change is told from the badge, and the press only says why nothing changed.
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "core/message.h"
#include "core/strings.h"
#include "log.h"
#include "speech/speech.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::party {

namespace {

constexpr int kPartySize = 3;  // the page's script: Less_IntInt(CurrentParty length, 3)

engine::Ref g_card;         // the card focused
bool g_in = false;          // ... and whether it had the badge
bool g_changed = false;     // the badge changed since the last press handled

bool in_party(Obj card) {
    Obj badge = engine::obj_prop(card, "PartyIndicatorOverlay");
    return badge && !hidden(badge);
}

std::vector<Obj> cards(Obj page) {
    std::vector<Obj> out;
    for (Obj c : panel_children(engine::obj_prop(page, "CharacterStatusGrid")))
        if (engine::is_a(c, "WBP_TeamCard_CharacterStatus_C")) out.push_back(c);
    return out;
}

int size_with(Obj card) {
    int n = 0;
    for (Obj c : cards(ancestor_of_class(card, "WBP_GM_TeamOverview3D_Page_C", 32))) n += in_party(c);
    return n;
}

// "Level", "32" -> "Level 32".
std::string level(Obj card) {
    std::string out;
    for (const std::string& t : text_parts(engine::obj_prop(card, "WBP_CharacterLevel"))) out += (out.empty() ? "" : " ") + t;
    return out;
}

void check(Obj card) {
    const bool now = in_party(card);
    if (now == g_in) return;
    g_in = now;
    g_changed = true;
    const int n = size_with(card);
    log::write("party", std::format("{} {}, {} in", text_of_prop(card, "CharacterName"), now ? "added" : "removed", n));
    speech::speak(now ? strings::party_added(n, kPartySize) : strings::party_removed(n, kPartySize), speech::Kind::Answer);
}

}  // namespace

std::string line(Obj card) {
    return core::MessageBuilder()
        .add(text_of_prop(card, "CharacterName"))
        .add(in_party(card) ? strings::in_party : strings::not_in_party)
        .add(level(card))
        .add(text_of(engine::obj_prop(card, "WBP_HealthBar")))
        .build();
}

std::vector<std::string> lines(Obj page) {
    std::vector<std::string> out;
    for (Obj c : cards(page)) out.push_back(line(c));
    return out;
}

void on_focus(Obj owner) {
    if (!engine::is_a(owner, "WBP_TeamCard_CharacterStatus_C")) {
        g_card = {};
        return;
    }
    g_card = engine::ref(owner);
    g_in = in_party(owner);
    g_changed = false;
}

void on_toggle_pressed() {
    Obj card = engine::resolve(g_card);
    if (!card) return;
    check(card);
    if (std::exchange(g_changed, false)) return;
    const int n = size_with(card);
    const std::string_view why = !g_in ? strings::party_full : n <= 1 ? strings::party_last : strings::party_others_down;
    log::write("party", std::format("refused with {} in: {}", n, why));
    speech::speak(why, speech::Kind::Answer);
}

void tick() {
    if (!g_card.p) return;
    if (Obj card = engine::resolve(g_card)) check(card);
    else g_card = {};
}

}  // namespace e33::ui::party
