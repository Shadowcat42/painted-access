#include "core/json.h"

#include <cstdlib>
#include <format>

namespace e33::core::json {

namespace {
const Value& null_value() {
    static const Value v;
    return v;
}

void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}
}  // namespace

const Value& Value::operator[](std::string_view key) const {
    if (type_ != Type::Object) return null_value();
    const auto it = object_.find(key);
    return it == object_.end() ? null_value() : it->second;
}

std::string Value::str(std::string_view fallback) const {
    return type_ == Type::String ? string_ : std::string(fallback);
}
bool Value::boolean(bool fallback) const { return type_ == Type::Bool ? bool_ : fallback; }
double Value::number(double fallback) const { return type_ == Type::Number ? number_ : fallback; }

class Parser {
public:
    explicit Parser(std::string_view t) : t_(t) {}

    bool document(Value& out) {
        ws();
        if (!value(out, 0)) return false;
        ws();
        if (p_ != t_.size()) return fail("text after the value");
        return true;
    }
    std::string error;

private:
    static constexpr int kMaxDepth = 64;
    std::string_view t_;
    size_t p_ = 0;

    bool fail(std::string_view what) {
        if (error.empty()) error = std::format("{} at offset {}", what, p_);
        return false;
    }
    void ws() {
        while (p_ < t_.size() && (t_[p_] == ' ' || t_[p_] == '\t' || t_[p_] == '\n' || t_[p_] == '\r')) ++p_;
    }
    bool literal(std::string_view word) {
        if (t_.substr(p_, word.size()) != word) return fail("unknown word");
        p_ += word.size();
        return true;
    }

    bool value(Value& v, int depth) {
        if (depth > kMaxDepth) return fail("nested too deeply");
        if (p_ >= t_.size()) return fail("unexpected end");
        switch (t_[p_]) {
            case '{': return object(v, depth);
            case '[': return array(v, depth);
            case '"': v.type_ = Value::Type::String; return string(v.string_);
            case 't': v.type_ = Value::Type::Bool; v.bool_ = true; return literal("true");
            case 'f': v.type_ = Value::Type::Bool; v.bool_ = false; return literal("false");
            case 'n': v.type_ = Value::Type::Null; return literal("null");
            default: return number(v);
        }
    }

    bool object(Value& v, int depth) {
        v.type_ = Value::Type::Object;
        ++p_;  // {
        ws();
        if (p_ < t_.size() && t_[p_] == '}') {
            ++p_;
            return true;
        }
        for (;;) {
            ws();
            if (p_ >= t_.size() || t_[p_] != '"') return fail("expected a key");
            std::string key;
            if (!string(key)) return false;
            ws();
            if (p_ >= t_.size() || t_[p_] != ':') return fail("expected ':'");
            ++p_;
            ws();
            Value member;
            if (!value(member, depth + 1)) return false;
            v.object_.insert_or_assign(std::move(key), std::move(member));
            ws();
            if (p_ >= t_.size()) return fail("unexpected end");
            if (t_[p_] == ',') { ++p_; continue; }
            if (t_[p_] == '}') { ++p_; return true; }
            return fail("expected ',' or '}'");
        }
    }

    bool array(Value& v, int depth) {
        v.type_ = Value::Type::Array;
        ++p_;  // [
        ws();
        if (p_ < t_.size() && t_[p_] == ']') {
            ++p_;
            return true;
        }
        for (;;) {
            ws();
            Value item;
            if (!value(item, depth + 1)) return false;
            v.array_.push_back(std::move(item));
            ws();
            if (p_ >= t_.size()) return fail("unexpected end");
            if (t_[p_] == ',') { ++p_; continue; }
            if (t_[p_] == ']') { ++p_; return true; }
            return fail("expected ',' or ']'");
        }
    }

    bool hex4(uint32_t& out) {
        if (p_ + 4 > t_.size()) return fail("short \\u escape");
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = t_[p_++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<uint32_t>(c - 'A' + 10);
            else return fail("bad \\u escape");
        }
        return true;
    }

    bool string(std::string& out) {
        ++p_;  // opening quote
        while (p_ < t_.size()) {
            const char c = t_[p_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return fail("control character in a string");
            if (c != '\\') {
                out += c;
                continue;
            }
            if (p_ >= t_.size()) break;
            switch (const char e = t_[p_++]) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00) {  // high surrogate: a low one must follow
                        uint32_t lo = 0;
                        if (t_.substr(p_, 2) != "\\u") return fail("lone surrogate");
                        p_ += 2;
                        if (!hex4(lo)) return false;
                        if (lo < 0xDC00 || lo > 0xDFFF) return fail("bad surrogate pair");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return fail("lone surrogate");
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: (void)e; return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }

    bool number(Value& v) {
        const size_t start = p_;
        if (p_ < t_.size() && t_[p_] == '-') ++p_;
        auto digits = [&] {
            const size_t s = p_;
            while (p_ < t_.size() && t_[p_] >= '0' && t_[p_] <= '9') ++p_;
            return p_ > s;
        };
        if (!digits()) return fail("expected a value");
        if (p_ < t_.size() && t_[p_] == '.') {
            ++p_;
            if (!digits()) return fail("bad number");
        }
        if (p_ < t_.size() && (t_[p_] == 'e' || t_[p_] == 'E')) {
            ++p_;
            if (p_ < t_.size() && (t_[p_] == '+' || t_[p_] == '-')) ++p_;
            if (!digits()) return fail("bad number");
        }
        v.type_ = Value::Type::Number;
        v.number_ = std::strtod(std::string(t_.substr(start, p_ - start)).c_str(), nullptr);
        return true;
    }
};

std::optional<Value> parse(std::string_view text, std::string* error) {
    Parser p(text);
    Value v;
    if (!p.document(v)) {
        if (error) *error = p.error;
        return std::nullopt;
    }
    return v;
}

}  // namespace e33::core::json
