#include "core/announce_gate.h"

namespace e33::core {

std::optional<Utterance> AnnounceGate::on_focus(std::string_view control_id, std::string_view text,
                                               std::string_view value) {
    if (text.empty()) return std::nullopt;
    if (control_id == focus_id_) {
        if (text == focus_text_) return std::nullopt;
        focus_text_ = text;
        if (!value.empty()) {
            if (value == value_) return std::nullopt;  // already spoken by on_value
            value_ = value;
            return Utterance{std::string(value), true};
        }
        value_.clear();
        return Utterance{std::string(text), true};
    }
    focus_id_ = control_id;
    focus_text_ = text;
    value_ = value;
    return Utterance{std::string(text), true};
}

std::optional<Utterance> AnnounceGate::on_value(std::string_view control_id, std::string_view value) {
    if (value.empty() || control_id != focus_id_) return std::nullopt;
    if (value == value_) return std::nullopt;
    const bool first = value_.empty();
    value_ = value;
    // The first value report for a control arrives with its focus announcement, which already
    // contains the value; only later changes are news.
    if (first) return std::nullopt;
    return Utterance{std::string(value), true};
}

std::optional<Utterance> AnnounceGate::repeat() const {
    if (focus_text_.empty()) return std::nullopt;
    return Utterance{focus_text_, true};
}

void AnnounceGate::reset() {
    focus_id_.clear();
    focus_text_.clear();
    value_.clear();
}

}  // namespace e33::core
