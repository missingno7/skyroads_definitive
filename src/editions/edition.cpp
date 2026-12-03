#include "edition.hpp"

#include <algorithm>
#include <exception>
#include <map>
#include <stdexcept>
#include <system_error>

#include "app_product.hpp"
#include "hash.hpp"
#include "roads_archive.hpp"

namespace skyroads {

const char* to_string(EditionFamily family) {
    switch (family) {
    case EditionFamily::Classic: return "classic";
    case EditionFamily::XmasSpecial: return "xmas";
    case EditionFamily::Demo: return "demo";
    case EditionFamily::CoinOp: return "coin-op";
    case EditionFamily::Prerelease: return "prerelease";
    case EditionFamily::Custom: return "custom";
    }
    return "unknown";
}

const char* to_string(Compatibility compatibility) {
    switch (compatibility) {
    case Compatibility::Verified: return "verified";
    case Compatibility::Known: return "known";
    case Compatibility::Compatible: return "compatible";
    case Compatibility::Incomplete: return "incomplete";
    }
    return "unknown";
}

namespace {

// Fingerprints were measured from the distributions recorded in
// reference/fingerprints/editions.json. Data files (not the EXE) identify a
// profile so that data-only copies are recognized; the EXE hash is recorded
// as corroborating evidence in the installation report.
EditionProfile profile(const char* id, const char* title, const char* edition,
                       const char* language, int year, EditionFamily family,
                       const char* exe, int roads,
                       std::vector<FileFingerprint> fingerprints,
                       std::vector<std::string> limitations) {
    EditionProfile e;
    e.id = id;
    e.title = title;
    e.edition = edition;
    e.version = "";
    e.language = language;
    e.year = year;
    e.family = family;
    e.executable = exe;
    e.playable_roads = roads;
    e.fingerprints = std::move(fingerprints);
    e.limitations = std::move(limitations);
    return e;
}

constexpr const char* kRoads1993 = "19551b52d5a9e87d62ebea5e98a559f3fe76a98947924f85d2787d00f8333d83";
constexpr const char* kRoadsStandard = "eae3754bcbf9db20f076e330038d29401b2b5eb400bb148d772edb4ba23442ce";
constexpr const char* kRoadsFrench = "055cfe37be0c8d0e94c2a09b646ceaf9238689abe8da0d49629b534c64adf6ae";
constexpr const char* kRoadsXmas = "8f8c126c65b1da3ed4ed3a7af1eb987b613221a12762df6056d4b1899a74f362";
constexpr const char* kRoadsDeDemo = "e7312acf4f4980b6eb8ad655e11c0b8f480fd4d59fc4ebc7afbb6d26c6ae8b39";
constexpr const char* kRoadsSony = "cfec380d201e589e219699b3fab83d9205338775e2bcc42b2842fe253b770178";
constexpr const char* kRoadsBeta = "acd5a779b903ab353f37c9034627ad1aeca9a74c04f878093188523b4036b5fd";
constexpr const char* kMusicBeta = "dd864e38c67fe4db196ed42dc8505d039070e98b1a6e0792dea5f77d7661073b";
constexpr const char* kMenuEn = "45b0dbb2866f8b84b0253ca002fab01fba0c53b1f8593b1fb18119e570ae3a07";
constexpr const char* kMenuEnXmas = "146486d65ac0e3cb9b98076b9f41417a5a4c5e16bf6e340618fd9997e9fa199e";
constexpr const char* kMenuDe = "2e62c10e2139b0b19f8cf818ac11ff14c784c80718f83f5f9a85a1cf1ce4841c";
constexpr const char* kMenuFr = "040cd6df195cad54196e37f75ba19fefd2e2e733ba0225b85df5f614475fa79e";
constexpr const char* kMusic1993 = "917cb69a9274a9cbed7c30235a61e1f5cf9141957e65edccaf160867ffeda794";

// Fingerprints were measured from the distributions recorded in
// reference/fingerprints/editions.json (see docs/audit/editions.md).
// Data files (not the EXE) identify a profile so that data-only copies are
// recognized; the EXE hash is corroborating evidence only.
std::vector<EditionProfile> make_profiles() {
    using F = EditionFamily;
    // docs/audit/editions.md section 4.1: every release's game code is the
    // 1993 build's, instruction for instruction; only 1993 is traced.
    const std::string not_compared =
        "game code identical to the oracle-verified 1993 build; this edition is not traced itself";
    std::vector<EditionProfile> p;
    p.push_back(profile("classic-en-1993", "SkyRoads", "Original release", "en", 1993, F::Classic,
                        "SKYROADS.EXE", 30,
                        {{"ROADS.LZS", kRoads1993}, {"MUZAX.LZS", kMusic1993}}, {}));
    p.push_back(profile("classic-en", "SkyRoads", "Full release", "en", 1994, F::Classic,
                        "SKYROADS.EXE", 30,
                        {{"ROADS.LZS", kRoadsStandard}, {"MAINMENU.LZS", kMenuEn}},
                        {not_compared, "release year inferred from data chronology"}));
    p.push_back(profile("classic-de", "SkyRoads", "Full release", "de", 1994, F::Classic,
                        "SKYROADS.EXE", 30,
                        {{"ROADS.LZS", kRoadsStandard}, {"MAINMENU.LZS", kMenuDe}}, {not_compared}));
    p.push_back(profile("classic-fr", "SkyRoads", "Full release", "fr", 1994, F::Classic,
                        "SKYROADS.EXE", 30,
                        {{"ROADS.LZS", kRoadsFrench}, {"MAINMENU.LZS", kMenuFr}}, {not_compared}));
    p.push_back(profile("xmas-en", "SkyRoads Xmas Special", "Xmas Special", "en", 1993, F::XmasSpecial,
                        "SKYXMAS.EXE", 30,
                        {{"ROADS.LZS", kRoadsXmas}, {"MAINMENU.LZS", kMenuEnXmas}}, {not_compared}));
    p.push_back(profile("xmas-de", "SkyRoads Xmas Special", "Xmas Special", "de", 1993, F::XmasSpecial,
                        "SKYROADS.EXE", 30,
                        {{"ROADS.LZS", kRoadsXmas}, {"MAINMENU.LZS", kMenuDe}}, {not_compared}));
    p.push_back(profile("demo-de", "SkyRoads", "Shareware demo", "de", 1994, F::Demo,
                        "SKYROADS.EXE", 3,
                        {{"ROADS.LZS", kRoadsDeDemo}},
                        {not_compared, "roads 4-15 are 32-row previews in the original demo"}));
    p.push_back(profile("sony-en", "SkyRoads", "Sony bundle demo", "en", 1994, F::Demo,
                        "SKYROADS.EXE", 3,
                        {{"ROADS.LZS", kRoadsSony}, {"MAINMENU.LZS", kMenuEn}}, {not_compared}));
    p.push_back(profile("sony-de", "SkyRoads", "Sony bundle demo", "de", 1994, F::Demo,
                        "SKYROADS.EXE", 3,
                        {{"ROADS.LZS", kRoadsSony}, {"MAINMENU.LZS", kMenuDe}}, {not_compared}));
    // archive.org "Skyroads_Beta_Cosmonaut2"; title screen "Cosmonaut 2",
    // files dated December 1992. See docs/audit/editions.md section 3.8.
    p.push_back(profile("beta-cosmonaut2", "SkyRoads", "Cosmonaut 2 beta", "en", 1992,
                        F::Prerelease, "SKYROADS.EXE", 30,
                        {{"ROADS.LZS", kRoadsBeta}, {"MUZAX.LZS", kMusicBeta}},
                        {"the beta's own game code (building heights, slab handling, crash "
                         "timing) is not reproduced: its roads play with the release game code",
                         "no SFX.SND or INTRO.SND: the effects play on the PC speaker with the "
                         "release code's tones (the beta's own tones are part of its game code), "
                         "and the intro sample is silent"}));
    // The songs each executable plays (music_layout.hpp). classic-en has no
    // executable on record, so its layout follows its fourteen-song archive.
    for (auto& e : p) {
        if (e.id == "classic-en-1993" || e.id == "classic-de" || e.id == "demo-de") {
            e.music = kMusicLayout1993;
        } else if (e.id == "beta-cosmonaut2") {
            e.music = kMusicLayoutBeta;
        } else if (e.id != "classic-en") {
            e.music = kMusicLayoutXmas;
        }
    }
    for (auto& e : p) {
        // State per tick and every displayed faithful frame match the
        // original executable (docs/accuracy/oracle.md).
        if (e.id == "classic-en-1993") e.verified_gameplay = true;
        if (e.id == "beta-cosmonaut2") e.prerelease_demo = true;
        if (e.id == "demo-de") e.demo = {3, 15, "ORDER_GE.LZS"};
        if (e.id == "sony-en") e.demo = {3, 3, "ORDER.LZS"};
        if (e.id == "sony-de") e.demo = {3, 3, "ORDER_GE.LZS"};
    }
    p.push_back(profile("compatible", "SkyRoads", "Unknown version", "", 0, F::Custom,
                        "", 30, {},
                        {"Data set not in the fingerprint table; played with the classic rules"}));
    return p;
}

bool is_game_data(const std::string& name) {
    const auto dot = name.rfind('.');
    const std::string ext = dot == std::string::npos ? "" : name.substr(dot);
    return ext == ".LZS" || ext == ".SND" || ext == ".DAT" || ext == ".REC";
}

} // namespace

std::string world_picture(const std::string& profile_id, int slot) {
    if (slot < 0 || slot > 9) return {};
    static const char* const kFrench[10] = {"Xw0", "Xw1", "F2", "E4", "E0", "E2", "E6", "E9", "F8", "F9"};
    static const char* const kXmas[10] = {"Xw0", "Xw1", "E4", "E9", "E5", "E8", "E6", "F8", "F2", "F9"};
    if (profile_id == "classic-fr") return kFrench[slot];
    if (profile_id == "xmas-en" || profile_id == "xmas-de") return kXmas[slot];
    if (profile_id == "classic-en-1993" || profile_id == "classic-en" || profile_id == "classic-de" ||
        profile_id == "demo-de" || profile_id == "sony-en" || profile_id == "sony-de") {
        return "E" + std::to_string(slot);
    }
    // The beta's worlds are its own, but for World 5: the 1993 picture.
    if (profile_id == "beta-cosmonaut2") return slot == 4 ? std::string("E4") : "B" + std::to_string(slot);
    return {};
}

const std::vector<EditionProfile>& builtin_edition_profiles() {
    static const std::vector<EditionProfile> profiles = make_profiles();
    return profiles;
}

const EditionProfile* find_edition_profile(const std::string& id) {
    for (const auto& p : builtin_edition_profiles()) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

const std::vector<std::string>& required_game_files() {
    static const std::vector<std::string> files = [] {
        std::vector<std::string> f = {
            "ROADS.LZS", "TREKDAT.LZS", "CARS.LZS", "DASHBRD.LZS",
            "INTRO.LZS", "MAINMENU.LZS", "SETMENU.LZS", "HELPMENU.LZS",
            "GOMENU.LZS", "MUZAX.LZS", "ANIM.LZS",
            "DEMO.REC", "SPEED.DAT", "OXY_DISP.DAT", "FUL_DISP.DAT"};
        // WORLD*.LZS are required per present road (validated structurally).
        f.push_back("WORLD0.LZS");
        return f;
    }();
    return files;
}

const std::vector<std::string>& optional_sound_files() {
    static const std::vector<std::string> files = {"SFX.SND", "INTRO.SND"};
    return files;
}

InstallationReport identify_installation(const AssetProvider& provider) {
    InstallationReport report;
    std::map<std::string, std::string> hashes;
    try {
        for (const auto& entry : provider.list()) {
            const auto dot = entry.name.rfind('.');
            const bool exe = dot != std::string::npos && entry.name.substr(dot) == ".EXE";
            if (!is_game_data(entry.name) && !exe) continue;
            std::vector<std::uint8_t> bytes;
            provider.read(entry.name, bytes);
            FileDigest d{entry.name, bytes.size(), sha256_hex(bytes)};
            hashes[d.name] = d.sha256;
            if (exe) {
                if (report.executable.empty() || entry.name == "SKYROADS.EXE") {
                    report.executable = entry.name;
                }
            }
            report.files.push_back(std::move(d));
        }
    } catch (const std::exception& error) {
        report.notes.push_back(std::string("read failure: ") + error.what());
        return report;
    }

    for (const auto& name : required_game_files()) {
        if (!hashes.count(name)) report.missing.push_back(name);
    }

    // Content identity: game data only (not the EXE, not writable CFG), so
    // a renamed, moved, re-zipped or data-only copy keeps its progress.
    Sha256 id;
    for (const auto& f : report.files) {
        if (!is_game_data(f.name)) continue;
        id.update(f.name + ":" + f.sha256 + "\n");
    }
    report.content_id = id.finish_hex();

    if (!report.missing.empty()) {
        report.notes.push_back("missing required files");
        return report;
    }
    for (const auto& name : optional_sound_files()) {
        if (!hashes.count(name)) report.notes.push_back("no " + name + "; played silent");
    }

    // Structural validation through the same decoders the game uses.
    try {
        auto shared = std::shared_ptr<const AssetProvider>(&provider, [](const AssetProvider*) {});
        ProviderAssetReader reader(shared);
        const RoadsArchive roads = RoadsArchive::parse(reader.read_required("ROADS.LZS"));
        report.road_count = 0;
        for (std::size_t i = 0; i < roads.level_count(); ++i) {
            if (!roads.present(i)) continue;
            (void)roads.decode(i);
            if (i > 0) ++report.road_count;
        }
        (void)ProductResources::load(reader);
    } catch (const std::exception& error) {
        report.notes.push_back(std::string("structural validation failed: ") + error.what());
        return report;
    }

    for (const auto& profile : builtin_edition_profiles()) {
        if (profile.fingerprints.empty()) continue;
        bool all = true;
        for (const auto& fp : profile.fingerprints) {
            const auto it = hashes.find(fp.name);
            if (it == hashes.end() || it->second != fp.sha256) {
                all = false;
                break;
            }
        }
        if (all) {
            report.profile = &profile;
            report.compatibility =
                profile.verified_gameplay ? Compatibility::Verified : Compatibility::Known;
            break;
        }
    }
    if (report.profile == nullptr) {
        report.profile = find_edition_profile("compatible");
        report.compatibility = Compatibility::Compatible;
        report.notes.push_back("unrecognized data set; structurally compatible");
    }
    if (report.road_count < kPlayableLevelCount &&
        report.profile->family != EditionFamily::Demo) {
        report.notes.push_back("ROADS.LZS provides " + std::to_string(report.road_count) +
                               " of 30 playable roads");
    }
    return report;
}

bool looks_like_distribution(const std::filesystem::path& folder) {
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) return false;
    bool marker = false;
    for (const auto& e : std::filesystem::directory_iterator(folder, ec)) {
        std::string name;
        try {
            name = normalize_asset_name(e.path().filename().string());
        } catch (const std::invalid_argument&) {
            continue;
        }
        if (name == "PACK.JSON") return false;  // a map pack
        if (name == "ROADS.LZS" || name == "TREKDAT.LZS" || name == "SKYROADS.EXE" || name == "CONVROAD.EXE") {
            marker = true;
        }
    }
    return marker;
}

} // namespace skyroads
