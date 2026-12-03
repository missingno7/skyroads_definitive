// Minimal JSON value, parser and writer for manifests, library metadata
// and machine-readable reports. Independently authored.
//
// The parser takes files from anywhere (a pack someone shared), so it is
// strict and bounded: the JSON grammar only, well-formed UTF-8 without NUL
// or raw control characters, kJsonMaxDepth levels, kJsonMaxText bytes.
// Numbers are doubles, read and written in the "C" locale's notation: the
// program never changes the numeric locale.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace skyroads {

inline constexpr int kJsonMaxDepth = 64;
inline constexpr std::size_t kJsonMaxText = 16u * 1024u * 1024u;

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), bool_(b) {}
    Json(int n) : type_(Type::Number), number_(n) {}
    Json(std::int64_t n) : type_(Type::Number), number_(double(n)) {}
    Json(std::uint64_t n) : type_(Type::Number), number_(double(n)) {}
    Json(double n) : type_(Type::Number), number_(n) {}
    Json(const char* s) : type_(Type::String), string_(s) {}
    Json(std::string s) : type_(Type::String), string_(std::move(s)) {}

    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }
    // Members in order; a key given twice keeps its first place and its
    // last value.
    static Json object(std::vector<std::pair<std::string, Json>> members);

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_object() const { return type_ == Type::Object; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_string() const { return type_ == Type::String; }
    bool is_number() const { return type_ == Type::Number; }

    bool as_bool(bool fallback = false) const { return type_ == Type::Bool ? bool_ : fallback; }
    double as_number(double fallback = 0) const { return type_ == Type::Number ? number_ : fallback; }
    // The fallback also for a number no 64-bit integer can hold.
    std::int64_t as_int(std::int64_t fallback = 0) const;
    const std::string& as_string() const;
    std::string as_string(const std::string& fallback) const {
        return type_ == Type::String ? string_ : fallback;
    }

    // Arrays
    std::size_t size() const;
    const Json& operator[](std::size_t index) const;
    void push_back(Json value);
    const std::vector<Json>& items() const { return array_; }

    // Objects (insertion ordered)
    bool contains(const std::string& key) const;
    const Json& operator[](const std::string& key) const;  // Null if absent
    Json& operator[](const std::string& key);               // inserts
    const std::vector<std::pair<std::string, Json>>& members() const { return object_; }

    std::string dump(int indent = 2) const;
    static Json parse(const std::string& text);  // throws std::runtime_error

private:
    void dump_to(std::string& out, int indent, int depth) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Json> array_;
    std::vector<std::pair<std::string, Json>> object_;
};

} // namespace skyroads
