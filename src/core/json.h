// A small JSON reader: enough for GitHub's releases list. Parses the whole text into a tree;
// strings come out as UTF-8 (\u escapes and surrogate pairs decoded). Pure: no Windows.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace e33::core::json {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type() const { return type_; }
    bool is_object() const { return type_ == Type::Object; }
    bool is_array() const { return type_ == Type::Array; }

    // Member of an object, or a shared null value when absent or not an object.
    const Value& operator[](std::string_view key) const;
    // Array elements (empty unless an array).
    const std::vector<Value>& items() const { return array_; }

    // The value as a string, bool or number; `fallback` when it is another type.
    std::string str(std::string_view fallback = {}) const;
    bool boolean(bool fallback = false) const;
    double number(double fallback = 0) const;

private:
    friend class Parser;
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Value> array_;
    std::map<std::string, Value, std::less<>> object_;
};

// The parsed tree, or nothing if the text isn't valid JSON (`error` then says where).
std::optional<Value> parse(std::string_view text, std::string* error = nullptr);

}  // namespace e33::core::json
