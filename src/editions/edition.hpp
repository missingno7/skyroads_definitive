// Data-driven SkyRoads edition profiles and installation identification.
//
// An installation is any read-only AssetProvider. Identification combines
// known fingerprints with structural validation so that unknown but
// compatible data remains playable under a compatibility profile. Profiles
// never borrow files from another edition.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "asset_provider.hpp"
#include "music_layout.hpp"

namespace skyroads {

enum class EditionFamily {
    Classic,      // SkyRoads (1993 full release)
    XmasSpecial,  // SkyRoads Xmas Special (1993)
    Demo,         // shareware / demo releases
    CoinOp,       // coin-operated variant
    Prerelease,   // pre-release builds (the 1992 Cosmonaut 2 beta)
    Custom,       // modified data (an unknown version)
};

enum class Compatibility {
    Verified,      // fingerprint known and behavior oracle-verified
    Known,         // fingerprint known, profile source-derived
    Compatible,    // unknown data that passed structural validation
    Incomplete,    // required files missing or failed to decode
};

const char* to_string(EditionFamily family);
const char* to_string(Compatibility compatibility);

struct FileFingerprint {
    const char* name;    // normalized DOS name
    const char* sha256;  // lowercase hex
};

// DEMO_VERSION road gating (sky2.c / intro.c). Roads [0, full_roads) play
// normally; [full_roads, preview_roads) play as an uncontrolled timed
// preview (show_level_only) followed by the order screen; selecting a road
// >= preview_roads shows the order screen instead of starting it.
struct DemoGating {
    int full_roads = 30;
    int preview_roads = 30;
    std::string order_screen;  // e.g. "ORDER_GE.LZS"
    bool active() const { return full_roads < 30 || preview_roads < 30; }
};

struct EditionProfile {
    std::string id;           // stable profile id, e.g. "classic-en"
    std::string title;        // "SkyRoads"
    std::string edition;      // "Full release", "Xmas Special"
    std::string version;      // e.g. "1.0"
    std::string language;     // ISO 639-1: en, de, fr
    int year = 0;
    EditionFamily family = EditionFamily::Classic;
    std::string executable;   // original EXE name when known
    int playable_roads = 30;  // roads reachable from the road grid
    bool verified_gameplay = false;
    DemoGating demo;
    // DEMO.REC has the 1992 beta shape (shorter, reserved bits set); see
    // DemoRecording::parse_prerelease.
    bool prerelease_demo = false;
    // The menu and road songs, as read from the edition's executable; unset
    // where none is known (music_layout_for_song_count then applies).
    std::optional<MusicLayout> music;
    std::vector<std::string> limitations;
    // Files whose hashes identify this profile (all must match).
    std::vector<FileFingerprint> fingerprints;
};

// The songs an installation plays: its profile's, else its archive's.
inline MusicLayout edition_music_layout(const EditionProfile* profile, std::size_t song_count) {
    return profile != nullptr && profile->music ? *profile->music
                                                : music_layout_for_song_count(song_count);
}

// The picture in world slot `slot` (0..9) of an edition: the same id means
// the same picture, in whichever edition and slot it is (docs/accuracy/
// editions.md section 3.2, checked against the files' hashes). "E0".."E9"
// are the 1993 worlds, "Xw0", "Xw1", "F2", "F8", "F9" the Xmas and French
// ones, "B0".."B9" the beta's own. Empty for unknown data sets: such a world
// is only ever its own edition's.
std::string world_picture(const std::string& profile_id, int slot);

// All built-in profiles (known editions plus generic compatibility ones).
const std::vector<EditionProfile>& builtin_edition_profiles();
const EditionProfile* find_edition_profile(const std::string& id);

struct FileDigest {
    std::string name;
    std::uint64_t size = 0;
    std::string sha256;
};

struct InstallationReport {
    const EditionProfile* profile = nullptr;
    Compatibility compatibility = Compatibility::Incomplete;
    std::string content_id;          // sha256 over the game data manifest
    std::vector<FileDigest> files;   // game data files (sorted)
    std::vector<std::string> missing;
    std::vector<std::string> notes;
    std::size_t road_count = 0;      // playable roads in ROADS.LZS
    std::string executable;          // EXE present, if any
    bool playable() const { return compatibility != Compatibility::Incomplete; }
};

// Files every playable distribution must provide.
const std::vector<std::string>& required_game_files();

// Sound files a distribution may lack (the 1992 beta has neither); the
// game plays silence in their place.
const std::vector<std::string>& optional_sound_files();

// Identifies an installation. Never throws for malformed data; problems
// are reported in `missing`/`notes` with Compatibility::Incomplete.
InstallationReport identify_installation(const AssetProvider& provider);

// True for a folder that holds original game data (ROADS.LZS, TREKDAT.LZS
// or the game's executables) and is not a map pack. Nothing of ours is
// ever written into such a folder.
bool looks_like_distribution(const std::filesystem::path& folder);

} // namespace skyroads
