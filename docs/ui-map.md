# UI map: how the game's menus are built

Sources: UE4SS header dump (game build 2025-12-01) and the E33Explore test run of 2026-12-07.
The raw dump is in `sdk\2025-12-01\ue4ss\CXXHeaderDump\` (gitignored).

## Focus: two layers, and Slate focus works

- **Slate/UMG keyboard focus does follow menu navigation.** On every move, `UWidget::HasAnyUserFocus()`
  was true on the focused button, whether on the title screen, the settings rows or the settings
  category tabs. The simplest tracker therefore polls for the focused widget, or hooks
  `UCommonButtonBase` focus.
- Most buttons are **CommonUI**. `WBP_BaseButton_C : UCommonButtonBase` exposes
  `BP_OnFocusReceived`, `BP_OnFocusLost`, `BP_OnHovered`, `BP_OnUnhovered` and `BP_OnSelected`,
  plus the delegates `OnButtonBaseFocused(Button)` and `OnButtonBaseUnfocused(Button)`.
- The game also has its own navigation graph, `BP_UINavigationComponent_C`, owned by the player
  controller (e.g. `BP_jRPG_Controller_MainMenu_C`). Its key functions:
  - `FocusNavigableElement(TScriptInterface<BPI_UINavigationElement>)`
  - `UnfocusNavigableElement(...)`
  - `ActivateNavigationElement(...)`
  - `GetActiveNode(FFUINavigationNode&)`

  Elements implement `BPI_UINavigationElement`: `OnUINavigationFocus`, `OnUINavigationFocusLost`,
  `OnUIAction` and `GetTiedObject`. `FFUINavigationNode` holds `NodeID`, `Element`, `ParentNodeID`,
  the Left/Up/Right/Bottom target IDs, `Outer` and `NavigationLayer`, so position and neighbours
  can be read from it.
  - Not yet confirmed which screens drive focus through this graph rather than plain Slate focus.
    The hook attempt in E33Explore did not install, cause unknown.

## Screens seen

| Widget class | What it is |
|---|---|
| `WBP_SplashScreen_Epilepsy_C`, `WBP_SplashScreens_Logos_C`, `WBP_SplashScreen_SaveWarning_C` | startup splashes |
| `WBP_MM_MainMenu_C` | main-menu container (holds `TitleScreen`, `SettingsScreen`, `LoadScreen`) |
| `WBP_MM_TitleScreen_C` | title menu: `ContinueButton`, `NewGameButton`, `SettingsButton`, `QuitButton` (all `WBP_BaseButton_C`), with labels in `ContinueText`, `NewGameText`, `SettingsText` and `QuitText` (`WBP_HeadingText_C`), plus `PressAnyButtonText` |
| `WBP_MM_LoadScreen_C`, `WBP_MM_SaveSlot_C` | load game |
| Settings: `WBP_Settings_GeneralOptions_C` (a `WBP_Settings_GenericPage_C`) | one settings page per category |
| `WBP_Top_MenuHorizontal_C` / `WBP_Button_TopMenu_Horizontal_C` | the category tab bar (e.g. "Accessibility") |
| `WBP_LoadingScreen_C`, `WBP_LoadingScreen_Expedition33_C`, `WBP_Subtitles_C` | loading screens, subtitles |

## Settings rows

`WBP_Settings_OptionEntry_C` (a `UCommonUserWidget`), one per row:
- `BaseButton` (`WBP_BaseButton_C`) is what receives focus.
- `OptionName` (FText) is the label, e.g. "Subtitles".
- `OptionDescription` / `OptionDescriptionLocked` (FText) is the tooltip. `GetOptionDescription` picks between them
  (`GetIsLocked`), and the page puts it in its one `WBP_Settings_OptionTooltip` on focus. Said after the row
  (focus.cpp), and a review section. A few lists set it again as things change (camera, frame generation), so it's asked for each time.
- `ForceLocked` (bool) marks a locked row; `GetIsLocked` also covers rows locked by where the menu was opened (`LockedContext`).
- `NamedSlot_WidgetSelector` holds the value widget, one of:
  - `WBP_NamedValueSelector_C` (a `UCommonButtonBase`): `AvailableNames` (TArray<FText>),
    `SelectedEntryIndex`, `GetSelectedName(FText&)`, `SelectNextValue`/`SelectPreviousValue`.
    Gives "English, 1 of 19".
  - `WBP_NamedBoolSelector_C`: a NamedValueSelector with `GetSelectedValue(bool&)`, showing "Enable"/"Disable".
  - `WBP_NamedIntegerSelector_C`: a NamedValueSelector.
  - `WBP_SliderSelector_C`: `CurrentValue`, `MinimumValue`, `MaximumValue` (double),
    `TextPrefix`/`TextSuffix`, `TextBlock_ValueName`. Watch `OnValueChanged(double, Widget)`.

## Text extraction lessons

- A naive subtree walk repeats values. A NamedValueSelector holds text for its options, and
  `IsVisible()` is true for several copies (retainer and wrapping-text layers). Read the typed
  fields above instead of walking.
- Heading text (`WBP_HeadingText_C`) draws the first letter as a separate text block, so it reads
  "S | ettings". Use the button's own label FText, or join the parts with no separator.
- `WBP_WrappingText_C` wraps a text block. Read its text property, not its children.

## Seen with the mod's ProcessEvent hook (2026-12-07)

- `BP_OnFocusReceived` fires through ProcessEvent for every focus move on title buttons and
  settings rows, with keyboard and controller. It's the mod's main signal.
- `BP_OnHovered` fires for whatever the mouse pointer rests on, including selectors and other
  rows, so it's ignored (it doubled every line and sometimes moved focus).
- Changing a value with left/right briefly focuses the selector's hidden arrow buttons
  (`WBP_CommonVirtualButton_Left/Right`, owner `WBP_NamedValueSelector_C` subclasses), then
  focus returns to the row's `BaseButton`.
- Switching settings tabs never focuses the tab buttons: focus goes straight to the first row
  of the new page. The category name is `SettingsCategoryName` on the `WBP_Settings_GenericPage_C`
  found up the row's outer chain.
- Settings rows sit in per-category lists (`WBP_Settings_GeneralOptionsList_C`, ...Gameplay...,
  ...Graphics..., ...Input..., ...Accessibility..., ...Sound...). Input has an `EditBindingsButton`.
- Without a save, Continue is hidden, so the title screen has 3 buttons.
- The main menu (`WBP_MM_MainMenu_C`) opens on `PressAnyButtonText` alone. Any key runs the title screen's
  `TransitionFromStart`, which hides it, shows `ButtonsBox` and activates the title screen. So no button
  having focus before then is normal, not a focus fault (what the focus rescue was first written for).
- After launch the game ignores keyboard and controller until the window is clicked; the launcher
  starts it in the background. The loader now brings the `UnrealWindow` to the front.

## Coverage (first pass, from the SDK; each line needs a play-test)

How each part of the game is read, and where the code is. "Generic" means the focus reader
(`src/ui/focus.cpp`): any CommonUI button that takes focus is read by its own text, or by a
sibling field named after it (`ContinueButton` -> `ContinueText` / `ContinueTextBlock`).

| Area | Classes | How it's read | Status |
|---|---|---|---|
| "Press Any Button" | `WBP_MM_MainMenu_C` | `screens.cpp`, as the main menu activates | read in play 2026-12-29 |
| Title screen | `WBP_MM_TitleScreen_C` | generic focus + focus rescue at startup | works; rescue untested |
| Settings | `WBP_Settings_*` | settings rows, value watch, tab name | works |
| Rebinding | `WBP_Settings_InputOptions_C`, `WBP_Settings_GamepadInputOptions_C`, `WBP_Settings_MappingOptionEntry_C` | keybinds.cpp: rows by their `OnAddedToFocusPath` (the key box is no CommonUI button), waiting for a key, what it was set to, what lost its key; buffers with every binding | built from the scripts; rows read in play 2026-12-29, changing one untested |
| Dialogs | `WBP_ModalPopup_C` | title, message, button labels on activation | untested |
| Load game | `WBP_MM_LoadScreen_C`, `WBP_MM_SaveSlot_C` | heading on activation; slots via generic focus | untested |
| Pause menu | `WBP_PauseMenu_C` | generic focus (labels are `...WrappingText` siblings, may need a reader) | untested |
| Game menu | `WBP_GameMenu_v3_C`, `WBP_GM_*`, `WBP_Panel_*`, lists | generic focus | untested; likely needs readers for skills, Pictos, Luminas, stats |
| Party, on the game menu's first page | `WBP_GM_TeamOverview3D_Page_C`, `WBP_TeamCard_CharacterStatus_C`; `WBP_CharacterSelectorEntry_C` in the character menu | party.cpp: the card with its party badge (`PartyIndicatorOverlay`), added or removed from the badge, a refusal from the button's press event; buffer. The character menu says "not in party" from `PartyIndicator` (screens.cpp) | built from the scripts and a play log; untested in play |
| Pictos and skills pages | `WBP_Panel_Pictos_C`, `WBP_GM_SkillsPanel_C` | loadout.cpp: the panel focus moves into, each step of equipping (`SelectedSlot`, `SelectedPictoViewItem` / `SelectedSkillData`), equipped or cancelled, unequipped | built from the scripts and a play log; untested in play |
| Pictos and Lumina lists | `WBP_PictosList_C` (two columns), `WBP_GM_LuminasList_C` (three) | tile_lists.cpp: up and down stop at the ends of the column (navigation rule Stop, set by the mod in place of the game's wrapping), a last row that doesn't reach the column is left alone, and left from a slot returns to the picto last on | built from the scripts and play logs; untested in play |
| New weapon, picto and Lumina pop-ups | `WBP_Loot_Weapon_C`, `WBP_Loot_Picto_C`, `WBP_Loot_PassiveEffect_C` | screens.cpp: the card, and for a weapon whose portrait it shows. The victory screen's entry (`WBP_BattleLoot_Weapon_C`) has no portrait, so it doesn't say | untested in play |
| Expedition flag | `WBP_SavePointMenu_C`, `WBP_HUD_TeamStatus_C`, `WBP_GM_ConsumablesOverview_C`, `WBP_SpawnPointListWidget_C`, `WBP_ChallengesListWidget_C` | title and place before the first focus line; health, elixirs, tints and place as buffers; changes after resting or healing; star as "new" (rest_point.cpp, focus.cpp) | buttons read in play; the rest untested |
| Expedition Status (Triangle or Q while exploring; the mod keeps it up 10 s, not 4, or until the button is tapped) | `WBP_HUD_TeamStatus_C`, `WBP_OverlayQuestObjective_C` in `WBP_Exploration_HUD_C` | rest_point.cpp: health, elixirs, the heal prompt while usable, area, objective; changes after healing. Its button hints and compass are left out (the user's choice, 2026-12-30) | built from the scripts; untested in play |
| Merchant | `WBP_Merchant_Panel_C`, `WBP_Merchant_Item_Row_C`, `WBP_ItemDetailsPanel_C`, `WBP_CharacterSelectorPanel_C` | merchant.cpp: Chroma on opening, rows, the focused item's card, what buying changed; buffers | built from the scripts; untested in play |
| Curator | `WBP_Panel_Blacksmith_C` (`WBP_Panel_Weapon_C`, `WBP_BS_WeaponUpgrade_C`), `WBP_Panel_Blacksmith_Consumables_C`, `WBP_ResourceQuantity_C` | curator.cpp: materials with the weapon's card, what an upgrade changes, resource cards; buffers | built from the scripts and a play log; untested in play |
| Button prompts, any screen | `WBP_TextualInputActionBinding_C`, `WBP_CommonBoundActionButton_C`, `WBP_InputActionBinding_C` | prompts.cpp: the screen_buttons command, and the last buffer on menu pages | built from the scripts; untested in play |
| Dialogue | `WBP_DialogueContainer_C` | speaker + line, watched for changes; choices `WBP_Dialogue_ChoiceOption_C` via generic focus | untested |
| Tutorials | `WBP_TutorialCard_C` (activated), `WBP_TutorialHint_C` (never activated: read from its `OnAppearAnimationFinished`, each time one shows) | title + description; the hint's text, watched | cards read in play; hints untested |
| Notifications | `WBP_FullScreenNotification_Generic_C`, `WBP_HUD_LevelNameAnnounce_C` | header + description; area name (queued) | untested |
| World prompts | `WBP_ExplorationPrompt_C` | prompt text, queued, with what it's for from `BP_InteractionSystem.ActiveInteraction` ([verbosity] prompt_targets) | text read in play; the name too, 2026-12-29 |
| Switching character while exploring | game instance `CurrentCharacterWorldEnum`, after `InpActEvt_CharacterSwitchAction` | the new character's name, unless [verbosity] character_switch is off (`src/ui/switching.cpp`); a cutscene's own change isn't said | works in play 2026-12-31 |
| Battle turns | `AC_jRPG_BattleManager_C` | polled: `CurrentCharacter`+`TurnCount`, name/HP/AP from `AC_jRPG_CharacterStats` | untested |
| Battle targets | same | polled `CurrentHoveredCharacter`: name, HP, position | untested; may be mouse-only |
| Battle HP | same | HP per character, spoken once steady for 0.5 s | untested |
| Battle start/end | same; `WBP_HUD_GM_EndBattle_Panel_C` | enemy names at start; end panel's whole text | untested |
| Action wheel | `WBP_BattleWheel_C` buttons | logged every player turn, spoken once per session | untested |
| Skills / items wheels | `WBP_HUD_SkillWheel_C`, `WBP_HUD_SkillList_Active_C` | not read yet | todo |
| Attack timing, defense, QTE, free aim | `WBP_JRPG_Countered_C` / `WBP_JRPG_Missed_C` Construct, stats `IsCurrentAttack*` flags, `CanDoJumpCounterAttack`, `WBP_HUD_QTE_C.OnAppearAnimationFinished`, QTE `IsActive` + corner colour + `Anim_Perfect`, manager `CurrentHoveredCharacterFreeAim`, `BP_FreeAim`, enemy `FreeAimTargetParts` / `ExternalFreeAimTargetActors` | combat_cues.cpp; see docs/combat-reader.md | first pass, untested in game |
| Battle tooltips | `WBP_Tooltip_BattleScreen_C` | name + description, queued | untested |
| Game over | `WBP_jRPG_GameOverScreen_C` | fail text | untested |

Every activation of an unknown screen logs a sample of its text (`[screen] activated ... text`),
and the first call of every Blueprint function through ProcessEvent is logged (`[pe] first call`),
so one play session maps what each screen does.
