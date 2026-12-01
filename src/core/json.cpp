#include "json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace skyroads {

namespace {
const Json& null_json() {
    static const Json n;
    return n;
}
const std::string& empty_string() {
    static const std::string s;
    return s;
}

struct Parser {
    const std::string& s;
    std::size_t i = 0;

    [[noreturn]] void fail(const char* what) const {
        throw std::runtime_error(std::string("JSON parse error at offset ") +
                                 std::to_string(i) + ": " + what);
    }
    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    bool eat(char c) {
        ws();
        if (i < s.size() && s[i] == c) {
            ++i;
            return true;
        }
        return false;
    }
    void expect(char c) {
        if (!eat(c)) fail("unexpected character");
    }
    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += char(cp);
        } else if (cp < 0x800) {
            out += char(0xC0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        }
    }
    unsigned hex4() {
        if (i + 4 > s.size()) fail("short unicode escape");
        unsigned v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') v |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= unsigned(c - 'A' + 10);
            else fail("bad unicode escape");
        }
        return v;
    }
    std::string str() {
        expect('"');
        std::string out;
        while (true) {
            if (i >= s.size()) fail("unterminated string");
            const char c = s[i++];
            if (c == '"') break;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= s.size()) fail("bad escape");
            const char e = s[i++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = hex4();
                if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    i += 2;
                    const unsigned lo = hex4();
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                utf8(out, cp);
                break;
            }
            default: fail("bad escape");
            }
        }
        return out;
    }
    Json value() {
        ws();
        if (i >= s.size()) fail("unexpected end");
        const char c = s[i];
        if (c == '{') {
            ++i;
            Json o = Json::object();
            if (eat('}')) return o;
            do {
                ws();
                std::string key = str();
                expect(':');
                o[key] = value();
            } while (eat(','));
            expect('}');
            return o;
        }
        if (c == '[') {
            ++i;
            Json a = Json::array();
            if (eat(']')) return a;
            do {
                a.push_back(value());
            } while (eat(','));
            expect(']');
            return a;
        }
        if (c == '"') return Json(str());
        if (s.compare(i, 4, "true") == 0) { i += 4; return Json(true); }
        if (s.compare(i, 5, "false") == 0) { i += 5; return Json(false); }
        if (s.compare(i, 4, "null") == 0) { i += 4; return Json(); }
        const char* begin = s.c_str() + i;
        char* end = nullptr;
        const double n = std::strtod(begin, &end);
        if (end == begin) fail("invalid value");
        i += std::size_t(end - begin);
        return Json(n);
    }
};

void escape(std::string& out, const std::string& v) {
    out += '"';
    for (const char ch : v) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out += char(c);
            }
        }
    }
    out += '"';
}
} // namespace

const std::string& Json::as_string() const { return type_ == Type::String ? string_ : empty_string(); }

std::size_t Json::size() const {
    return type_ == Type::Array ? array_.size() : type_ == Type::Object ? object_.size() : 0;
}

const Json& Json::operator[](std::size_t index) const {
    return (type_ == Type::Array && index < array_.size()) ? array_[index] : null_json();
}

void Json::push_back(Json value) {
    if (type_ != Type::Array) {
        *this = array();
    }
    array_.push_back(std::move(value));
}

bool Json::contains(const std::string& key) const {
    if (type_ != Type::Object) return false;
    for (const auto& m : object_) {
        if (m.first == key) return true;
    }
    return false;
}

const Json& Json::operator[](const std::string& key) const {
    if (type_ == Type::Object) {
        for (const auto& m : object_) {
            if (m.first == key) return m.second;
        }
    }
    return null_json();
}

Json& Json::operator[](const std::string& key) {
    if (type_ != Type::Object) *this = object();
    for (auto& m : object_) {
        if (m.first == key) return m.second;
    }
    object_.emplace_back(key, Json());
    return object_.back().second;
}

void Json::dump_to(std::string& out, int indent, int depth) const {
    const auto newline = [&](int d) {
        if (indent <= 0) return;
        out += '\n';
        out.append(std::size_t(indent * d), ' ');
    };
    switch (type_) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += bool_ ? "true" : "false"; break;
    case Type::Number: {
        char buf[32];
        if (std::isfinite(number_) && number_ == std::floor(number_) && std::fabs(number_) < 9e15) {
            std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(number_));
        } else {
            std::snprintf(buf, sizeof buf, "%.17g", number_);
        }
        out += buf;
        break;
    }
    case Type::String: escape(out, string_); break;
    case Type::Array:
        out += '[';
        for (std::size_t k = 0; k < array_.size(); ++k) {
            if (k) out += ',';
            newline(depth + 1);
            array_[k].dump_to(out, indent, depth + 1);
        }
        if (!array_.empty()) newline(depth);
        out += ']';
        break;
    case Type::Object:
        out += '{';
        for (std::size_t k = 0; k < object_.size(); ++k) {
            if (k) out += ',';
            newline(depth + 1);
            escape(out, object_[k].first);
            out += indent > 0 ? ": " : ":";
            object_[k].second.dump_to(out, indent, depth + 1);
        }
        if (!object_.empty()) newline(depth);
        out += '}';
        break;
    }
}

std::string Json::dump(int indent) const {
    std::string out;
    dump_to(out, indent, 0);
    return out;
}

Json Json::parse(const std::string& text) {
    Parser p{text};
    Json v = p.value();
    p.ws();
    if (p.i != text.size()) p.fail("trailing characters");
    return v;
}

} // namespace skyroads
