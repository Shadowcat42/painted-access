// A one-line text prompt (naming a mark), as a pure model: typed characters, Backspace, and what to
// say after each. The input layer turns key presses into characters; the UI layer speaks the replies
// and acts on Enter or Escape.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace e33::core {

class TextEntry {
public:
    TextEntry() = default;
    explicit TextEntry(std::string_view initial);

    // A typed character (one UTF-8 code point; control characters are ignored). Returns what to say:
    // the character, or its name ("space").
    std::string type(std::string_view ch);
    // Removes the last character; says it, or "blank" when there was nothing to remove.
    std::string backspace();
    std::string text() const;
    bool empty() const { return chars_.empty(); }

private:
    std::vector<std::string> chars_;  // one UTF-8 code point each
};

// Splits UTF-8 text into code points (an invalid byte counts as one).
std::vector<std::string> utf8_chars(std::string_view s);

}  // namespace e33::core
