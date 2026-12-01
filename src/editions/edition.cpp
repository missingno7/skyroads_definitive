#include "edition.hpp"

#include <algorithm>
#include <exception>
#include <map>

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
std::vector<EditionProfile> make_profiles() {
    std::vector<EditionProfile> p;
    {
        EditionProfile e;
        e.id = "classic-en";
        e.title = "SkyRoads";
        e.edition = "Full release";
        e.version = "1.0";
        e.language = "en";
        e.year = 1993;
        e.family = EditionFamily::Classic;
        e.executable = "SKYROADS.EXE";
        e.fingerprints = {
            {"ROADS.LZS", "19551b52d5a9e87d62ebea5e98a559f3fe76a98947924f85d2787d00f8333d83"},
            {"MAINMENU.LZS", "45b0dbb2866f8b84b0253ca002fab01fba0c53b1f8593b1fb18119e570ae3a07"},
            {"INTRO.LZS", "7e470a538a86323f954748fe1852858fefb1af578ed39aa57b3a002a035d7e75"},
        };
        p.push_back(e);
    }
    {
        EditionProfile e;
        e.id = "classic-fr";
        e.title = "SkyRoads";
        e.edition = "Full release";
        e.version = "1.0";
        e.language = "fr";
        e.year = 1993;
        e.family = EditionFamily::Classic;
        e.executable = "SKYROADS.EXE";
        e.limitations = {"French executable behavior not yet oracle-compared"};
        e.fingerprints = {
            {"ROADS.LZS", "055cfe37be0c8d0e94c2a09b646ceaf9238689abe8da0d49629b534c64adf6ae"},
            {"MAINMENU.LZS", "040cd6df195cad54196e37f75ba19fefd2e2e733ba0225b85df5f614475fa79e"},
            {"INTRO.LZS", "98079b8c132e7d539c17c5ad4c45eadcf7879084e4d135ad5e829474c2b96f46"},
        };
        p.push_back(e);
    }
    {
        EditionProfile e;
        e.id = "classic-de";
        e.title = "SkyRoads";
        e.edition = "Full release";
        e.version = "1.0";
        e.language = "de";
        e.year = 1993;
        e.family = EditionFamily::Classic;
        e.executable = "SKYROADS.EXE";
        e.limitations = {"German executable behavior not yet oracle-compared"};
        e.fingerprints = {
            {"ROADS.LZS", "eae3754bcbf9db20f076e330038d29401b2b5eb400bb148d772edb4ba23442ce"},
            {"MAINMENU.LZS", "2e62c10e2139b0b19f8cf818ac11ff14c784c80718f83f5f9a85a1cf1ce4841c"},
            {"INTRO.LZS", "5de50dc84abc3143d2fc8334933209518d238ba1559d6f8134a24f09d1b99cca"},
        };
        p.push_back(e);
    }
    {
        EditionProfile e;
        e.id = "xmas-en";
        e.title = "SkyRoads Xmas Special";
        e.edition = "Xmas Special";
        e.version = "1.0";
        e.language = "en";
        e.year = 1993;
        e.family = EditionFamily::XmasSpecial;
        e.executable = "SKYXMAS.EXE";
        e.limitations = {"Xmas executable behavior not yet oracle-compared"};
        e.fingerprints = {
            {"ROADS.LZS", "8f8c126c65b1da3ed4ed3a7af1eb987b613221a12762df6056d4b1899a74f362"},
            {"MAINMENU.LZS", "146486d65ac0e3cb9b98076b9f41417a5a4c5e16bf6e340618fd9997e9fa199e"},
            {"INTRO.LZS", "8b13c86dc9a1d249dd9e651c84fda588be869f6543a7381dd924e43213df79ea"},
        };
        p.push_back(e);
    }
    {
        EditionProfile e;
        e.id = "xmas-de";
        e.title = "SkyRoads Xmas Special";
        e.edition = "Xmas Special";
        e.version = "1.0";
        e.language = "de";
        e.year = 1993;
        e.family = EditionFamily::XmasSpecial;
        e.executable = "SKYROADS.EXE";
        e.limitations = {"German Xmas executable behavior not yet oracle-compared"};
        e.fingerprints = {
            {"ROADS.LZS", "8f8c126c65b1da3ed4ed3a7af1eb987b613221a12762df6056d4b1899a74f362"},
            {"MAINMENU.LZS", "2e62c10e2139b0b19f8cf818ac11ff14c784c80718f83f5f9a85a1cf1ce4841c"},
            {"INTRO.LZS", "42b5c5efe7a024d1b5a309a3f08208fcde42478c41a319fc928570f351e477d4"},
        };
        p.push_back(e);
    }
    {
        EditionProfile e;
        e.id = "compatible";
        e.title = "SkyRoads (unrecognized data)";
        e.edition = "Compatible data";
        e.language = "";
        e.family = EditionFamily::Custom;
        e.limitations = {
            "Data set not in the fingerprint table; played with the classic rules"};
        p.push_back(e);
    }
    return p;
}

bool is_game_data(const std::string& name) {
    const auto dot = name.rfind('.');
    const std::string ext = dot == std::string::npos ? "" : name.substr(dot);
    return ext == ".LZS" || ext == ".SND" || ext == ".DAT" || ext == ".REC";
}

} // namespace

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
            "GOMENU.LZS", "MUZAX.LZS", "ANIM.LZS", "SFX.SND", "INTRO.SND",
            "DEMO.REC", "SPEED.DAT", "OXY_DISP.DAT", "FUL_DISP.DAT"};
        for (int i = 0; i < 10; ++i) f.push_back("WORLD" + std::to_string(i) + ".LZS");
        return f;
    }();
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

    // Structural validation through the same decoders the game uses.
    try {
        auto shared = std::shared_ptr<const AssetProvider>(&provider, [](const AssetProvider*) {});
        ProviderAssetReader reader(shared);
        const RoadsArchive roads = RoadsArchive::parse(reader.read_required("ROADS.LZS"));
        for (std::size_t i = 0; i < roads.level_count(); ++i) (void)roads.decode(i);
        report.road_count = roads.level_count() > 0 ? roads.level_count() - 1 : 0;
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
    if (report.road_count < kPlayableLevelCount) {
        report.compatibility = Compatibility::Incomplete;
        report.notes.push_back("ROADS.LZS provides fewer than 30 playable roads");
    }
    return report;
}

} // namespace skyroads
