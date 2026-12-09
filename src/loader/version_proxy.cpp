// Fills the jump pointers used by version_proxy.asm with the system version.dll's exports.
#include "loader/version_proxy.h"

#include <windows.h>

#define E33_PROXY_LIST(X)          \
    X(GetFileVersionInfoA)         \
    X(GetFileVersionInfoByHandle)  \
    X(GetFileVersionInfoExA)       \
    X(GetFileVersionInfoExW)       \
    X(GetFileVersionInfoSizeA)     \
    X(GetFileVersionInfoSizeExA)   \
    X(GetFileVersionInfoSizeExW)   \
    X(GetFileVersionInfoSizeW)     \
    X(GetFileVersionInfoW)         \
    X(VerFindFileA)                \
    X(VerFindFileW)                \
    X(VerInstallFileA)             \
    X(VerInstallFileW)             \
    X(VerLanguageNameA)            \
    X(VerLanguageNameW)            \
    X(VerQueryValueA)              \
    X(VerQueryValueW)

extern "C" {
#define E33_DEFINE_PTR(name) FARPROC e33_real_##name = nullptr;
E33_PROXY_LIST(E33_DEFINE_PTR)
#undef E33_DEFINE_PTR
}

namespace e33::loader {

bool load_real_version_dll() {
    wchar_t path[MAX_PATH];
    const UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n == 0 || n > MAX_PATH - 16) return false;
    lstrcatW(path, L"\\version.dll");
    // Called under the loader lock from DllMain. The system version.dll only depends on modules
    // the game has already loaded (kernel32, ntdll, kernelbase), which is what makes this safe in
    // practice; every version.dll proxy relies on the same fact.
    const HMODULE real = LoadLibraryW(path);
    if (!real) return false;
    bool ok = true;
#define E33_RESOLVE(name)                                   \
    e33_real_##name = GetProcAddress(real, #name);          \
    ok = ok && (e33_real_##name != nullptr);
    E33_PROXY_LIST(E33_RESOLVE)
#undef E33_RESOLVE
    return ok;
}

}  // namespace e33::loader
