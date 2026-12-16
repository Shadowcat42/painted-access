#include "core/text_entry.h"

#include "core/strings.h"

namespace e33::core {

namespace {

constexpr size_t kMaxChars = 60;

std::string spoken(const std::string& ch) {
    if (ch == " ") return std::string(strings::char_space);
    return ch;
}

}  // namespace

std::vector<std::string> utf8_chars(std::string_view s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const auto b = static_cast<unsigned char>(s[i]);
        size_t n = b < 0x80 ? 1 : (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 1;
        if (i + n > s.size()) n = 1;
        out.emplace_back(s.substr(i, n));
        i += n;
    }
    return out;
}

TextEntry::TextEntry(std::string_view initial) {
    for (auto& c : utf8_chars(initial)) {
        if (chars_.size() < kMaxChars) chars_.push_back(std::move(c));
    }
}

std::string TextEntry::type(std::string_view ch) {
    if (ch.empty() || (ch.size() == 1 && static_cast<unsigned char>(ch[0]) < 0x20) || ch == "\x7F") return {};
    if (chars_.size() >= kMaxChars) return std::string(strings::text_full);
    chars_.emplace_back(ch);
    return spoken(chars_.back());
}

std::string TextEntry::backspace() {
    if (chars_.empty()) return std::string(strings::text_blank);
    std::string c = std::move(chars_.back());
    chars_.pop_back();
    return spoken(c);
}

std::string TextEntry::text() const {
    std::string s;
    for (const auto& c : chars_) s += c;
    return s;
}

}  // namespace e33::core
