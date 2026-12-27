// The Pictos list (WBP_PictosList: PictosTileView, two columns) and the Lumina list (WBP_GM_LuminasList:
// LuminasTileView, three): up and down keep to a column and stop at its ends, and the Pictos list keeps the
// player's place.
//
// - Stopping: the lists' own rule for moving past the top or bottom is a script that wraps round. The mod sets
//   the rule Stop instead, as the skills list (WBP_GM_SkillsList) has it for up. (The user's call, 2026-12-25:
//   wrapping landed in another column whenever the last row was short.)
// - A short last row: down from a column it doesn't reach is the engine's own move to the last item, with no
//   script. The mod goes back once focus has landed, saying nothing. Not at once: the list is still carrying
//   out its move when it reports the focus, and clears any request made then (2026-12-25).
// - From an equipped slot, left calls the page's DoCustomNavigationPictoSlots, which goes to a fixed item for
//   each slot (the second, about the middle, the last one drawn). It ends in NavigateToIndex, which the list
//   only carries out on its next layout, so the mod's call straight after replaces it before focus moves.
//
// LastNavigatedIndex isn't used for the Pictos list: its tiles report focus a frame late, and report leaving
// as item -1. A tile's own PictoViewItem says which it is.
// The column counts are the ones the game's own scripts are written for.
#include <algorithm>
#include <chrono>
#include <format>
#include <optional>
#include <utility>

#include "core/tile_grid.h"
#include "log.h"
#include "ui/modules.h"
#include "ui/widgets.h"

namespace e33::ui::tile_lists {

namespace {

using Clock = std::chrono::steady_clock;

struct List {
    const char* cls;
    const char* view;
    const char* entry;
    core::TileGrid grid;
    engine::Ref widget;
    int columns;

    List(const char* c, const char* v, const char* e, int n) : cls(c), view(v), entry(e), grid(n), columns(n) {}
};
List g_lists[] = {{"WBP_PictosList_C", "PictosTileView", "WBP_Panel_PictosElement_C", 2},
                  {"WBP_GM_LuminasList_C", "LuminasTileView", "WBP_GM_LuminaElementShort_C", 3}};

// Focus being moved back off the last item: neither that nor the return is announced, unless focus stays
// there. Known by index, since the list may hand the same tile widget to another item as it scrolls.
struct Moving {
    engine::Ref button, view;
    int from, to;
    Clock::time_point next, until;
    bool arrived = false;
};
std::optional<Moving> g_moving;

int index_of(Obj entry, Obj widget, Obj view) {
    if (!engine::is_a(entry, "WBP_Panel_PictosElement_C")) return engine::int_prop(widget, "LastNavigatedIndex").value_or(-1);
    Obj item = engine::obj_prop(entry, "PictoViewItem");
    const auto items = engine::obj_array_prop(view, "ListItems");
    const auto at = std::find(items.begin(), items.end(), item);
    return item && at != items.end() ? static_cast<int>(at - items.begin()) : -1;
}

int count_of(Obj view) {
    engine::Call c(view, "GetNumItems");
    return c && c.invoke() ? static_cast<int>(c.number().value_or(0)) : 0;
}

bool go_to(Obj view, int index) {
    engine::Call c(view, "NavigateToIndex");
    return c && c.number_arg("Index", index).invoke();
}

void track(List& l, Obj widget, Obj view) {
    if (engine::ref(widget) == l.widget) return;
    l.widget = engine::ref(widget);
    l.grid = core::TileGrid(l.columns);
    for (int direction : {2, 3}) {  // EUINavigation: up, down
        engine::Call c(view, "SetNavigationRuleBase");
        const bool ok = c && c.number_arg("Direction", direction).number_arg("Rule", 3).invoke();  // EUINavigationRule::Stop
        log::write("lists", std::format("{}: {} stops at the end{}", l.cls, direction == 2 ? "up" : "down", ok ? "" : ": failed"));
    }
}

}  // namespace

bool on_focus(Obj button, Obj owner) {
    const auto moving = std::exchange(g_moving, std::nullopt);
    if (!owner) return false;
    for (List& l : g_lists) {
        if (!engine::is_a(owner, l.entry)) continue;
        Obj widget = ancestor_of_class(owner, l.cls, 32);
        Obj view = engine::obj_prop(widget, l.view);
        if (!view) return false;
        track(l, widget, view);
        const int now = index_of(owner, widget, view);
        const auto t = Clock::now();
        if (moving && moving->view == engine::ref(view) && (now == moving->from || now == moving->to) && t < moving->until) {
            g_moving = moving;  // the same focus reported again, or back where it was
            g_moving->arrived = now == moving->to;
            return true;
        }
        const auto to = l.grid.on_focus(now, count_of(view));
        if (now < 0) log::warn("lists: {}: which item has focus isn't known", l.cls);
        if (!to) return false;
        log::write("lists", std::format("{}: down from {} gave {}, going back", l.cls, *to, now));
        using std::chrono::milliseconds;
        g_moving = Moving{engine::ref(button), engine::ref(view), now, *to, t + milliseconds(10), t + milliseconds(300)};
        return true;
    }
    return false;
}

void frame() {
    if (!g_moving || g_moving->arrived || Clock::now() < g_moving->next || Clock::now() >= g_moving->until) return;
    g_moving->next = Clock::now() + std::chrono::milliseconds(40);
    if (Obj view = engine::resolve(g_moving->view)) go_to(view, g_moving->to);
}

Obj stuck() {
    if (!g_moving || Clock::now() < g_moving->until) return {};
    Obj button = g_moving->arrived ? Obj{} : engine::resolve(g_moving->button);
    g_moving.reset();
    if (button) log::warn("lists: focus didn't move on");
    return button;
}

void on_leave_slots(Obj page) {
    if (!engine::is_a(page, "WBP_Panel_Pictos_C") || engine::event_byte("Navigation").value_or(1) != 0) return;
    Obj widget = engine::obj_prop(page, "PictosList");
    // While a slot is being chosen for a picto the list is off, and the script stays where it is.
    if (!widget || !engine::bool_prop(widget, "bIsActive").value_or(false)) return;
    Obj view = engine::obj_prop(widget, "PictosTileView");
    if (!view) return;
    track(g_lists[0], widget, view);
    const int index = std::max(0, g_lists[0].grid.index());  // the first, before any
    if (index >= count_of(view)) return;
    log::write("lists", std::format("back to picto {}{}", index, go_to(view, index) ? "" : " failed"));
}

}  // namespace e33::ui::tile_lists
