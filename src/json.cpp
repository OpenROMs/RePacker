#include "repacker/json.h"

#include "repacker/error.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace repacker {
namespace {

[[noreturn]] void type_error(const char* expected, Json::Type actual) {
    static const char* names[] = {"null", "bool", "number", "string", "array", "object"};
    std::ostringstream message;
    message << "JSON type error: expected " << expected << " but value is "
            << names[static_cast<int>(actual)];
    throw Error(message.str());
}

void escape_string(std::string& out, const std::string& value) {
    out.push_back('"');
    for (unsigned char c : value) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buffer[7];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", c);
                out += buffer;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    out.push_back('"');
}

void append_utf8(std::string& out, std::uint32_t code_point) {
    if (code_point <= 0x7F) {
        out.push_back(static_cast<char>(code_point));
    } else if (code_point <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (code_point >> 6)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else if (code_point <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (code_point >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (code_point >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Json parse_document() {
        skip_whitespace();
        Json value = parse_value();
        skip_whitespace();
        if (position_ != text_.size()) fail("trailing characters");
        return value;
    }

private:
    [[noreturn]] void fail(const std::string& message) const {
        std::ostringstream stream;
        stream << "JSON parse error at byte " << position_ << ": " << message;
        throw Error(stream.str());
    }

    void skip_whitespace() {
        while (position_ < text_.size()) {
            const char c = text_[position_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            ++position_;
        }
    }

    char peek() const {
        if (position_ >= text_.size()) fail("unexpected end of input");
        return text_[position_];
    }

    char take() {
        const char c = peek();
        ++position_;
        return c;
    }

    void expect(char expected) {
        if (take() != expected) {
            std::string message = "expected '";
            message.push_back(expected);
            message.push_back('\'');
            fail(message);
        }
    }

    bool consume_literal(std::string_view literal) {
        if (text_.substr(position_, literal.size()) != literal) return false;
        position_ += literal.size();
        return true;
    }

    Json parse_value() {
        skip_whitespace();
        switch (peek()) {
        case 'n':
            if (!consume_literal("null")) fail("invalid literal");
            return Json();
        case 't':
            if (!consume_literal("true")) fail("invalid literal");
            return Json(true);
        case 'f':
            if (!consume_literal("false")) fail("invalid literal");
            return Json(false);
        case '"': return Json(parse_string());
        case '[': return parse_array();
        case '{': return parse_object();
        default: return parse_number();
        }
    }

    std::string parse_string() {
        expect('"');
        std::string result;
        while (true) {
            if (position_ >= text_.size()) fail("unterminated string");
            const unsigned char c = static_cast<unsigned char>(text_[position_++]);
            if (c == '"') break;
            if (c < 0x20) fail("control character in string");
            if (c != '\\') {
                result.push_back(static_cast<char>(c));
                continue;
            }
            const char escape = take();
            switch (escape) {
            case '"': result.push_back('"'); break;
            case '\\': result.push_back('\\'); break;
            case '/': result.push_back('/'); break;
            case 'b': result.push_back('\b'); break;
            case 'f': result.push_back('\f'); break;
            case 'n': result.push_back('\n'); break;
            case 'r': result.push_back('\r'); break;
            case 't': result.push_back('\t'); break;
            case 'u': {
                const std::uint32_t code = parse_hex4();
                append_utf8(result, code);
                break;
            }
            default: fail("invalid escape sequence");
            }
        }
        return result;
    }

    std::uint32_t parse_hex4() {
        if (position_ + 4 > text_.size()) fail("truncated \\u escape");
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[position_++];
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<std::uint32_t>(c - 'A' + 10);
            else fail("invalid hex digit in \\u escape");
        }
        return value;
    }

    Json parse_number() {
        const std::size_t start = position_;
        if (position_ < text_.size() && text_[position_] == '-') ++position_;
        if (position_ >= text_.size()) fail("invalid number");
        if (text_[position_] == '0') {
            ++position_;
        } else if (text_[position_] >= '1' && text_[position_] <= '9') {
            while (position_ < text_.size() && text_[position_] >= '0' &&
                   text_[position_] <= '9') {
                ++position_;
            }
        } else {
            fail("invalid number");
        }
        bool integral = true;
        if (position_ < text_.size() && text_[position_] == '.') {
            integral = false;
            ++position_;
            if (position_ >= text_.size() || text_[position_] < '0' || text_[position_] > '9') {
                fail("invalid fraction");
            }
            while (position_ < text_.size() && text_[position_] >= '0' &&
                   text_[position_] <= '9') {
                ++position_;
            }
        }
        if (position_ < text_.size() && (text_[position_] == 'e' || text_[position_] == 'E')) {
            integral = false;
            ++position_;
            if (position_ < text_.size() && (text_[position_] == '+' || text_[position_] == '-')) {
                ++position_;
            }
            if (position_ >= text_.size() || text_[position_] < '0' || text_[position_] > '9') {
                fail("invalid exponent");
            }
            while (position_ < text_.size() && text_[position_] >= '0' &&
                   text_[position_] <= '9') {
                ++position_;
            }
        }
        const std::string token(text_.substr(start, position_ - start));
        if (integral) {
            errno = 0;
            char* end = nullptr;
            const long long value = std::strtoll(token.c_str(), &end, 10);
            if (errno == 0 && end && *end == '\0') return Json(static_cast<std::int64_t>(value));
        }
        char* end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (!end || *end != '\0') fail("invalid number");
        return Json(value);
    }

    Json parse_array() {
        expect('[');
        Json result = Json::array();
        skip_whitespace();
        if (peek() == ']') {
            ++position_;
            return result;
        }
        while (true) {
            result.push(parse_value());
            skip_whitespace();
            const char c = take();
            if (c == ']') break;
            if (c != ',') fail("expected ',' or ']' in array");
        }
        return result;
    }

    Json parse_object() {
        expect('{');
        Json result = Json::object();
        skip_whitespace();
        if (peek() == '}') {
            ++position_;
            return result;
        }
        while (true) {
            skip_whitespace();
            if (peek() != '"') fail("expected string key in object");
            std::string key = parse_string();
            skip_whitespace();
            expect(':');
            result.set(std::move(key), parse_value());
            skip_whitespace();
            const char c = take();
            if (c == '}') break;
            if (c != ',') fail("expected ',' or '}' in object");
        }
        return result;
    }

    std::string_view text_;
    std::size_t position_ = 0;
};

std::string format_double(double value) {
    if (std::isnan(value) || std::isinf(value)) throw Error("JSON cannot encode NaN/Infinity");
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    std::string text(buffer);
    if (text.find('.') == std::string::npos && text.find('e') == std::string::npos &&
        text.find('E') == std::string::npos) {
        text += ".0";
    }
    return text;
}

} // namespace

Json::Json() = default;
Json::Json(std::nullptr_t) : type_(Type::Null) {}
Json::Json(bool value) : type_(Type::Bool), bool_(value) {}
Json::Json(int value) : type_(Type::Number), int_(value), double_(value), integral_(true) {}
Json::Json(std::int64_t value)
    : type_(Type::Number), int_(value), double_(static_cast<double>(value)), integral_(true) {}
Json::Json(std::uint64_t value)
    : type_(Type::Number), int_(static_cast<std::int64_t>(value)),
      double_(static_cast<double>(value)), integral_(true) {}
Json::Json(double value)
    : type_(Type::Number), int_(static_cast<std::int64_t>(value)), double_(value),
      integral_(false) {}
Json::Json(const char* value) : type_(Type::String), string_(value ? value : "") {}
Json::Json(std::string value) : type_(Type::String), string_(std::move(value)) {}

Json Json::array() {
    Json result;
    result.type_ = Type::Array;
    return result;
}

Json Json::object() {
    Json result;
    result.type_ = Type::Object;
    return result;
}

bool Json::as_bool() const {
    if (type_ != Type::Bool) type_error("bool", type_);
    return bool_;
}

std::int64_t Json::as_int() const {
    if (type_ != Type::Number) type_error("number", type_);
    if (!integral_) return static_cast<std::int64_t>(double_);
    return int_;
}

std::uint64_t Json::as_uint() const {
    const std::int64_t value = as_int();
    if (value < 0) throw Error("JSON number is negative where an unsigned value is required");
    return static_cast<std::uint64_t>(value);
}

double Json::as_double() const {
    if (type_ != Type::Number) type_error("number", type_);
    return integral_ ? static_cast<double>(int_) : double_;
}

const std::string& Json::as_string() const {
    if (type_ != Type::String) type_error("string", type_);
    return string_;
}

const Json::Array& Json::as_array() const {
    if (type_ != Type::Array) type_error("array", type_);
    return array_;
}

Json::Array& Json::as_array() {
    if (type_ != Type::Array) type_error("array", type_);
    return array_;
}

const Json::Object& Json::as_object() const {
    if (type_ != Type::Object) type_error("object", type_);
    return object_;
}

Json::Object& Json::as_object() {
    if (type_ != Type::Object) type_error("object", type_);
    return object_;
}

bool Json::contains(const std::string& key) const {
    return type_ == Type::Object && object_.find(key) != object_.end();
}

const Json* Json::find(const std::string& key) const {
    if (type_ != Type::Object) return nullptr;
    const auto it = object_.find(key);
    return it == object_.end() ? nullptr : &it->second;
}

Json& Json::operator[](const std::string& key) {
    if (type_ != Type::Object) type_error("object", type_);
    return object_[key];
}

const Json& Json::operator[](const std::string& key) const {
    const Json* value = find(key);
    if (!value) throw Error("JSON object is missing key: " + key);
    return *value;
}

Json& Json::operator[](std::size_t index) {
    if (type_ != Type::Array) type_error("array", type_);
    if (index >= array_.size()) throw Error("JSON array index out of range");
    return array_[index];
}

const Json& Json::operator[](std::size_t index) const {
    if (type_ != Type::Array) type_error("array", type_);
    if (index >= array_.size()) throw Error("JSON array index out of range");
    return array_[index];
}

Json& Json::set(std::string key, Json value) {
    if (type_ != Type::Object) type_error("object", type_);
    object_[std::move(key)] = std::move(value);
    return *this;
}

Json& Json::push(Json value) {
    if (type_ != Type::Array) type_error("array", type_);
    array_.push_back(std::move(value));
    return *this;
}

std::string Json::get_string(const std::string& key, const std::string& fallback) const {
    const Json* value = find(key);
    return value && value->is_string() ? value->as_string() : fallback;
}

std::int64_t Json::get_int(const std::string& key, std::int64_t fallback) const {
    const Json* value = find(key);
    return value && value->is_number() ? value->as_int() : fallback;
}

std::uint64_t Json::get_uint(const std::string& key, std::uint64_t fallback) const {
    const Json* value = find(key);
    return value && value->is_number() ? value->as_uint() : fallback;
}

bool Json::get_bool(const std::string& key, bool fallback) const {
    const Json* value = find(key);
    return value && value->is_bool() ? value->as_bool() : fallback;
}

std::string Json::dump(int indent) const {
    std::string out;
    dump_to(out, indent, 0);
    return out;
}

void Json::dump_to(std::string& out, int indent, int depth) const {
    const auto newline = [&](int level) {
        if (indent <= 0) return;
        out.push_back('\n');
        out.append(static_cast<std::size_t>(indent * level), ' ');
    };

    switch (type_) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += bool_ ? "true" : "false"; break;
    case Type::Number:
        if (integral_) {
            out += std::to_string(int_);
        } else {
            out += format_double(double_);
        }
        break;
    case Type::String: escape_string(out, string_); break;
    case Type::Array:
        if (array_.empty()) {
            out += "[]";
            break;
        }
        out.push_back('[');
        for (std::size_t i = 0; i < array_.size(); ++i) {
            if (i != 0) out.push_back(',');
            newline(depth + 1);
            array_[i].dump_to(out, indent, depth + 1);
        }
        newline(depth);
        out.push_back(']');
        break;
    case Type::Object:
        if (object_.empty()) {
            out += "{}";
            break;
        }
        out.push_back('{');
        {
            std::size_t index = 0;
            for (const auto& entry : object_) {
                if (index++ != 0) out.push_back(',');
                newline(depth + 1);
                escape_string(out, entry.first);
                out.push_back(':');
                if (indent > 0) out.push_back(' ');
                entry.second.dump_to(out, indent, depth + 1);
            }
        }
        newline(depth);
        out.push_back('}');
        break;
    }
}

Json Json::parse(std::string_view text) { return Parser(text).parse_document(); }

} // namespace repacker
