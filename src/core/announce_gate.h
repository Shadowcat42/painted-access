// Decides whether a focus or value change should be spoken, so that hover and focus events firing
// together, or the per-tick poll seeing the same focus again, never produce duplicate speech.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace e33::core {

struct Utterance {
    std::string text;
    bool interrupt = false;
};

class AnnounceGate {
public:
    // Focus landed on `control_id`, whose full description is `text` and current value `value`
    // (empty for controls without one). Speaks the full text, with interrupt, unless it is the
    // same control as last time. Focus returning to the same control after a value change (the
    // game bounces focus through hidden arrow buttons) speaks only the new value, or nothing if
    // on_value already said it.
    std::optional<Utterance> on_focus(std::string_view control_id, std::string_view text,
                                      std::string_view value = {});

    // The focused control's value changed (slider moved, toggle flipped). Speaks only the value,
    // with interrupt, and only if it differs from the last value spoken for that control.
    // Ignored if the control is not the focused one.
    std::optional<Utterance> on_value(std::string_view control_id, std::string_view value);

    // The player asked to hear the current item again: always returns the last focus text.
    std::optional<Utterance> repeat() const;

    // A new screen opened: forget what was said, so returning to the same button speaks again.
    void reset();

    const std::string& focused_id() const { return focus_id_; }

private:
    std::string focus_id_;
    std::string focus_text_;
    std::string value_;
};

}  // namespace e33::core
