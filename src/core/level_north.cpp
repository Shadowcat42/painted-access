// Generated from the game's DT_LevelData (Content/Gameplay/LevelData, read with tools/assetdump):
// each row's LevelAssetName and LevelCompassYawOffset. Regenerate if a game update changes the table.
#include "core/level_north.h"

#include <array>
#include <utility>

namespace e33::core {

namespace {
constexpr std::array<std::pair<std::string_view, double>, 68> kLevels{{
    {"Level_MainMenu", 0.0},  // MainMenu
    {"Level_WorldMap_Main_V2", 0.0},  // WorldMap
    {"Level_Camp_Main", -118.0},  // Camps
    {"Manor_Main_WP", -90.0},  // Manor
    {"Level_Lumiere_Main_V2", 90.0},  // Lumiere
    {"Level_SpringMeadows_Main_V2", 150.0},  // SpringMeadows
    {"Level_Goblu_Main_V5", -30.0},  // GoblusLair
    {"Level_AncientSanctuary_Main_V2", 170.0},  // AncientSanctuary
    {"Level_Main_GestralVillage_V2", -90.0},  // GestralVillage
    {"LevelMain_EsquieNest", 0.0},  // EsquieNest
    {"Level_SeaCliff_Main_V2", 80.0},  // SeaCliff
    {"Level_Main_ForgottenBattlefield_V2", -90.0},  // ForgottenBattlefield
    {"Level_MonocoStation", -60.0},  // MonocoStation
    {"Level_OldLumiere_Main", 180.0},  // OldLumiere
    {"Level_Visages_Main_V1", 180.0},  // Visages
    {"Level_Sirene_Main_V2", -170.0},  // Sirene
    {"Level_TheBarrier_Main_V1", 0.0},  // TheBarrier
    {"Level_PaintressIntro_Main", 135.0},  // Monolith_Interior_PaintressIntro
    {"Level_Monolith_Interior_Climb_Main", 130.0},  // Monolith_Interior_Climb
    {"Level_Monolith_Exterior_Peak_Main", -80.0},  // Monolith_Exterior_Peak
    {"Level_Reacher_Main_V2", -24.0},  // SideLevel_Reacher
    {"Level_YellowForest_Main", 12.0},  // SideLevel_YellowForest
    {"Level_OraneForest_Main", -60.0},  // SideLevel_OrangeForest
    {"Level_RedForest_Main", -21.0},  // SideLevel_RedForest
    {"Level_Side_FrozenHeart", -96.0},  // SidelLevel_FrozenHearts
    {"Level_Monolith_Floor_1", -7.0},  // SideLevel_AxonPath
    {"Level_DarkShores_Main_V1", -165.0},  // SideLevel_DarkShores
    {"Level_Side_TwilightSanctuary", 4.0},  // SideLevel_TwilightSanctuary
    {"Level_CleaFlyingHouse_Main", -170.0},  // SideLevel_CleasFlyingHouse
    {"CleasTower_GroundFloorEntrance", 55.0},  // SideLevel_CleasTower_Entrance
    {"Level_Side_CleasTower", 180.0},  // SideLevel_CleasTower
    {"Level_Side_CleasWorkShop_V2", -175.0},  // SideLevel_CleasWorkshop
    {"Level_Side_VersosDraft", -175.0},  // SideLevel_VersosDraft
    {"Level_Mini_SpringMeadows", -160.0},  // MiniLevel_Spring
    {"Level_Mini_YellowForestWhiteTree", -81.0},  // MiniLevel_WhiteTree
    {"Level_Mini_GestralTreeCity", 180.0},  // MiniLevel_GestralTreeCity
    {"Level_Mini_CleasAreaOrange", -43.0},  // MiniLevel_CleasOrangeArea
    {"Level_Mini_BoatGraveyard_1", 0.0},  // MiniLevel_BoatGraveyardPurple
    {"Level_Mini_BoatGraveyard_2", 180.0},  // MiniLevel_BoatGraveyardBlue
    {"Level_Mini_BladesGraveyard", -73.0},  // MiniLevel_BladesGraveyard
    {"SmallLevel_SM_Zone_01", 42.0},  // SmallLevel_SpringMeadows
    {"Level_Monolith_Interior_Beach_Main", -90.0},  // SmallLevel_WhiteSands
    {"Level_Cave_AbbestAlpha", -155.0},  // SmallLevel_CaveAbbest
    {"SmallLevel_AS_Zone_01", -150.0},  // SmallLevel_RedWoods
    {"SmallLevel_GL_Zone_01", -24.0},  // SmallLevel_GoblusLair_02
    {"ConceptLevel_SeaCliff_V1", 80.0},  // SmallLevel_StonewaveCliffsCave
    {"Level_Bonus_ChosenPath", 0.0},  // SmallLevel_ChosenPath
    {"SmallLevel_FA_Zone_01", -21.0},  // SmallLevel_FloatingIsland
    {"SmallLevel_FB_Zone_01", 0.0},  // SmallLevel_StoneQuarry
    {"SmallLevel_Sirene_MusicHear", 0.0},  // SmallLevel_Sirene
    {"SmallLevel_MF_Zone_01", -28.0},  // SmallLevel_Visages
    {"SmallLevel_RZ_Zone_01", -128.0},  // SmallLevel_Reacher
    {"SmallLevel_YF_Zone_01", -74.0},  // SmallLevel_GestralHiddenArena
    {"SmallLevel_Mix_GL_AS_Zone_01", -22.0},  // SmallLevel_FlyingCasinoEntrance
    {"SmallLevel_SimonArea", 0.0},  // SmallLevel_SimonArea
    {"SmallLevel_Cemetery_Blockout", 0.0},  // SmallLevel_Cemetery
    {"SmallLevel_CrulerBrulerWeaponry_Blockout", 8.0},  // SmallLevel_CoastalCave
    {"Level_Main_ChromaZoneEntrance", 0.0},  // SmallLevel_ChromaZoneEntry
    {"SmallLevel_Cavern_CrushingWalls", 0.0},  // SmallLevel_CavernCrusher
    {"SmallLevel_DoorMaze_Blockout", -41.0},  // SmallLevel_DoorMaze
    {"SmallLevel_FA_DarkGestralArena", 10.0},  // SmallLevel_DarkGestralArena
    {"SmallLevel_SacredRiver", 5.0},  // SmallLevel_SacredRiver
    {"Level_GestralBeach_Day", -146.0},  // SmallLevel_GestralBeach
    {"Level_Cave_InvisibleCave", 14.0},  // SmallLevel_SinisterCave
    {"Level_Monolith_Interior_PaintressGrandFinale_Main", -111.0},  // SmallLevel_TheCanvas
    {"SmallLevel_Carrousel", 35.0},  // SmallLevel_TheCarrousel
    {"Level_Small_EsquieRealCousin", 35.0},  // SmallLevel_EsquieRealCousin
    {"Map_BattleTesting", 45.0},  // Map_BattleTesting
}};
}  // namespace

std::optional<double> level_north_yaw(std::string_view level_asset_name) {
    for (const auto& [name, yaw] : kLevels) {
        if (name == level_asset_name) return yaw;
    }
    return std::nullopt;
}

}  // namespace e33::core
