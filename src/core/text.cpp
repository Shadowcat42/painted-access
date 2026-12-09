#include "core/text.h"

namespace e33::core {

namespace {

bool is_ascii_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

IconResolver g_icons = nullptr;

}  // namespace

void set_icon_resolver(IconResolver r) { g_icons = r; }

std::string strip_rich_text(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    size_t i = 0;
    while (i < in.size()) {
        const char c = in[i];
        if (c == '<' && i + 1 < in.size()) {
            const char next = in[i + 1];
            // Tags start with a letter (`<Bold>`, `<img .../>`) or are the closer `</>` / `</Bold>`.
            if (is_ascii_alpha(next) || next == '/') {
                const size_t close = in.find('>', i + 1);
                if (close != std::string_view::npos) {
                    // An image tag stands for an icon; leave a space so neighbouring words don't merge.
                    out.push_back(' ');
                    const std::string_view tag = in.substr(i + 1, close - i - 1);
                    // Icons are self-closing (`<img id="x"/>`) or carry attributes; plain style tags
                    // (`<Bold>`) and closers don't.
                    const bool icon = next != '/' && (tag.ends_with('/') || tag.find('=') != std::string_view::npos);
                    if (g_icons && icon) {
                        const std::string words = g_icons(tag.ends_with('/') ? tag.substr(0, tag.size() - 1) : tag);
                        if (!words.empty()) {
                            out += words;
                            out.push_back(' ');
                        }
                    }
                    i = close + 1;
                    continue;
                }
            }
        }
        out.push_back(c);
        ++i;
    }
    return out;
}

std::string collapse_whitespace(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    bool pending_space = false;
    for (const char c : in) {
        if (is_space(c)) {
            pending_space = !out.empty();
            continue;
        }
        if (pending_space) {
            out.push_back(' ');
            pending_space = false;
        }
        out.push_back(c);
    }
    return out;
}

std::string clean_game_text(std::string_view in) {
    return collapse_whitespace(strip_rich_text(in));
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (ascii_lower(a[i]) != ascii_lower(b[i])) return false;
    }
    return true;
}

std::string gauge_words(std::string_view in) {
    auto digits = [](std::string_view d) {
        return !d.empty() && d.find_first_not_of("0123456789") == std::string_view::npos;
    };
    const size_t sep = in.find(", /");
    if (sep == std::string_view::npos) return std::string(in);
    const std::string_view a = in.substr(0, sep), b = in.substr(sep + 3);
    if (!digits(a) || !digits(b)) return std::string(in);
    return std::string(a) + " of " + std::string(b);
}

int bar_percent(double current, double max) {
    if (max <= 0 || current <= 0) return 0;
    if (current >= max) return 100;
    const int p = static_cast<int>(current * 100.0 / max + 0.5);
    return p < 1 ? 1 : (p > 99 ? 99 : p);
}

}  // namespace e33::core
