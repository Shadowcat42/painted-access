# Generated SDKs

One folder per game build, named after that build's `sdk_dir` in `src/core/game_versions.h`. The
folders are gitignored (each is about 125 MB). Regenerate one with `tools/dumper7/` (see its README).

| Folder | Game build | Generated | Dumper-7 commit | Key offsets (from `CppSDK/SDK/Basic.hpp`) |
|---|---|---|---|---|
| `2025-12-01/` | exe 0xC2CCDB0B / 0x9F02000, UE 5.4.4-61339 | 2026-12-07, 21 s, clean run | f5292d3 | GObjects 0x093574F0, AppendString 0x011A3640, ProcessEvent 0x013930D0 (vtable index 0x4D), GWorld 0x094D7598 |
| `steam-23765773/` | Steam build 23765773, exe 0xB68FE72C / 0x9F0D000, UE 5.4.4-68322 | 2026-12-16, 34 s, clean run | f5292d3 | GObjects 0x09361B70, AppendString 0x011A38A0, ProcessEvent 0x01393330 (vtable index 0x4D), GWorld 0x094E1C28. CoreUObject layouts identical to 2025-12-01 |

The first attempt crashed because Dumper-7 started while the main menu was still loading. The
loader now waits 60 seconds after the game window appears before loading Dumper-7.
