#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace repacker {

// Minimal dependency-free JSON value used for header.json / repacker.json and
// the machine-readable CLI output.
class Json {
public:
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json>;
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json();
    Json(std::nullptr_t);
    Json(bool value);
    Json(int value);
    Json(std::int64_t value);
    Json(std::uint64_t value);
    Json(double value);
    Json(const char* value);
    Json(std::string value);

    static Json array();
    static Json object();

    Type type() const noexcept { return type_; }
    bool is_null() const noexcept { return type_ == Type::Null; }
    bool is_bool() const noexcept { return type_ == Type::Bool; }
    bool is_number() const noexcept { return type_ == Type::Number; }
    bool is_string() const noexcept { return type_ == Type::String; }
    bool is_array() const noexcept { return type_ == Type::Array; }
    bool is_object() const noexcept { return type_ == Type::Object; }

    bool as_bool() const;
    std::int64_t as_int() const;
    std::uint64_t as_uint() const;
    double as_double() const;
    const std::string& as_string() const;

    const Array& as_array() const;
    Array& as_array();
    const Object& as_object() const;
    Object& as_object();

    bool contains(const std::string& key) const;
    const Json* find(const std::string& key) const;

    Json& operator[](const std::string& key);
    const Json& operator[](const std::string& key) const;
    Json& operator[](std::size_t index);
    const Json& operator[](std::size_t index) const;

    Json& set(std::string key, Json value);
    Json& push(Json value);

    std::string get_string(const std::string& key, const std::string& fallback = "") const;
    std::int64_t get_int(const std::string& key, std::int64_t fallback = 0) const;
    std::uint64_t get_uint(const std::string& key, std::uint64_t fallback = 0) const;
    bool get_bool(const std::string& key, bool fallback = false) const;

    std::string dump(int indent = 2) const;
    std::string compact() const { return dump(0); }

    static Json parse(std::string_view text);

private:
    void dump_to(std::string& out, int indent, int depth) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    std::int64_t int_ = 0;
    double double_ = 0.0;
    bool integral_ = true;
    std::string string_;
    Array array_;
    Object object_;
};

} // namespace repacker
