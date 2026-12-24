#include <doctest/doctest.h>

#include <ostream>
#include <set>
#include <string>
#include <string_view>

#include "core/weapon_looks.h"

using e33::core::weapon_look;

// Every picture the game's table (DT_WeaponIcons) gives a weapon.
constexpr const char* kPictures[] = {
    "T_UI_Lune_Weapon_Angerim",
    "T_UI_Lune_Weapon_Benesim",
    "T_UI_Lune_Weapon_Betelim",
    "T_UI_Lune_Weapon_Boucharim",
    "T_UI_Lune_Weapon_Braselim",
    "T_UI_Lune_Weapon_Candy",
    "T_UI_Lune_Weapon_Chic",
    "T_UI_Lune_Weapon_Coralim",
    "T_UI_Lune_Weapon_Default",
    "T_UI_Lune_Weapon_Deminerim",
    "T_UI_Lune_Weapon_Elerim",
    "T_UI_Lune_Weapon_Lighterim",
    "T_UI_Lune_Weapon_Painerim",
    "T_UI_Lune_Weapon_Potierim",
    "T_UI_Lune_Weapon_Reacherim",
    "T_UI_Lune_Weapon_Reacherim_2",
    "T_UI_Lune_Weapon_Redalim",
    "T_UI_Lune_Weapon_Saperim",
    "T_UI_Lune_Weapon_Scaverim",
    "T_UI_Lune_Weapon_Simonim",
    "T_UI_Lune_Weapon_Sirenim_1",
    "T_UI_Lune_Weapon_Sirenim_2",
    "T_UI_Lune_Weapon_Snowim",
    "T_UI_Lune_Weapon_Trebuchim",
    "T_UI_Lune_Weapon_Troubadim",
    "T_UI_Maelle_Weapon_BarrierBreaker",
    "T_UI_Maelle_Weapon_Battlum",
    "T_UI_Maelle_Weapon_Brulerum",
    "T_UI_Maelle_Weapon_Candy",
    "T_UI_Maelle_Weapon_Chainebum",
    "T_UI_Maelle_Weapon_Chalisum",
    "T_UI_Maelle_Weapon_Chic",
    "T_UI_Maelle_Weapon_Clierum",
    "T_UI_Maelle_Weapon_Coldum",
    "T_UI_Maelle_Weapon_Default",
    "T_UI_Maelle_Weapon_Duenum",
    "T_UI_Maelle_Weapon_Facesum",
    "T_UI_Maelle_Weapon_Glaisum",
    "T_UI_Maelle_Weapon_Jarum",
    "T_UI_Maelle_Weapon_Medalum",
    "T_UI_Maelle_Weapon_Melarum",
    "T_UI_Maelle_Weapon_Reachum_1",
    "T_UI_Maelle_Weapon_Reachum_2",
    "T_UI_Maelle_Weapon_Seashellum",
    "T_UI_Maelle_Weapon_Sekarum",
    "T_UI_Maelle_Weapon_Sirenum_1",
    "T_UI_Maelle_Weapon_Sirenum_2",
    "T_UI_Maelle_Weapon_Stallum",
    "T_UI_Maelle_Weapon_Veremum",
    "T_UI_Maelle_Weapon_Volesterum",
    "T_UI_Monoco_Weapon_Baguette",
    "T_UI_Monoco_Weapon_Brumaro",
    "T_UI_Monoco_Weapon_Candy",
    "T_UI_Monoco_Weapon_Chapero",
    "T_UI_Monoco_Weapon_Chic",
    "T_UI_Monoco_Weapon_Chromaro",
    "T_UI_Monoco_Weapon_Default",
    "T_UI_Monoco_Weapon_Grandaro",
    "T_UI_Monoco_Weapon_Joyaro",
    "T_UI_Monoco_Weapon_Reacharo_2",
    "T_UI_Monoco_Weapon_Reachearo_1",
    "T_UI_Monoco_Weapon_Sidaro",
    "T_UI_Monoco_Weapon_Sirenaro_1",
    "T_UI_Monoco_Weapon_Sirenaro_2",
    "T_UI_Sciel_Weapon_Algueron",
    "T_UI_Sciel_Weapon_Blizzon",
    "T_UI_Sciel_Weapon_Bourgelon",
    "T_UI_Sciel_Weapon_Candy",
    "T_UI_Sciel_Weapon_Charnon",
    "T_UI_Sciel_Weapon_Chation",
    "T_UI_Sciel_Weapon_Chic",
    "T_UI_Sciel_Weapon_Corderon",
    "T_UI_Sciel_Weapon_Debug",
    "T_UI_Sciel_Weapon_Default",
    "T_UI_Sciel_Weapon_Direton",
    "T_UI_Sciel_Weapon_Duollison",
    "T_UI_Sciel_Weapon_Garganon",
    "T_UI_Sciel_Weapon_Gobluson",
    "T_UI_Sciel_Weapon_Hevasson",
    "T_UI_Sciel_Weapon_Lusteson",
    "T_UI_Sciel_Weapon_Minason",
    "T_UI_Sciel_Weapon_Moissoson",
    "T_UI_Sciel_Weapon_Ramasson",
    "T_UI_Sciel_Weapon_Rangeson",
    "T_UI_Sciel_Weapon_Reacheanon_2",
    "T_UI_Sciel_Weapon_Reacheron_1",
    "T_UI_Sciel_Weapon_Sadon",
    "T_UI_Sciel_Weapon_Sirenon_1",
    "T_UI_Sciel_Weapon_Sirenon_2",
    "T_UI_Verso_Weapon_Abyseram",
    "T_UI_Verso_Weapon_Blodam",
    "T_UI_Verso_Weapon_Candy",
    "T_UI_Verso_Weapon_Chevalam",
    "T_UI_Verso_Weapon_Chic",
    "T_UI_Verso_Weapon_Confuso",
    "T_UI_Verso_Weapon_Contorson",
    "T_UI_Verso_Weapon_Corpeso",
    "T_UI_Verso_Weapon_Crueleram",
    "T_UI_Verso_Weapon_Cultam",
    "T_UI_Verso_Weapon_Danseso",
    "T_UI_Verso_Weapon_Default",
    "T_UI_Verso_Weapon_Delaram",
    "T_UI_Verso_Weapon_Demonam",
    "T_UI_Verso_Weapon_Dualim",
    "T_UI_Verso_Weapon_Gaulteram",
    "T_UI_Verso_Weapon_Gesam",
    "T_UI_Verso_Weapon_Glaceso",
    "T_UI_Verso_Weapon_Lanceram",
    "T_UI_Verso_Weapon_Nosaram",
    "T_UI_Verso_Weapon_Reacheaso",
    "T_UI_Verso_Weapon_Reacheaso_1",
    "T_UI_Verso_Weapon_Sakaram",
    "T_UI_Verso_Weapon_Seeram",
    "T_UI_Verso_Weapon_Simoso",
    "T_UI_Verso_Weapon_Sireso_1",
    "T_UI_Verso_Weapon_Sireso_2",
};

TEST_CASE("every weapon picture in the game has its own description") {
    std::set<std::string> seen;
    for (const char* p : kPictures) {
        CAPTURE(p);
        const std::string look(weapon_look(p));
        CHECK(look.size() > 5);
        CHECK(look.back() == '.');
        CHECK(seen.insert(look).second);  // two alike would mean a copying mistake
    }
}

TEST_CASE("texture names match in any case, and only whole") {
    CHECK(weapon_look("t_ui_maelle_weapon_reachum_2") == weapon_look("T_UI_Maelle_Weapon_Reachum_2"));
    CHECK(weapon_look("T_UI_Maelle_Weapon_Reachum_2").find("screwdriver") != std::string_view::npos);
    CHECK(weapon_look("T_UI_Maelle_Weapon_Reachum").empty());
    CHECK(weapon_look("Maelle_Weapon_Reachum_2").empty());
    CHECK(weapon_look("").empty());
}
