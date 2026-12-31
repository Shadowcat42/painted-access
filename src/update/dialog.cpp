#include "update/dialog.h"

#include <windows.h>

#include <commctrl.h>
#pragma comment(lib, "comctl32.lib")

#include <memory>
#include <thread>
#include <vector>

#include "core/strings.h"
#include "log.h"

namespace e33::update::dialog {

namespace {

constexpr WORD kInfo = 100;
constexpr WORD kChangesLabel = 101;
constexpr WORD kChanges = 102;
constexpr WORD kSkip = 103;
constexpr WORD kPlay = 104;
constexpr WORD kBar = 105;
constexpr UINT kInstallDone = WM_APP + 1;

std::wstring widen(std::string_view s) {
    if (s.empty()) return {};
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
    return w;
}

// An in-memory DLGTEMPLATE: the header, then each control, every one DWORD-aligned.
class Template {
public:
    Template(DWORD style, short cx, short cy, std::wstring_view title) {
        dword(style);
        dword(0);          // extended style
        count_at_ = words_.size();
        words_.push_back(0);  // control count, filled in by add()
        coords(0, 0, cx, cy);
        words_.push_back(0);  // no menu
        words_.push_back(0);  // standard dialog class
        text(title);
        words_.push_back(9);  // font size (DS_SETFONT)
        text(L"Segoe UI");
    }
    void add(WORD cls_atom, WORD id, DWORD style, short x, short y, short cx, short cy, std::wstring_view title) {
        head(id, style | WS_VISIBLE, x, y, cx, cy);
        words_.push_back(0xFFFF);
        words_.push_back(cls_atom);
        tail(title);
    }
    void add(const wchar_t* cls, WORD id, DWORD style, short x, short y, short cx, short cy, std::wstring_view title, bool visible) {
        head(id, style | (visible ? WS_VISIBLE : 0), x, y, cx, cy);
        text(cls);
        tail(title);
    }
    const DLGTEMPLATE* get() const { return reinterpret_cast<const DLGTEMPLATE*>(words_.data()); }

private:
    void head(WORD id, DWORD style, short x, short y, short cx, short cy) {
        if (words_.size() % 2) words_.push_back(0);  // DWORD alignment
        dword(style | WS_CHILD);
        dword(0);
        coords(x, y, cx, cy);
        words_.push_back(id);
    }
    void tail(std::wstring_view title) {
        text(title);
        words_.push_back(0);  // no creation data
        ++words_[count_at_];
    }
    void dword(DWORD v) {
        words_.push_back(LOWORD(v));
        words_.push_back(HIWORD(v));
    }
    void coords(short x, short y, short cx, short cy) {
        for (short v : {x, y, cx, cy}) words_.push_back(static_cast<WORD>(v));
    }
    void text(std::wstring_view s) {
        words_.insert(words_.end(), s.begin(), s.end());
        words_.push_back(0);
    }
    std::vector<WORD> words_;
    size_t count_at_ = 0;
};

constexpr WORD kButton = 0x0080, kEdit = 0x0081, kStatic = 0x0082;

struct Context {
    std::wstring info, changelog;
    std::function<std::string()> install;
    bool busy = false;
};

// The game was started in the background by the launcher, so Windows' foreground lock may keep
// this dialog behind; borrow the foreground thread's input state, as bring_game_to_front does.
void come_to_front(HWND hwnd) {
    const HWND fg = GetForegroundWindow();
    const DWORD fg_thread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD me = GetCurrentThreadId();
    const bool attached = fg_thread && fg_thread != me && AttachThreadInput(me, fg_thread, TRUE);
    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
    if (attached) AttachThreadInput(me, fg_thread, FALSE);
    log::info("updates: dialog in front: {}", GetForegroundWindow() == hwnd ? "yes" : "no");
}

INT_PTR CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = reinterpret_cast<Context*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (msg) {
        case WM_INITDIALOG: {
            ctx = reinterpret_cast<Context*>(lp);
            SetWindowLongPtrW(hwnd, DWLP_USER, lp);
            SetDlgItemTextW(hwnd, kInfo, ctx->info.c_str());
            SetDlgItemTextW(hwnd, kChanges, ctx->changelog.c_str());
            const HWND changes = GetDlgItem(hwnd, kChanges);
            come_to_front(hwnd);
            SetFocus(changes);
            SendMessageW(changes, EM_SETSEL, 0, 0);
            return FALSE;  // focus was set here
        }
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDOK: {
                    if (ctx->busy) return TRUE;
                    if (!ctx->install) {
                        EndDialog(hwnd, static_cast<INT_PTR>(Choice::Install));
                        return TRUE;
                    }
                    ctx->busy = true;
                    // Focus onto the button, then rename it, so the screen reader says "Downloading".
                    const HWND button = GetDlgItem(hwnd, IDOK);
                    SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(button), TRUE);
                    SetWindowTextW(button, widen(strings::update_downloading).c_str());
                    EnableWindow(GetDlgItem(hwnd, kSkip), FALSE);
                    EnableWindow(GetDlgItem(hwnd, IDCANCEL), FALSE);
                    std::thread([hwnd, install = ctx->install] {
                        auto* error = new std::string(install());
                        if (!PostMessageW(hwnd, kInstallDone, 0, reinterpret_cast<LPARAM>(error))) delete error;
                    }).detach();
                    return TRUE;
                }
                case kSkip:
                    if (!ctx->busy) EndDialog(hwnd, static_cast<INT_PTR>(Choice::Skip));
                    return TRUE;
                case IDCANCEL:  // Not now, Escape, or the close button
                    if (!ctx->busy) EndDialog(hwnd, static_cast<INT_PTR>(Choice::Later));
                    return TRUE;
            }
            break;
        case kInstallDone: {
            std::unique_ptr<std::string> error(reinterpret_cast<std::string*>(lp));
            if (error->empty()) {
                EndDialog(hwnd, static_cast<INT_PTR>(Choice::Install));
            } else {
                log::warn("updates: {}", *error);
                MessageBoxW(hwnd, widen(strings::update_download_failed(*error)).c_str(), widen(strings::update_title).c_str(),
                            MB_OK | MB_ICONWARNING);
                EndDialog(hwnd, static_cast<INT_PTR>(Choice::Later));
            }
            return TRUE;
        }
    }
    return FALSE;
}

struct MapContext {
    std::wstring text;
    bool at_once = false;
    const MapDownload* download = nullptr;
    bool waiting = false;
};

HMODULE own_module() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&show), &self);
    return self;
}

// The question gives way to the progress: a real progress bar, which screen readers follow by themselves, the same in words
// above it and in the title, and one button.
void show_progress(HWND hwnd, MapContext& ctx) {
    ctx.waiting = true;
    const HWND button = GetDlgItem(hwnd, IDOK);
    SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(button), TRUE);
    SetWindowTextW(button, widen(strings::maps_start_now).c_str());
    ShowWindow(GetDlgItem(hwnd, kPlay), SW_HIDE);
    ShowWindow(GetDlgItem(hwnd, IDCANCEL), SW_HIDE);
    RECT r{0, 0, 200, 16};
    MapDialogRect(hwnd, &r);
    SetWindowPos(button, nullptr, 0, 0, r.right, r.bottom, SWP_NOMOVE | SWP_NOZORDER);
    r = {0, 0, 306, 18};
    MapDialogRect(hwnd, &r);
    SetWindowPos(GetDlgItem(hwnd, kInfo), nullptr, 0, 0, r.right, r.bottom, SWP_NOMOVE | SWP_NOZORDER);
    SetDlgItemTextW(hwnd, kInfo, widen(ctx.download->status()).c_str());
    ShowWindow(GetDlgItem(hwnd, kBar), SW_SHOW);
    ctx.download->begin();
    SetTimer(hwnd, 1, 250, nullptr);
}

INT_PTR CALLBACK maps_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* ctx = reinterpret_cast<MapContext*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    const auto end = [&](MapChoice c) {
        KillTimer(hwnd, 1);
        EndDialog(hwnd, static_cast<INT_PTR>(c));
        return TRUE;
    };
    switch (msg) {
        case WM_INITDIALOG:
            ctx = reinterpret_cast<MapContext*>(lp);
            SetWindowLongPtrW(hwnd, DWLP_USER, lp);
            SetDlgItemTextW(hwnd, kInfo, ctx->text.c_str());
            come_to_front(hwnd);
            SetFocus(GetDlgItem(hwnd, IDOK));
            if (ctx->at_once) show_progress(hwnd, *ctx);
            return FALSE;  // focus was set here
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDOK:
                    if (ctx->waiting) return end(MapChoice::WhilePlaying);
                    show_progress(hwnd, *ctx);
                    return TRUE;
                case kPlay: return end(MapChoice::WhilePlaying);
                case IDCANCEL: return end(ctx->waiting ? MapChoice::WhilePlaying : MapChoice::No);  // Escape and the close button too
            }
            break;
        case WM_TIMER: {
            if (!ctx->waiting) return TRUE;
            if (!ctx->download->busy()) return end(MapChoice::Waited);
            SendDlgItemMessageW(hwnd, kBar, PBM_SETPOS, static_cast<WPARAM>(ctx->download->percent()), 0);
            // Set only when it's different: some screen readers follow every change.
            const std::wstring now = widen(ctx->download->status());
            wchar_t shown[256] = {};
            GetDlgItemTextW(hwnd, kInfo, shown, 256);
            if (now != shown) {
                SetDlgItemTextW(hwnd, kInfo, now.c_str());
                SetWindowTextW(hwnd, now.c_str());
            }
            return TRUE;
        }
    }
    return FALSE;
}

}  // namespace

Choice show(const std::string& info, const std::string& changelog, std::function<std::string()> install) {
    Context ctx{widen(info), widen(changelog), std::move(install)};
    Template t(DS_SETFONT | DS_MODALFRAME | DS_CENTER | DS_SETFOREGROUND | WS_POPUP | WS_CAPTION | WS_SYSMENU, 320, 230,
               widen(strings::update_title));
    t.add(kStatic, kInfo, SS_LEFT | SS_NOPREFIX, 7, 7, 306, 16, L"");
    // The label right before the text box names it for the screen reader.
    t.add(kStatic, kChangesLabel, SS_LEFT, 7, 26, 306, 9, widen(strings::update_changes_label));
    t.add(kEdit, kChanges, WS_BORDER | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 7, 37, 306, 160, L"");
    t.add(kButton, IDOK, BS_DEFPUSHBUTTON | WS_TABSTOP, 7, 205, 100, 16, widen(strings::update_install));
    t.add(kButton, kSkip, BS_PUSHBUTTON | WS_TABSTOP, 112, 205, 100, 16, widen(strings::update_skip));
    t.add(kButton, IDCANCEL, BS_PUSHBUTTON | WS_TABSTOP, 217, 205, 96, 16, widen(strings::update_later));
    const INT_PTR r = DialogBoxIndirectParamW(own_module(), t.get(), nullptr, proc, reinterpret_cast<LPARAM>(&ctx));
    if (r == -1) {
        log::error("updates: the dialog could not open (error {})", GetLastError());
        return Choice::Later;
    }
    return static_cast<Choice>(r);
}

void tell(const std::string& text) {
    MessageBoxW(nullptr, widen(text).c_str(), widen(strings::update_title).c_str(), MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
}

MapChoice maps(const std::string& text, bool at_once, const MapDownload& download) {
    INITCOMMONCONTROLSEX controls{sizeof controls, ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&controls);
    MapContext ctx{widen(text), at_once, &download};
    Template t(DS_SETFONT | DS_MODALFRAME | DS_CENTER | DS_SETFOREGROUND | WS_POPUP | WS_CAPTION | WS_SYSMENU, 320, 135, widen(strings::maps_title));
    // The bar comes before the text: after it, Windows names it by the text, and NVDA then takes the text for a mere label and
    // doesn't read it when the window opens (heard 2026-12-30; getDialogText in NVDA's behaviors.py).
    t.add(PROGRESS_CLASSW, kBar, 0, 7, 30, 306, 12, L"", false);
    t.add(kStatic, kInfo, SS_LEFT | SS_NOPREFIX, 7, 7, 306, 100, L"");
    t.add(kButton, IDOK, BS_DEFPUSHBUTTON | WS_TABSTOP, 7, 112, 130, 16, widen(strings::maps_wait));
    t.add(kButton, kPlay, BS_PUSHBUTTON | WS_TABSTOP, 142, 112, 100, 16, widen(strings::maps_play));
    t.add(kButton, IDCANCEL, BS_PUSHBUTTON | WS_TABSTOP, 247, 112, 66, 16, widen(strings::maps_not_now));
    const INT_PTR r = DialogBoxIndirectParamW(own_module(), t.get(), nullptr, maps_proc, reinterpret_cast<LPARAM>(&ctx));
    if (r == -1) {
        log::error("maps: the window could not open (error {})", GetLastError());
        return at_once ? MapChoice::WhilePlaying : MapChoice::No;
    }
    return static_cast<MapChoice>(r);
}

}  // namespace e33::update::dialog
