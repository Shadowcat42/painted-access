// Dev tool: exercises src/speech outside the game. Loads prism.dll from the folder given (default:
// third_party/prism), speaks a line, and writes speech_test.log next to the exe.
// Usage: speech_test.exe [prism_dir] [text]
#include <windows.h>

#include <filesystem>
#include <string>

#include "log.h"
#include "speech/speech.h"

int wmain(int argc, wchar_t** argv) {
    namespace fs = std::filesystem;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const fs::path exe_dir = fs::path(self).parent_path();
    const fs::path prism_dir = argc > 1 ? fs::path(argv[1]) : exe_dir / L"../../third_party/prism";
    std::string text = "Painted Access speech test.";
    if (argc > 2) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, argv[2], -1, nullptr, 0, nullptr, nullptr);
        text.resize(n > 0 ? n - 1 : 0);
        WideCharToMultiByte(CP_UTF8, 0, argv[2], -1, text.data(), n, nullptr, nullptr);
    }
    e33::log::init(exe_dir / L"speech_test.log");
    if (!e33::speech::init(fs::weakly_canonical(prism_dir))) return 1;
    e33::speech::speak(text, e33::speech::Kind::Answer);
    Sleep(3000);  // some backends stop speaking when torn down
    e33::speech::shutdown();
    return 0;
}
