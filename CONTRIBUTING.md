# Contributing

Bug reports, ideas and code are all welcome. If you play with a screen reader, telling us what was
confusing or missing is as useful as code.

**Spoilers:** the source, `docs/` and the older entries in `CHANGES.md` name characters, places and
enemies from the whole game.

## Reporting a problem

Open an issue with the "Report a problem" form and attach `paintedaccess.log`. Please keep story
spoilers out of the title.

## Before you write code

For anything bigger than a small fix, open an issue first, so we can agree on how it should work.
[AGENTS.md](AGENTS.md) has the project's rules, for people and AI tools alike. The ones that matter
most:

- **Say what a sighted player can see, and no more.** Hidden numbers and spoilers stay hidden. Help
  beyond that is an assist, off by default.
- **Be brief.** No filler words, and nothing repeated that was just said.
- The mod's own wording is all in `src/core/strings.h`.
- Logic that doesn't need the game goes in `src/core`, with a test in `tests/`.
- Check how the game does something before relying on it, and say what you couldn't test.

Much of this mod was written with the help of AI tools. You may use them too, as long as you
understand and have tested what you send.

## Building

You need Windows, Visual Studio 2022 (17.13 or later) or its Build Tools with the C++ x64 tools,
CMake and Ninja. The libraries are in the repo, and you don't need the game to build.

```powershell
tools\build.ps1
```

This builds the mod and runs the unit tests. To try it, close the game and copy it into the game
folder:

```powershell
tools\deploy.ps1
```

It finds the Steam install by itself; for another place, set `E33_GAME_DIR` to the game's folder. A
build of your own never updates itself.

## Where things are

- `src/`: the mod. AGENTS.md lists the folders and what each may use.
- `docs/`: how the parts work. They're working notes, with dates and open questions.
- `tools/assetdump/`: reads the game's own data, for finding out how it does something.
- `docs/releasing.md`: how a release is made.

Please don't add files or longer texts from the game to the repo.

## Pull requests

Keep each one to a single change, say how you tested it, and describe anything players will notice in
`CHANGES.md`. GitHub builds it and runs the tests. By sending code you agree to share it under the
project's license: the [GNU GPL, version 3](LICENSE), with its
[permission for the game](LICENSE-EXCEPTION.md).
