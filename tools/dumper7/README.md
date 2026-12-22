# Generating the SDK with Dumper-7

Needed once for each game build. The output goes to `sdk/<version>-<game>/`, which is gitignored.

1. Build Dumper-7 from https://github.com/Encryqed/Dumper-7 with
   `msbuild Dumper-7.sln /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143`.
   Its CMake file asks for C++20 but the code needs C++23, so use the solution, not CMake. Ignore
   the error about the missing SDKTest project. Pinned commit: `f5292d3d44c939fccbac04ae2de0acfed6c01d68`.
   A built copy is kept at `build/dumper7/Dumper-7.dll` (gitignored).
2. Run `tools\dumper7\run-dump.ps1 -DumperDll <path to Dumper-7.dll>` with the game closed. It
   copies `Dumper-7.dll` into the mod's `paintedaccess` folder and `Dumper-7.ini` into the game's folders.
3. Launch the game and wait at the main menu. Dumper-7 starts 60 seconds after the mod speaks,
   opens a console window, writes the SDK, then unloads itself. Its log is `logs/dumper7.log`.
4. Close the game and run `tools\dumper7\run-dump.ps1 -Cleanup`, so later launches don't dump again.
