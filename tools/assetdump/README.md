# assetdump

Reads the game's packed assets and writes them as JSON, Blueprint bytecode included, so questions
like "when does the action banner hide?" are answered from the game's own logic instead of in-game
tests. Not shipped with the mod.

- The game's packs (`Sandfall/Content/Paks`, IoStore) are not encrypted: no key is needed.
- Property layouts come from the Dumper-7 mappings in `sdk/<build>/Mappings/*.usmap`.
- The packs are Oodle-compressed. Oodle is Epic's licensed library; the game links it statically,
  so the tool needs `oo2core_9_win64.dll` placed in this folder (gitignored, not redistributed).
- Library: CUE4Parse 1.2.2 from NuGet (the last release for .NET 8; later ones need .NET 10).
  It reads usmap up to version 3 and Dumper-7 writes version 4, so convert once per SDK dump:
  `python tools/assetdump/usmap_v3.py sdk/<build>/Mappings/<name>.usmap sdk/<build>/Mappings/v3.usmap.cue4parse`
- Oodle came from WorkingRobot/OodleUE (release 2026-06-04-1357, msvc-x64-release.zip,
  `bin/oodle-data-shared.dll` renamed). Warframe's CDN, CUE4Parse's default source, no longer has it.

```powershell
dotnet run -c Release --project tools/assetdump -- list WBP_HUD_Battle
dotnet run -c Release --project tools/assetdump -- dump assets WBP_HUD_BattleActionTooltip
```

Output goes where you point it; `assets/` at the repo root is gitignored. Filters match anywhere
in the path (no leading slash; paths start with `Sandfall/Content/`).

Other packed files (config `.ini` files and the like) come out as they are:

```powershell
dotnet run -c Release --project tools/assetdump -- raw assets Config/DefaultEngine.ini
```

`rawin <out dir> <list file>` does the same for the exact paths named in a file, one a line (a level's
`_Generated_` files).

To find which assets use a name (a widget class, a function, a property), search every asset's
bytes; it takes a few minutes and lists the matching paths:

```powershell
dotnet run -c Release --project tools/assetdump -- grep WBP_Subtitle [path filter...]
# the ground's heights in a box, for the maps listed in a file; with "holes", only the squares cut out of it
dotnet run -c Release --project tools/assetdump -- land maps.txt x0 x1 y0 y1 [holes]
dotnet run -c Release --project tools/assetdump -- solid <out dir> <map path>   # everything solid in a level (Solid.cs); ropes, grapples and the like in points.tsv; "-" and @list: only check many
```

Then read a Blueprint's functions as pseudo-code:

```powershell
python tools/assetdump/kismet.py assets/Sandfall/Content/UI/Widgets/HUD_Battle/WBP_HUD_BattleScreen.json [function filter]
```

Widget animations (what shows and hides what) are in the same JSON: `WidgetAnimation` lists the
widgets each animation binds, and each `MovieScene...Track` names the property it changes.
