// Tests for src/assets/asset_provider.hpp.
//
// usage:
//   asset_provider_test unit FIXTURE.zip SCRATCH-DIR
//       Self-contained: directory provider case-insensitivity, ZIP provider
//       over a CPython-written deflate fixture (tests/data/provider_deflate.zip)
//       and over write_zip_stored output, prefixes, corruption.
//   asset_provider_test editions FRENCH-DIR FRENCH.zip GAME-DIR
//       Real distributions: the zipped French release (entries under
//       "SKYROADS/") must be byte-identical to the extracted directory copy.
//       GAME-DIR (SKYROADS_TEST_GAME_DIR) gets a case-insensitive lookup
//       check. Exits 77 (skip) when the French distributions are absent.
#include "asset_provider.hpp"
#include "hash.hpp"
#include "file_io.hpp"
#include "edition.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

namespace {

int failures = 0;
int checks = 0;

void check(bool condition, const std::string& message) {
    ++checks;
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

template <typename Exception>
void check_throws(const std::function<void()>& action,
                  const std::string& message) {
    ++checks;
    try {
        action();
    } catch (const Exception&) {
        return;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << message << " (wrong exception: "
                  << error.what() << ")\n";
        ++failures;
        return;
    }
    std::cerr << "FAIL: " << message << " (no exception)\n";
    ++failures;
}

Bytes bytes_of(const std::string& text) { return Bytes(text.begin(), text.end()); }

Bytes read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

void write_file(const fs::path& path, const Bytes& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("cannot write " + path.string());
    out.write(reinterpret_cast<const char*>(bytes.data()),
              std::streamsize(bytes.size()));
}

std::vector<std::string> names(const skyroads::AssetProvider& provider) {
    std::vector<std::string> out;
    for (const auto& entry : provider.list()) out.push_back(entry.name);
    return out;
}

// Payloads of tests/data/provider_deflate.zip; must match
// tests/data/make_provider_fixture.py.
Bytes fixture_text() {
    std::string text;
    for (int index = 0; index < 200; ++index) {
        char line[64];
        std::snprintf(line, sizeof line,
                      "SkyRoads deflate fixture line %04d\n", index);
        text += line;
    }
    return bytes_of(text);
}

Bytes fixture_noise() {
    std::uint32_t state = 0x1993;
    Bytes out;
    for (int i = 0; i < 3000; ++i) {
        state = state * 1103515245u + 12345u;
        out.push_back(std::uint8_t((state >> 16) & 0xFF));
    }
    return out;
}

Bytes repeat(const std::string& unit, int count) {
    std::string text;
    for (int i = 0; i < count; ++i) text += unit;
    return bytes_of(text);
}

// ------------------------------------------------------------ name rules

void test_normalize() {
    check(skyroads::normalize_asset_name("roads.lzs") == "ROADS.LZS",
          "normalize uppercases ASCII");
    check(skyroads::normalize_asset_name("World0.Lzs") == "WORLD0.LZS",
          "normalize handles mixed case");
    for (const char* bad : {"", ".", "..", "a/b", "a\\b", "../ROADS.LZS"}) {
        check_throws<std::invalid_argument>(
            [&] { (void)skyroads::normalize_asset_name(bad); },
            std::string("normalize rejects '") + bad + "'");
    }
}

// ------------------------------------------------------ directory provider

void test_directory_provider(const fs::path& scratch) {
    const fs::path dir = scratch / "dir-provider";
    fs::remove_all(dir);
    fs::create_directories(dir / "Nested");
    write_file(dir / "MixedCase.Dat", bytes_of("mixed"));
    write_file(dir / "lower.bin", bytes_of("lower"));
    write_file(dir / "UPPER.LZS", bytes_of("upper"));
    write_file(dir / "Nested" / "INNER.DAT", bytes_of("inner"));

    const auto provider = skyroads::open_directory_provider(dir);
    check(names(*provider) ==
              std::vector<std::string>{"LOWER.BIN", "MIXEDCASE.DAT", "UPPER.LZS"},
          "directory list is sorted, normalized and excludes subdirectories");
    const auto listing = provider->list();
    check(listing.size() == 3 && listing[0].size == 5,
          "directory list reports file sizes");

    Bytes out;
    for (const char* spelling :
         {"MIXEDCASE.DAT", "mixedcase.dat", "MixedCase.Dat", "mIxEdCaSe.DaT"}) {
        check(provider->read(spelling, out) && out == bytes_of("mixed"),
              std::string("directory read is case-insensitive: ") + spelling);
        check(provider->exists(spelling),
              std::string("directory exists is case-insensitive: ") + spelling);
    }
    check(provider->read("LOWER.BIN", out) && out == bytes_of("lower"),
          "directory read finds lowercase on-disk name via uppercase");
    check(provider->read("upper.lzs", out) && out == bytes_of("upper"),
          "directory read finds uppercase on-disk name via lowercase");

    out = bytes_of("stale");
    check(!provider->read("MISSING.DAT", out) && out.empty(),
          "directory read of a missing file returns false and clears output");
    check(!provider->exists("INNER.DAT"),
          "directory provider does not see nested files");
    check_throws<std::invalid_argument>(
        [&] { (void)provider->read("Nested/INNER.DAT", out); },
        "directory read rejects path separators");
    check_throws<std::invalid_argument>(
        [&] { (void)provider->read("../lower.bin", out); },
        "directory read rejects traversal");
    check_throws<std::runtime_error>(
        [&] { (void)provider->read_required("MISSING.DAT"); },
        "read_required throws for missing files");
    check(provider->read_required("lower.bin") == bytes_of("lower"),
          "read_required returns bytes");
    check(provider->describe() == "dir:" + dir.string(),
          "directory describe names the directory");
    check(provider->location() == dir, "directory location");

    check_throws<std::runtime_error>(
        [&] { (void)skyroads::open_directory_provider(dir / "absent"); },
        "opening a missing directory throws");
}

// ---------------------------------------------- ZIP provider: CPython fixture

void test_zip_deflate_fixture(const fs::path& fixture) {
    const std::vector<std::pair<std::string, Bytes>> expected = {
        {"EMPTY.DAT", {}},
        {"NOISE.BIN", fixture_noise()},
        {"STORED.DAT", repeat("stored entry\n", 10)},
        {"TEXT.TXT", fixture_text()},
        {"TINY.DAT", bytes_of("abc")},
    };

    const auto game = skyroads::open_zip_provider(fixture, "GAME/");
    std::vector<std::string> expected_names;
    for (const auto& [name, data] : expected) expected_names.push_back(name);
    check(names(*game) == expected_names,
          "zip prefix lists only direct children, normalized");
    for (const auto& entry : game->list()) {
        for (const auto& [name, data] : expected) {
            if (name == entry.name) {
                check(entry.size == data.size(),
                      "zip list size of " + name);
            }
        }
    }
    Bytes out;
    for (const auto& [name, data] : expected) {
        check(game->read(name, out) && out == data,
              "zip entry bytes match: " + name);
    }
    check(game->read("tiny.DAT", out) && out == bytes_of("abc"),
          "zip read is case-insensitive (lowercase stored name)");
    check(game->read("text.txt", out) && out == fixture_text(),
          "zip read is case-insensitive (uppercase stored name)");
    check(!game->read("HIDDEN.DAT", out) && out.empty(),
          "zip prefix excludes nested subdirectory entries");
    check(!game->read("ROOT.DAT", out), "zip prefix excludes root entries");
    check(game->describe() == "zip:" + fixture.string() + "!/GAME/",
          "zip describe names archive and prefix");
    check(game->location() == fixture, "zip location is the archive");

    const auto lower_prefix = skyroads::open_zip_provider(fixture, "game/");
    check(names(*lower_prefix) == expected_names,
          "zip prefix matching is case-insensitive");

    const auto root = skyroads::open_zip_provider(fixture);
    check(names(*root) == std::vector<std::string>{"ROOT.DAT"},
          "zip root prefix lists only root files");
    check(root->read("root.dat", out) && out == bytes_of("root"),
          "zip root entry bytes");

    const auto nested = skyroads::open_zip_provider(fixture, "GAME/SUB/");
    check(nested->read("hidden.dat", out) && out == bytes_of("nested"),
          "zip nested prefix mounts the subdirectory");

    check(skyroads::zip_directory_prefixes(fixture) ==
              std::vector<std::string>{"", "GAME/", "GAME/SUB/"},
          "zip_directory_prefixes lists every file-bearing prefix");
}

// ------------------------------------------- ZIP provider: write_zip_stored

void test_zip_stored_roundtrip(const fs::path& scratch) {
    const fs::path archive = scratch / "stored.zip";
    fs::remove(archive);
    Bytes binary;
    for (int i = 0; i < 1024; ++i) binary.push_back(std::uint8_t(i * 7));
    const std::vector<std::pair<std::string, Bytes>> files = {
        {"SKYROADS/ROADS.LZS", binary},
        {"SKYROADS/demo.rec", bytes_of("demo")},
        {"SKYROADS/EMPTY.DAT", {}},
        {"SKYROADS/deep/NESTED.DAT", bytes_of("nested")},
        {"README.TXT", bytes_of("readme")},
    };
    skyroads::write_zip_stored(archive, files);
    check(fs::exists(archive) && !fs::exists(archive.string() + ".tmp"),
          "write_zip_stored replaces its temporary file");

    const auto provider = skyroads::open_zip_provider(archive, "SKYROADS/");
    check(names(*provider) ==
              std::vector<std::string>{"DEMO.REC", "EMPTY.DAT", "ROADS.LZS"},
          "stored zip prefix listing");
    Bytes out;
    check(provider->read("roads.lzs", out) && out == binary,
          "stored zip binary entry round-trips");
    check(provider->read("DEMO.REC", out) && out == bytes_of("demo"),
          "stored zip lowercase entry readable by uppercase name");
    check(provider->read("empty.dat", out) && out.empty(),
          "stored zip empty entry");
    check(!provider->exists("NESTED.DAT"), "stored zip nested entry hidden");
    check(skyroads::zip_directory_prefixes(archive) ==
              std::vector<std::string>{"", "SKYROADS/", "SKYROADS/deep/"},
          "stored zip prefixes");

    // Independent decoding of the writer's output: the CRC check inside the
    // provider plus a direct look at the local header.
    const Bytes raw = read_file(archive);
    check(raw.size() > 30 && raw[0] == 'P' && raw[1] == 'K' && raw[2] == 3 &&
              raw[3] == 4 && raw[8] == 0 && raw[9] == 0,
          "write_zip_stored emits a stored local header");

    // Corrupt one payload byte: the provider must reject the entry.
    Bytes corrupt = raw;
    const std::size_t payload = 30 + std::string("SKYROADS/ROADS.LZS").size();
    corrupt[payload + 10] ^= 0xFF;
    const fs::path bad = scratch / "corrupt.zip";
    write_file(bad, corrupt);
    const auto bad_provider = skyroads::open_zip_provider(bad, "SKYROADS/");
    check_throws<std::runtime_error>(
        [&] { (void)bad_provider->read("ROADS.LZS", out); },
        "zip CRC mismatch is rejected");
    check(bad_provider->read("DEMO.REC", out) && out == bytes_of("demo"),
          "undamaged entries of a corrupt archive stay readable");

    const fs::path junk = scratch / "junk.zip";
    write_file(junk, bytes_of("this is not a zip archive at all"));
    check_throws<std::runtime_error>(
        [&] { (void)skyroads::open_zip_provider(junk); },
        "non-zip file is rejected");
    const fs::path tiny = scratch / "tiny.zip";
    write_file(tiny, bytes_of("PK"));
    check_throws<std::runtime_error>(
        [&] { (void)skyroads::open_zip_provider(tiny); },
        "truncated zip is rejected");
    check_throws<std::runtime_error>(
        [&] { (void)skyroads::open_zip_provider(scratch / "absent.zip"); },
        "missing zip is rejected");
}

// A deflated payload altered inside the CPython fixture must fail either the
// inflater or the CRC check, never return wrong bytes.
void test_zip_corrupt_deflate(const fs::path& fixture, const fs::path& scratch) {
    Bytes raw = read_file(fixture);
    const std::string name = "GAME/TEXT.TXT";
    // First entry: local header at 0, data after 30 + name length.
    check(raw.size() > 64 && std::string(raw.begin() + 30,
                                         raw.begin() + 30 + std::ptrdiff_t(name.size())) == name,
          "fixture first entry is GAME/TEXT.TXT");
    raw[30 + name.size() + 40] ^= 0x55;
    const fs::path bad = scratch / "corrupt-deflate.zip";
    write_file(bad, raw);
    const auto provider = skyroads::open_zip_provider(bad, "GAME/");
    Bytes out;
    check_throws<std::runtime_error>(
        [&] { (void)provider->read("TEXT.TXT", out); },
        "corrupted deflate stream is rejected");
}

// ------------------------------------------------ ZIP provider: hostile input

// A one-entry archive written by hand, so that its fields can lie.
Bytes hand_zip(const std::string& name, const Bytes& stored, std::uint16_t method, std::uint16_t flags,
               std::uint32_t declared_size, std::uint32_t crc) {
    Bytes out;
    const auto put16 = [&](unsigned v) { out.push_back(std::uint8_t(v)); out.push_back(std::uint8_t(v >> 8)); };
    const auto put32 = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(std::uint8_t(v >> (8 * i))); };
    put32(0x04034b50u); put16(20); put16(flags); put16(method); put16(0); put16(0x1a21);
    put32(crc); put32(std::uint32_t(stored.size())); put32(declared_size);
    put16(unsigned(name.size())); put16(0);
    out.insert(out.end(), name.begin(), name.end());
    out.insert(out.end(), stored.begin(), stored.end());
    const std::uint32_t directory = std::uint32_t(out.size());
    put32(0x02014b50u); put16(20); put16(20); put16(flags); put16(method); put16(0); put16(0x1a21);
    put32(crc); put32(std::uint32_t(stored.size())); put32(declared_size);
    put16(unsigned(name.size())); put16(0); put16(0); put16(0); put16(0); put32(0); put32(0);
    out.insert(out.end(), name.begin(), name.end());
    const std::uint32_t directory_size = std::uint32_t(out.size()) - directory;
    put32(0x06054b50u); put16(0); put16(0); put16(1); put16(1); put32(directory_size); put32(directory); put16(0);
    return out;
}

void write_bytes(const fs::path& file, const Bytes& bytes) {
    std::ofstream(file, std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

void test_zip_hostile(const fs::path& scratch) {
    Bytes out;
    // A deflate stream (one stored block of 1000 bytes) in an entry that
    // declares 10: refused when the eleventh byte comes, not unpacked first.
    Bytes block(5 + 1000, 0x41);
    const std::uint8_t stored_header[5] = {0x01, 0xE8, 0x03, 0x17, 0xFC};  // final block, 1000 bytes
    std::copy(stored_header, stored_header + 5, block.begin());
    const fs::path lying = scratch / "lying.zip";
    write_bytes(lying, hand_zip("BIG.DAT", block, 8, 0, 10, 0));
    check_throws<std::runtime_error>([&] { (void)skyroads::open_zip_provider(lying)->read("BIG.DAT", out); },
                                     "an entry that unpacks to more than it declares is refused");
    // An entry that declares more than any game file is refused unread.
    const fs::path huge = scratch / "huge.zip";
    write_bytes(huge, hand_zip("HUGE.DAT", block, 8, 0, skyroads::kZipMaxEntryBytes + 1, 0));
    check_throws<std::runtime_error>([&] { (void)skyroads::open_zip_provider(huge)->read("HUGE.DAT", out); },
                                     "an entry declaring too much is refused");
    // An encrypted entry is there, and says why it cannot be read.
    const fs::path locked = scratch / "locked.zip";
    write_bytes(locked, hand_zip("LOCKED.DAT", bytes_of("secret"), 0, 1, 6, skyroads::crc32(bytes_of("secret"))));
    const auto locked_zip = skyroads::open_zip_provider(locked);
    check(locked_zip->exists("LOCKED.DAT"), "an encrypted entry is listed");
    check_throws<std::runtime_error>([&] { (void)locked_zip->read("LOCKED.DAT", out); },
                                     "an encrypted entry is refused, not reported missing");

    // Every folder of an archive from one reading of it.
    const fs::path many = scratch / "folders.zip";
    skyroads::write_zip_stored(many, {{"ROOT.DAT", bytes_of("root")},
                                      {"One/A.DAT", bytes_of("a")},
                                      {"one/B.DAT", bytes_of("b")},
                                      {"Two/Deep/C.DAT", bytes_of("c")}});
    const auto folders = skyroads::open_zip_folders(many);
    check(folders.size() == 3 && folders[0].prefix.empty() && folders[1].prefix == "One/" &&
              folders[2].prefix == "Two/Deep/",
          "folders of an archive, each once, as first spelled");
    check(folders.size() == 3 && names(*folders[1].provider) == std::vector<std::string>{"A.DAT", "B.DAT"} &&
              folders[2].provider->read("c.dat", out) && out == bytes_of("c"),
          "a folder's files, whatever the case of its name");

    // What the plain ZIP format cannot hold is refused when written.
    check_throws<std::runtime_error>(
        [&] { skyroads::write_zip_stored(scratch / "twice.zip", {{"A.DAT", {}}, {"a.dat", {}}}); },
        "the same name twice is not written");
    check(!fs::exists(scratch / "twice.zip"), "and leaves no archive");

#if defined(_WIN32)
    // A file whose name is not Unicode text (half a surrogate pair) is
    // skipped; the folder still mounts.
    const fs::path odd = scratch / "odd-names";
    fs::create_directories(odd);
    write_bytes(odd / "GOOD.DAT", bytes_of("good"));
    const std::wstring unpaired = {L'B', L'A', L'D', wchar_t(0xD800), L'.', L'D', L'A', L'T'};
    write_bytes(odd / fs::path(unpaired), bytes_of("odd"));
    check(skyroads::path_utf8(odd / fs::path(unpaired)).empty(), "such a name has no UTF-8 text");
    const auto mounted = skyroads::open_directory_provider(odd);
    check(names(*mounted) == std::vector<std::string>{"GOOD.DAT"}, "the folder mounts without it");
    // Not left behind: many tools cannot delete a file of such a name.
    fs::remove(odd / fs::path(unpaired));
#endif
}

int run_unit(const fs::path& fixture, const fs::path& scratch) {
    fs::create_directories(scratch);
    test_normalize();
    test_directory_provider(scratch);
    test_zip_deflate_fixture(fixture);
    test_zip_corrupt_deflate(fixture, scratch);
    test_zip_stored_roundtrip(scratch);
    test_zip_hostile(scratch);
    if (failures != 0) {
        std::cerr << failures << " of " << checks
                  << " asset provider check(s) failed\n";
        return 1;
    }
    std::cout << "PASS asset-provider unit checks=" << checks
              << " deflate_fixture=python-zipfile stored_writer=roundtrip\n";
    return 0;
}

// ------------------------------------------------------------ editions

int run_editions(const fs::path& french_dir, const fs::path& french_zip,
                 const fs::path& game_dir) {
    if (!fs::is_directory(french_dir) || !fs::is_regular_file(french_zip)) {
        std::cout << "SKIP: French distributions unavailable ("
                  << french_dir.string() << ", " << french_zip.string()
                  << ")\n";
        return 77;
    }
    const auto dir = skyroads::open_directory_provider(french_dir);
    const auto prefixes = skyroads::zip_directory_prefixes(french_zip);
    bool has_prefix = false;
    for (const auto& prefix : prefixes) has_prefix |= prefix == "SKYROADS/";
    check(has_prefix, "French zip exposes the SKYROADS/ prefix");

    const auto zip = skyroads::open_zip_provider(french_zip, "SKYROADS/");
    const auto dir_list = dir->list();
    const auto zip_list = zip->list();
    check(names(*dir) == names(*zip),
          "French zip and directory expose the same normalized names");
    check(dir_list.size() == 28, "French distribution has its 28 files");
    std::size_t total = 0;
    std::size_t compared = 0;
    for (std::size_t i = 0; i < dir_list.size() && i < zip_list.size(); ++i) {
        check(dir_list[i].size == zip_list[i].size,
              "French size matches for " + dir_list[i].name);
        const Bytes from_dir = dir->read_required(dir_list[i].name);
        const Bytes from_zip = zip->read_required(dir_list[i].name);
        check(from_dir == from_zip,
              "French bytes identical for " + dir_list[i].name);
        check(from_dir.size() == dir_list[i].size,
              "French dir size of " + dir_list[i].name);
        total += from_dir.size();
        ++compared;
    }
    // Lowercase on-disk names are reachable through DOS-style uppercase.
    check(dir->read_required("ROADS.LZS") ==
              read_file(french_dir / "roads.lzs"),
          "French dir uppercase lookup returns the lowercase file");
    const auto lower = skyroads::open_zip_provider(french_zip, "skyroads/");
    check(names(*lower) == names(*zip),
          "French zip prefix is matched case-insensitively");
    check(skyroads::open_zip_provider(french_zip)->list().empty(),
          "French zip root has no files");

    std::size_t game_files = 0;
    if (fs::is_directory(game_dir)) {
        const auto game = skyroads::open_directory_provider(game_dir);
        game_files = game->list().size();
        fs::path on_disk;
        for (const auto& entry : fs::directory_iterator(game_dir)) {
            if (skyroads::normalize_asset_name(
                    entry.path().filename().string()) == "ROADS.LZS") {
                on_disk = entry.path();
            }
        }
        check(!on_disk.empty() &&
                  game->read_required("roads.lzs") == read_file(on_disk),
              "game dir lowercase lookup returns the on-disk file");
        check(game->read_required("Roads.Lzs") ==
                  game->read_required("ROADS.LZS"),
              "game dir mixed-case lookup");
    }

    // The songs each edition's executable plays (docs/accuracy/editions.md 4.1).
    {
        auto layout = [](const char* id) {
            return skyroads::edition_music_layout(skyroads::find_edition_profile(id), 14);
        };
        check(layout("classic-en-1993") == skyroads::kMusicLayout1993 &&
                  layout("classic-de") == skyroads::kMusicLayout1993 &&
                  layout("demo-de") == skyroads::kMusicLayout1993,
              "1993 and German builds: menu song 2, road songs 1..9");
        check(layout("xmas-en") == skyroads::kMusicLayoutXmas &&
                  layout("xmas-de") == skyroads::kMusicLayoutXmas &&
                  layout("classic-fr") == skyroads::kMusicLayoutXmas &&
                  layout("sony-en") == skyroads::kMusicLayoutXmas &&
                  layout("sony-de") == skyroads::kMusicLayoutXmas,
              "Xmas-era builds: menu song 1, road songs 2..13");
        check(layout("beta-cosmonaut2") == skyroads::kMusicLayoutBeta,
              "beta: menu song 1, road songs 2..7");
        check(skyroads::edition_music_layout(skyroads::find_edition_profile("compatible"), 10) ==
                      skyroads::kMusicLayout1993 &&
                  skyroads::edition_music_layout(nullptr, 14) == skyroads::kMusicLayoutXmas,
              "unknown data: the layout of its archive's size");
    }

    if (failures != 0) {
        std::cerr << failures << " of " << checks
                  << " edition provider check(s) failed\n";
        return 1;
    }
    std::cout << "PASS asset-provider editions french_files=" << compared
              << " french_bytes=" << total
              << " game_files=" << game_files
              << " zip_equals_directory=yes\n";
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        if (mode == "unit" && argc == 4) return run_unit(argv[2], argv[3]);
        if (mode == "editions" && argc == 5) {
            return run_editions(argv[2], argv[3], argv[4]);
        }
    } catch (const std::exception& error) {
        std::cerr << "FAIL: unexpected exception: " << error.what() << '\n';
        return 1;
    }
    std::cerr << "usage: asset_provider_test unit FIXTURE.zip SCRATCH-DIR\n"
                 "       asset_provider_test editions FRENCH-DIR FRENCH.zip "
                 "ENGLISH-DIR\n";
    return 2;
}
