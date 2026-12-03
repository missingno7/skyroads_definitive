// The one versioning rule of SkyRoads Definitive's own files (docs/FORMATS.md):
//
// - Every file names its format and version: a "name/N" tag in JSON files
//   ("skyroads-pack/1"), a magic and a version number in binary ones.
// - The version goes up only for a change an older reader would get wrong.
//   Additions an older reader can ignore (a new key, a new optional chunk)
//   keep the version.
// - A reader meeting a newer version says so ("made by a newer version")
//   instead of guessing, and never writes over that file.
// - JSON files record the build that wrote them ("written_by"), and keep
//   keys they do not know when they are written again.
#pragma once

#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>

#include "build_info.hpp"
#include "json.hpp"

namespace skyroads {

// "SkyRoads Definitive 0.1.0": the writer recorded in a file.
inline std::string written_by() {
    return std::string("SkyRoads Definitive ") + SKYROADS_VERSION;
}

// The version N of a "name/N" tag; 0 when the tag is not of that name (or
// has no valid number).
inline int format_version(const std::string& tag, const std::string& name) {
    if (tag.size() <= name.size() + 1 || tag.compare(0, name.size(), name) != 0 || tag[name.size()] != '/') {
        return 0;
    }
    const char* digits = tag.c_str() + name.size() + 1;
    char* end = nullptr;
    const long n = std::strtol(digits, &end, 10);
    return end != digits && *end == '\0' && n > 0 ? int(n) : 0;
}

// The message for a file of a newer format version.
inline std::string newer_version_message(const std::string& what) {
    return what + " was made by a newer version of SkyRoads Definitive";
}

// Thrown by a reader that meets a newer format version: `what` is the
// thing ("this pack"), the message is newer_version_message(what).
class NewerVersionError : public std::runtime_error {
public:
    explicit NewerVersionError(const std::string& what) : std::runtime_error(newer_version_message(what)) {}
};

// One of our JSON files as it was found on disk.
struct StoredJson {
    Json value = Json::object();  // the file's object; empty when there was none to use
    // The file must not be written over: it is of a newer format version,
    // or it is there but could not be read (or moved aside).
    bool keep_file = false;
    std::string problem;  // what was wrong with the file, for the log; empty when nothing
};

// Reads a JSON file of format "<format_name>/N", N up to `version`.
// - No file: an empty object.
// - A newer version: the object as it is (a reader takes what it knows),
//   keep_file set.
// - Not JSON, or not an object: the file is moved aside to
//   "<name>.corrupt" and an empty object returned, so the damaged file is
//   kept and a fresh one can be written.
// - Unreadable: an empty object, keep_file set.
StoredJson read_stored_json(const std::filesystem::path& file, const std::string& format_name, int version);

} // namespace skyroads
