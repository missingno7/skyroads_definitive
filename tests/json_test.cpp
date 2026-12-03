// The JSON parser and writer (json.hpp): what it reads, what it refuses,
// and that hostile input fails with an error instead of taking the program
// down. Packs, settings and statistics are JSON, and packs come from
// anywhere.
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

#include "json.hpp"

using skyroads::Json;

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

bool refused(const std::string& text) {
    try {
        (void)Json::parse(text);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

std::string repeated(const std::string& unit, std::size_t count) {
    std::string out;
    for (std::size_t i = 0; i < count; ++i) out += unit;
    return out;
}

// '~' for a backslash, so that the escapes under test read plainly.
std::string esc(std::string text) {
    for (char& c : text) {
        if (c == '~') c = char(92);
    }
    return text;
}

} // namespace

int main() {
    // ---- values
    const Json j = Json::parse(R"( {"a":1,"b":[true,false,null],"c":{"d":"e"},"n":-12.5e1,"z":0} )");
    check(j.is_object() && j["a"].as_int() == 1 && j["b"].items().size() == 3 && j["b"].items()[0].as_bool() &&
              j["b"].items()[2].dump() == "null" && j["c"]["d"].as_string("") == "e" && j["n"].as_int() == -125 &&
              j["z"].as_int(7) == 0,
          "objects, arrays, strings, numbers, literals");
    check(!j["absent"].is_object() && j["absent"].as_string("none") == "none" && j["a"]["deeper"].as_int(3) == 3,
          "absent values are null");
    check(Json::parse(j.dump()).dump() == j.dump() && Json::parse(j.dump(0)).dump(0) == j.dump(0),
          "what is written reads back the same");

    // ---- text (in these literals '~' stands for a backslash)
    check(Json::parse(esc("\"a~\"b~~c~/d~n~t~u00e9~u65e5~ud83d~ude00\"")).as_string("") ==
              esc("a\"b~c/d\n\t\xC3\xA9\xE6\x97\xA5\xF0\x9F\x98\x80"),
          "escapes, and a surrogate pair as one character");
    const std::string text = "tab\tquote\" \xC5\xBD \xF0\x9F\x98\x80";
    check(Json::parse(Json(text).dump()).as_string("") == text, "text round trip");
    check(Json::parse("\xEF\xBB\xBF{\"a\":1}")["a"].as_int() == 1, "a byte order mark is skipped");
    for (const char* bad : {"\"~ud800\"", "\"~ud800~u0041\"", "\"~udc00\"", "\"~ud800~ud800\"", "\"~u0000\"",
                            "\"raw\nnewline\"", "\"\xFF\xFE\"", "\"\xC0\xAF\"", "\"\xED\xA0\x80\"",
                            "\"cut \xE6\x97\"", "\"~x\"", "\"unterminated"}) {
        check(refused(esc(bad)), std::string("refused: ") + bad);
    }

    // ---- numbers: the JSON grammar, finite
    for (const char* good : {"0", "-0", "1", "-1.5", "1e3", "1E-3", "0.25", "123456789012"}) {
        check(!refused(good), std::string("number: ") + good);
    }
    for (const char* bad : {"nan", "inf", "-Infinity", "0x10", "+1", "01", ".5", "1.", "1e", "1e999", "-", "--1"}) {
        check(refused(bad), std::string("not a number: ") + bad);
    }
    check(Json::parse("1e300").as_int(42) == 42 && Json::parse("-1e300").as_int(42) == 42 &&
              Json::parse("12.9").as_int() == 12 && Json("x").as_int(5) == 5,
          "as_int: the fallback for what no integer holds");
    check(Json(std::numeric_limits<double>::quiet_NaN()).dump() == "null" &&
              Json(std::numeric_limits<double>::infinity()).dump() == "null",
          "NaN and infinity are written as null");

    // ---- structure
    for (const char* bad : {"", " ", "{", "[1,]", "{\"a\":1,}", "{\"a\"}", "{a:1}", "[1 2]", "1 2", "{} x", "tru"}) {
        check(refused(bad), std::string("refused: '") + bad + "'");
    }
    const Json twice = Json::parse(R"({"k":1,"other":2,"k":3})");
    check(twice.members().size() == 2 && twice.members()[0].first == "k" && twice["k"].as_int() == 3,
          "a key given twice: its first place, its last value");

    // ---- bounds
    check(!refused(repeated("[", 60) + repeated("]", 60)), "sixty levels are fine");
    check(refused(repeated("[", 100) + repeated("]", 100)), "a hundred levels are refused");
    // These took the process down with a stack overflow.
    check(refused(repeated("[", 200000)), "200,000 open brackets are an error, not a crash");
    check(refused(repeated("{\"a\":", 200000)), "200,000 nested objects are an error, not a crash");
    // 200,000 members: time linear in the count (it was quadratic).
    std::string wide = "{";
    for (int i = 0; i < 200000; ++i) wide += (i ? ",\"k" : "\"k") + std::to_string(i) + "\":" + std::to_string(i);
    wide += "}";
    const Json many = Json::parse(wide);
    check(many.members().size() == 200000 && many.members().back().second.as_int() == 199999,
          "an object of 200,000 members");
    check(refused(std::string(skyroads::kJsonMaxText + 1, ' ')), "text over the size limit is refused");

    if (failures) return 1;
    std::cout << "PASS json\n";
    return 0;
}
