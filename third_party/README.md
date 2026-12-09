# Third-party code

| Folder | What | Version and source | License |
|---|---|---|---|
| `doctest/doctest/doctest.h` | Unit test framework (single header) | v2.4.11, https://github.com/doctest/doctest. File SHA-256 `44faa038e9c3f9728efbda143748d01124ea0a27f4bf78f35a15d8fab2e039fb` | MIT |
| `prism/` | Screen reader speech: `prism.dll` (dynamic, release, x64), `include/prism.h`, licenses, NOTICE | v0.18.4, from `prism-windows-x64.zip` at https://github.com/ethindp/prism/releases/tag/v0.18.4. Zip SHA-256 `623ab4d0efb00d0cd278ed9e6c79c96b60951d285bf2ba8524ce4b718d003520`; `prism.dll` SHA-256 `adbe41d4c01435b3093c57b72c3e337394348d7c40ec4d22b98d9e29cc149697` | MPL-2.0 (NVDA controller parts: LGPL-2.1, see `LICENSES/`) |
| `minhook/` | Function hooking (for ProcessEvent) | v1.3.4 from https://github.com/TsudaKageyu/minhook (tag zip sha256 172708123daa0c98d20d3a980b16a50be14af243dc95dee6f79c24193ad010e4); `include/`, `src/` and licence only | BSD-2 |

Notes:
- We left out Prism's Tolk, SRAL, SpeechCore and UniversalSpeech DLLs. They are compatibility
  shims for programs written against those libraries, and our mod doesn't need them.
- `include/prism.h` is reference only. `src/speech/speech.cpp` resolves the functions at runtime
  with GetProcAddress, so no import library is linked.

## Exploration tools (not in the repo, not shipped)

- UE4SS v3.0.1-1181-g83330635, from KintaroModding's E33 package
  (https://github.com/KintaroModding/ue4ss/releases/tag/v3.0.1-1181-g83330635). Zip SHA-256
  `7d0bd7bd9f7a36a481664635b34e59b4f10cd7911d4fb515209a63995968f5f7`. It is installed as
  `dwmapi.dll` plus a `ue4ss\` folder in `Sandfall\Binaries\Win64\`, with
  `EnableHotReloadSystem = 1`. Our script is `tools/explore/E33Explore`.
