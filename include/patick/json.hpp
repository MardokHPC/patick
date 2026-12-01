#pragma once
// Strict JSON writer and reader for the report subset: no dependency, locale-independent.

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace patick::json {

using integer = std::int64_t;

class value;

using array = std::vector<value>;
using object = std::vector<std::pair<std::string, value>>;

enum class parse_error {
    none,
    unexpected_end,
    unexpected_token,
    trailing_garbage,
    duplicate_key,
    invalid_number,
    invalid_escape,
    invalid_utf8,
    too_deep,
};

/// One JSON node: null, bool, integer, real, string, array or object.
class value {
public:
    enum class kind { null, boolean, integer, real, string, array, object };

    value() noexcept = default;
    value(std::nullptr_t) noexcept {}

    value(bool flag) noexcept : kind_(kind::boolean), boolean_(flag) {}

    // A number past int64 keeps its value as a double; the digits are gone either way.
    template <std::integral Number>
    value(Number number) noexcept {
        if constexpr (std::is_signed_v<Number>) {
            kind_ = kind::integer;
            integer_ = static_cast<integer>(number);
        } else if (number <= static_cast<Number>(std::numeric_limits<integer>::max())) {
            kind_ = kind::integer;
            integer_ = static_cast<integer>(number);
        } else {
            kind_ = kind::real;
            real_ = static_cast<double>(number);
        }
    }

    value(double number) noexcept : kind_(kind::real), real_(number) {}
    value(const char* text) : kind_(kind::string), text_(text == nullptr ? "" : text) {}
    value(std::string text) : kind_(kind::string), text_(std::move(text)) {}
    value(std::string_view text) : kind_(kind::string), text_(text) {}
    value(array items) : kind_(kind::array), items_(std::move(items)) {}
    value(object members) : kind_(kind::object), members_(std::move(members)) {}

    kind type() const noexcept { return kind_; }

    bool is_null() const noexcept { return kind_ == kind::null; }
    bool is_boolean() const noexcept { return kind_ == kind::boolean; }
    bool is_integer() const noexcept { return kind_ == kind::integer; }
    bool is_real() const noexcept { return kind_ == kind::real; }
    bool is_number() const noexcept { return is_integer() || is_real(); }
    bool is_string() const noexcept { return kind_ == kind::string; }
    bool is_array() const noexcept { return kind_ == kind::array; }
    bool is_object() const noexcept { return kind_ == kind::object; }

    bool boolean() const noexcept { return boolean_; }
    integer integer_value() const noexcept { return integer_; }
    /// An integer token reads as its value; anything else returns zero.
    double real_value() const noexcept {
        return kind_ == kind::integer ? static_cast<double>(integer_) : real_;
    }
    const std::string& text() const noexcept { return text_; }
    const array& items() const noexcept { return items_; }
    const object& members() const noexcept { return members_; }

private:
    kind kind_ = kind::null;
    bool boolean_ = false;
    integer integer_ = 0;
    double real_ = 0.0;
    std::string text_;
    array items_;
    object members_;
};

namespace detail {

inline int hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

inline void append_utf8(std::string& out, std::uint32_t code) {
    if (code < 0x80u) {
        out.push_back(static_cast<char>(code));
    } else if (code < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (code >> 6)));
        out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
    } else if (code < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (code >> 12)));
        out.push_back(static_cast<char>(0x80u | ((code >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (code >> 18)));
        out.push_back(static_cast<char>(0x80u | ((code >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((code >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
    }
}

/// Byte count of a valid UTF-8 sequence at `position`, zero when it is not one.
inline std::size_t utf8_sequence_length(std::string_view text, std::size_t position) noexcept {
    const unsigned char lead = static_cast<unsigned char>(text[position]);
    std::size_t length = 0;
    if (lead >= 0xC2 && lead <= 0xDF) {
        length = 2;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3;
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        length = 4;
    } else {
        return 0;
    }
    if (text.size() - position < length) return 0;
    for (std::size_t i = 1; i < length; ++i) {
        const unsigned char next = static_cast<unsigned char>(text[position + i]);
        if ((next & 0xC0) != 0x80) return 0;
    }
    const unsigned char second = static_cast<unsigned char>(text[position + 1]);
    if (length == 3 && lead == 0xE0 && second < 0xA0) return 0;  // overlong
    if (length == 3 && lead == 0xED && second > 0x9F) return 0;  // a surrogate is not text
    if (length == 4 && lead == 0xF0 && second < 0x90) return 0;  // overlong
    if (length == 4 && lead == 0xF4 && second > 0x8F) return 0;  // past U+10FFFF
    return length;
}

inline void dump_string(std::string& out, std::string_view text) {
    static constexpr char digits[] = "0123456789abcdef";
    out.push_back('"');
    for (std::size_t index = 0; index < text.size();) {
        const unsigned char byte = static_cast<unsigned char>(text[index]);
        switch (static_cast<char>(byte)) {
            case '"': out += "\\\""; ++index; continue;
            case '\\': out += "\\\\"; ++index; continue;
            case '\b': out += "\\b"; ++index; continue;
            case '\f': out += "\\f"; ++index; continue;
            case '\n': out += "\\n"; ++index; continue;
            case '\r': out += "\\r"; ++index; continue;
            case '\t': out += "\\t"; ++index; continue;
            default: break;
        }
        if (byte < 0x20) {
            out += "\\u00";
            out.push_back(digits[byte >> 4]);
            out.push_back(digits[byte & 0x0Fu]);
            ++index;
            continue;
        }
        if (byte < 0x80) {
            out.push_back(static_cast<char>(byte));
            ++index;
            continue;
        }
        const std::size_t length = utf8_sequence_length(text, index);
        if (length == 0) {
            out += "\xEF\xBF\xBD";  // U+FFFD, so a bad byte cannot make the document unreadable
            ++index;
            continue;
        }
        out.append(text.data() + index, length);
        index += length;
    }
    out.push_back('"');
}

inline void dump_integer(std::string& out, integer number) {
    char buffer[32];
    const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof buffer, number);
    out.append(buffer, result.ptr);
}

inline void dump_double(std::string& out, double number) {
    // JSON has no NaN and no infinity, and a made-up number is worse than a null.
    if (!std::isfinite(number)) {
        out += "null";
        return;
    }
    char buffer[64];
    const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof buffer, number);
    out.append(buffer, result.ptr);
}

}  // namespace detail

inline void dump_to(std::string& out, const value& document);

inline std::string dump(const value& document) {
    std::string out;
    dump_to(out, document);
    return out;
}

inline void dump_to(std::string& out, const value& document) {
    switch (document.type()) {
        case value::kind::null: out += "null"; return;
        case value::kind::boolean: out += document.boolean() ? "true" : "false"; return;
        case value::kind::integer: detail::dump_integer(out, document.integer_value()); return;
        case value::kind::real: detail::dump_double(out, document.real_value()); return;
        case value::kind::string: detail::dump_string(out, document.text()); return;
        case value::kind::array: {
            out.push_back('[');
            const array& items = document.items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (i != 0) out.push_back(',');
                dump_to(out, items[i]);
            }
            out.push_back(']');
            return;
        }
        case value::kind::object: {
            out.push_back('{');
            bool first = true;
            for (const auto& member : document.members()) {
                if (!first) out.push_back(',');
                first = false;
                detail::dump_string(out, member.first);
                out.push_back(':');
                dump_to(out, member.second);
            }
            out.push_back('}');
            return;
        }
    }
}

struct parse_result {
    parse_error error = parse_error::none;
    value document;
    std::size_t offset = 0;

    explicit operator bool() const noexcept { return error == parse_error::none; }
};

namespace detail {

constexpr int kMaxDepth = 32;

class parser {
public:
    explicit parser(std::string_view text) noexcept : text_(text) {}

    parse_result run() {
        skip_whitespace();
        value document;
        if (!parse_value(document, 0)) return {error_, std::move(document), position_};
        skip_whitespace();
        if (position_ != text_.size()) {
            return {parse_error::trailing_garbage, std::move(document), position_};
        }
        return {parse_error::none, std::move(document), position_};
    }

private:
    bool at_end() const noexcept { return position_ >= text_.size(); }
    char peek() const noexcept { return text_[position_]; }

    bool fail(parse_error error) noexcept {
        error_ = error;
        return false;
    }

    void skip_whitespace() noexcept {
        while (!at_end()) {
            const char c = peek();
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return;
            ++position_;
        }
    }

    bool parse_value(value& out, int depth) {
        if (at_end()) return fail(parse_error::unexpected_end);
        switch (peek()) {
            case '{': return parse_object(out, depth + 1);
            case '[': return parse_array(out, depth + 1);
            case '"': {
                std::string text;
                if (!parse_string(text)) return false;
                out = value(std::move(text));
                return true;
            }
            case 't': return parse_literal("true", value(true), out);
            case 'f': return parse_literal("false", value(false), out);
            case 'n': return parse_literal("null", value(), out);
            default:
                if (peek() == '-' || is_digit(peek())) return parse_number(out);
                return fail(parse_error::unexpected_token);
        }
    }

    bool parse_literal(std::string_view literal, value parsed, value& out) {
        if (text_.size() - position_ < literal.size()) return fail(parse_error::unexpected_end);
        for (std::size_t i = 0; i < literal.size(); ++i) {
            if (text_[position_ + i] != literal[i]) return fail(parse_error::unexpected_token);
        }
        position_ += literal.size();
        out = std::move(parsed);
        return true;
    }

    bool parse_number(value& out) {
        const std::size_t start = position_;
        bool real = false;
        if (peek() == '-') ++position_;
        if (at_end()) return fail(parse_error::unexpected_end);
        if (!is_digit(peek())) return fail(parse_error::invalid_number);
        if (peek() == '0') {
            ++position_;
            if (!at_end() && is_digit(peek())) return fail(parse_error::invalid_number);
        } else {
            while (!at_end() && is_digit(peek())) ++position_;
        }
        if (!at_end() && peek() == '.') {
            real = true;
            ++position_;
            if (at_end()) return fail(parse_error::unexpected_end);
            if (!is_digit(peek())) return fail(parse_error::invalid_number);
            while (!at_end() && is_digit(peek())) ++position_;
        }
        if (!at_end() && (peek() == 'e' || peek() == 'E')) {
            real = true;
            ++position_;
            if (!at_end() && (peek() == '+' || peek() == '-')) ++position_;
            if (at_end()) return fail(parse_error::unexpected_end);
            if (!is_digit(peek())) return fail(parse_error::invalid_number);
            while (!at_end() && is_digit(peek())) ++position_;
        }
        const std::string_view token = text_.substr(start, position_ - start);
        if (!real) {
            integer parsed = 0;
            const std::from_chars_result result =
                std::from_chars(token.data(), token.data() + token.size(), parsed);
            if (result.ec == std::errc{} && result.ptr == token.data() + token.size()) {
                out = value(parsed);
                return true;
            }
            // An integer token past int64 is still a number: keep it as a double.
        }
        double parsed_real = 0.0;
        const std::from_chars_result result =
            std::from_chars(token.data(), token.data() + token.size(), parsed_real);
        if (result.ec != std::errc{} || result.ptr != token.data() + token.size()) {
            return fail(parse_error::invalid_number);
        }
        out = value(parsed_real);
        return true;
    }

    bool parse_string(std::string& out) {
        ++position_;
        for (;;) {
            if (at_end()) return fail(parse_error::unexpected_end);
            const unsigned char byte = static_cast<unsigned char>(peek());
            if (byte == '"') {
                ++position_;
                return true;
            }
            if (byte == '\\') {
                ++position_;
                if (!parse_escape(out)) return false;
                continue;
            }
            if (byte < 0x20) return fail(parse_error::invalid_utf8);  // must be escaped
            if (byte < 0x80) {
                out.push_back(static_cast<char>(byte));
                ++position_;
                continue;
            }
            const std::size_t length = utf8_sequence_length(text_, position_);
            if (length == 0) return fail(parse_error::invalid_utf8);
            out.append(text_.data() + position_, length);
            position_ += length;
        }
    }

    bool parse_escape(std::string& out) {
        if (at_end()) return fail(parse_error::unexpected_end);
        const char escape = peek();
        ++position_;
        switch (escape) {
            case '"': out.push_back('"'); return true;
            case '\\': out.push_back('\\'); return true;
            case '/': out.push_back('/'); return true;
            case 'b': out.push_back('\b'); return true;
            case 'f': out.push_back('\f'); return true;
            case 'n': out.push_back('\n'); return true;
            case 'r': out.push_back('\r'); return true;
            case 't': out.push_back('\t'); return true;
            case 'u': return parse_unicode_escape(out);
            default: return fail(parse_error::invalid_escape);
        }
    }

    bool parse_unicode_escape(std::string& out) {
        std::uint32_t code = 0;
        if (!read_hex4(code)) return false;
        if (code >= 0xD800u && code <= 0xDBFFu) {
            if (text_.size() - position_ < 2 || text_[position_] != '\\' ||
                text_[position_ + 1] != 'u') {
                return fail(parse_error::invalid_utf8);
            }
            position_ += 2;
            std::uint32_t low = 0;
            if (!read_hex4(low)) return false;
            if (low < 0xDC00u || low > 0xDFFFu) return fail(parse_error::invalid_utf8);
            code = 0x10000u + ((code - 0xD800u) << 10) + (low - 0xDC00u);
        } else if (code >= 0xDC00u && code <= 0xDFFFu) {
            return fail(parse_error::invalid_utf8);
        }
        append_utf8(out, code);
        return true;
    }

    bool read_hex4(std::uint32_t& out) {
        if (text_.size() - position_ < 4) return fail(parse_error::invalid_escape);
        std::uint32_t parsed = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            const int digit = hex_digit(text_[position_ + i]);
            if (digit < 0) return fail(parse_error::invalid_escape);
            parsed = parsed * 16u + static_cast<std::uint32_t>(digit);
        }
        position_ += 4;
        out = parsed;
        return true;
    }

    bool parse_array(value& out, int depth) {
        if (depth > kMaxDepth) return fail(parse_error::too_deep);
        ++position_;
        array items;
        skip_whitespace();
        if (at_end()) return fail(parse_error::unexpected_end);
        if (peek() == ']') {
            ++position_;
            out = value(std::move(items));
            return true;
        }
        for (;;) {
            skip_whitespace();
            value item;
            if (!parse_value(item, depth)) return false;
            items.push_back(std::move(item));
            skip_whitespace();
            if (at_end()) return fail(parse_error::unexpected_end);
            if (peek() == ',') {
                ++position_;
                continue;
            }
            if (peek() == ']') {
                ++position_;
                out = value(std::move(items));
                return true;
            }
            return fail(parse_error::unexpected_token);
        }
    }

    bool parse_object(value& out, int depth) {
        if (depth > kMaxDepth) return fail(parse_error::too_deep);
        ++position_;
        object members;
        skip_whitespace();
        if (at_end()) return fail(parse_error::unexpected_end);
        if (peek() == '}') {
            ++position_;
            out = value(std::move(members));
            return true;
        }
        for (;;) {
            skip_whitespace();
            if (at_end()) return fail(parse_error::unexpected_end);
            if (peek() != '"') return fail(parse_error::unexpected_token);
            std::string key;
            if (!parse_string(key)) return false;
            skip_whitespace();
            if (at_end()) return fail(parse_error::unexpected_end);
            if (peek() != ':') return fail(parse_error::unexpected_token);
            ++position_;
            skip_whitespace();
            value member;
            if (!parse_value(member, depth)) return false;
            for (const auto& existing : members) {
                if (existing.first == key) return fail(parse_error::duplicate_key);
            }
            members.emplace_back(std::move(key), std::move(member));
            skip_whitespace();
            if (at_end()) return fail(parse_error::unexpected_end);
            if (peek() == ',') {
                ++position_;
                continue;
            }
            if (peek() == '}') {
                ++position_;
                out = value(std::move(members));
                return true;
            }
            return fail(parse_error::unexpected_token);
        }
    }

    static bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

    std::string_view text_;
    std::size_t position_ = 0;
    parse_error error_ = parse_error::none;
};

}  // namespace detail

/// Exactly one document, then end of input; trailing whitespace is allowed.
inline parse_result parse(std::string_view text) { return detail::parser(text).run(); }

inline const value* member(const value& container, std::string_view key) {
    if (!container.is_object()) return nullptr;
    for (const auto& entry : container.members()) {
        if (entry.first == key) return &entry.second;
    }
    return nullptr;
}

inline bool as_integer(const value& node, integer& out) {
    if (!node.is_integer()) return false;
    out = node.integer_value();
    return true;
}

inline bool as_double(const value& node, double& out) {
    if (!node.is_number()) return false;
    out = node.real_value();
    return true;
}

inline bool as_string(const value& node, std::string& out) {
    if (!node.is_string()) return false;
    out = node.text();
    return true;
}

inline bool as_boolean(const value& node, bool& out) {
    if (!node.is_boolean()) return false;
    out = node.boolean();
    return true;
}

}  // namespace patick::json
