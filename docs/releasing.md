# Releasing

Releases are built by GitHub Actions from a version tag. Nothing is tagged without the user's word.

## Steps

1. In `CHANGES.md`, rename `## Unreleased` to the new version and date, for example
   `## 0.2.0 (2027-01-15)`, and put a fresh, empty `## Unreleased` above it.
   Every player-facing change goes under `## Unreleased` as it's made: that section is the next
   release's notes, and what the updater shows. What changed before 0.1.0 is under
   `## Before the first release`, which stays out of the release notes.
2. If a game patch came out, make sure its build is in `src/core/game_versions.h`.
3. Commit, then tag and push the tag:

   ```powershell
   git tag v0.2.0
   git push origin main v0.2.0
   ```

`.github/workflows/release.yml` then:

1. builds with `tools/build.ps1 -Version 0.2.0` and runs the unit tests (a failure stops it);
2. takes the `## 0.2.0` section of `CHANGES.md` as the release notes (`tools/release-notes.ps1`;
   no such section stops it);
3. packages with `tools/package.ps1` into `out/`:
   - `PaintedAccess-Setup-0.2.0.exe`: the installer (`installer/paintedaccess.iss`, Inno Setup 6);
   - `PaintedAccess-0.2.0.zip`: the same files for installing by hand;
   - both put only `version.dll` next to the game's exe, and the rest in `paintedaccess`;
   - both hold the sounds, in `paintedaccess\sounds`. The build writes them from the mod's own tones
     (`tools/write_sounds.cpp`, `installer/sounds-readme.txt`), and `paintedaccess\sounds.txt` lists
     the hashes as shipped. The installer replaces a sound that still matches the list from the last
     install and keeps any other: that one is the player's. `tools/deploy.ps1` does the same;
   - `SHA256SUMS.txt`: checksums; the in-game updater refuses an installer that doesn't match;
4. publishes a GitHub release with those three files and the notes.

A tag with a suffix, such as `v0.2.0-beta.1`, makes a pre-release. The updater never offers
pre-releases, so they're for testers who install by hand.

`.github/workflows/ci.yml` builds and tests every push to `main` and every pull request (the user's
call, 2026-12-23). A push to `main` is also packaged like a release, as version `0.0.0-dev.<run number>`,
and kept with the run for 14 days, so testers can install the latest changes (CONTRIBUTING.md). That's
a dev build: it's not a release, and the updater never offers or replaces it.

## Versions

`PA_VERSION` (CMake) comes from `-Version`; it goes into `version.h` (`e33::kVersion`) and the
DLL's version resource, whose ProductName "Painted Access" the installer looks for. A local build
without `-Version` is `0.0.0-dev`, and a dev build never checks for updates, so it can't be
replaced by a release.

## Building a release locally

Needs Inno Setup 6 (`ISCC.exe`) as well as the usual build tools.

```powershell
tools\build.ps1 -Version 0.2.0
tools\package.ps1 -Version 0.2.0
```

## The ready-made maps

They're in a GitHub release of their own, tagged `maps`, so they change (or go away) without a new version of the mod, and one
map can be replaced alone. Not published without the user's word.

```powershell
tools\publish-maps.ps1            # gathers and checks them in out-maps\, and says what would be uploaded
tools\publish-maps.ps1 -Publish   # uploads what changed
```

- `maps.txt` in that release lists each: SHA-256, bytes, rules number, file name. `maps_tool list` writes it, and refuses a map the
  mod couldn't use. It's uploaded after the maps it names.
- The mod (`src/update/maps.cpp`, decisions in `src/core/map_list.cpp`) reads the list from
  `releases/download/maps/maps.txt`, compares it with `paintedaccess\maps`, and fetches what's missing or different: to a `.part` file,
  put in place once its sum is right (tried for 5 s, as a virus scanner may hold a new file; then once more after the rest, and
  at the next start, without fetching it again). One no longer listed is deleted. One made under rules this mod doesn't have is left alone
  (`map_rules_fit`), so an older mod keeps the maps it can use.
- `data\maps.txt` holds the answer: `wanted`, `asked` (the version it was given in), `when` (`before`: the game's window waits for
  them, or `playing`) and `complete` (all have come once). The installer writes it from its radio buttons, but not when the updater runs it silently. Without an answer, or after a no to an earlier version, the
  mod asks before the game's window opens, in the same hold as the update check. With `check = false` it doesn't ask, and only
  fetches until the maps have all come once. `maps_tool ask <address> <folder> <wait|cut|play|no>` presses that button in the mod's
  own window, on a desktop nobody sees; without a button named, the window opens for you.
- A map that arrives while its level is loaded is taken up if the level had none (`route::maps_changed`).
- A local build (`0.0.0-dev`) never fetches: `dev/build.ps1 -Deploy` puts in the maps made here. To try it all the same, put an address in
  `paintedaccess-maps-source.txt` in the mod's folder. Without the game: `maps_tool get <address> <folder>`.
- A new kind of map file (`kMagic`) needs a higher rules number as well, or older mods would fetch files they can't read.

## How the updater works

`src/update/` with its decisions in `src/core/update.cpp` (unit-tested):

- At startup, before speech, `update::start` hooks `CreateWindowExW` and asks
  `https://api.github.com/repos/Shadowcat42/painted-access/releases` (`update::kRepository`). The
  game's first window waits for the answer, at most 5 seconds unless the dialog is open.
- If a newer stable release is out (and not skipped), a Win32 dialog shows every newer release's
  notes. Update downloads the installer to `%TEMP%`, checks its SHA-256 against `SHA256SUMS.txt`,
  records `installing = <version>` in `data\update.txt`, starts a hidden PowerShell helper,
  and ends the game process. The helper waits for the game to exit, runs the installer elevated
  with `/VERYSILENT /DIR=<game folder> /LOG=paintedaccess-install.log`, deletes it, and starts the
  game again (through Steam when Steam started it).
- "Check for updates now" in the settings menu (`update::check_now`) only speaks its answer. It
  records `requested = <version>`, and the next start then checks and asks whatever the `check`
  setting or an earlier skip says, with longer timeouts. The request is spent when the dialog opens.
- At the next start, if the version is still older than `installing`, the mod says the update
  didn't install.
- While the repository is private, GitHub answers 404, which the log records as "no releases visible".

- On April 1st, once a year, the same window offers a made-up version 4.1 (`april_notes` in strings.h).
  Every button only leads to a message that it was a joke. A real update comes first, and with the
  check turned off there's no joke either. Dev builds show it too. To see it on another day, put `april`
  in `paintedaccess-update-source.txt`.

Testing without GitHub: put a URL in `paintedaccess-update-source.txt` in the mod's folder (plain http
is allowed for localhost only), serving a releases list in GitHub's format. Players never have
this file.
