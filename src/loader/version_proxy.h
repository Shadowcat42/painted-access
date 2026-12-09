#pragma once

namespace e33::loader {

// Loads System32\version.dll and points our exported stubs at it. Must run first, in DllMain,
// because the game may call version.dll functions as soon as our DLL is mapped.
bool load_real_version_dll();

}  // namespace e33::loader
