// SkyRoads Definitive's own file formats against kept sample files
// (tests/data/formats): files written by this version must keep loading in
// later ones, unchanged. And the versioning rule of docs/FORMATS.md: a
// newer version is refused with a clear message and never written over,
// unknown keys survive a rewrite, optional additions are ignored.
//
//   formats_test DATA_DIR OUT_DIR          check
//   formats_test DATA_DIR OUT_DIR --write  (re)write the samples (only for a
//                                          deliberate format change)
//
// The samples are synthetic: no game data.
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "file_format.hpp"
#include "hash.hpp"
#include "library.hpp"
#include "pack.hpp"
#include "replay.hpp"
#include "road_format.hpp"
#include "road_stats.hpp"
#include "settings.hpp"

using namespace skyroads;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

std::vector<std::uint8_t> read_bytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("missing sample " + p.string());
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), {});
}

std::string read_text(const fs::path& p) {
    const auto b = read_bytes(p);
    return std::string(b.begin(), b.end());
}

void write_bytes(const fs::path& p, const std::vector<std::uint8_t>& b) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(b.data()),
                                                                std::streamsize(b.size()));
}

void write_text(const fs::path& p, const std::string& s) { write_bytes(p, std::vector<std::uint8_t>(s.begin(), s.end())); }

template <typename F>
std::string error_of(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

bool says_newer(const std::string& message) { return message.find("newer version") != std::string::npos; }

// ---- runs
RunRecord sample_run() {
    RunRecord r;
    r.road = 3;
    r.map = "M0003";
    r.pack = "0123456789abcdef";
    r.road_digest = 0x1122334455667788ull;
    r.adjust_jumps = true;
    r.sound_device = GameplaySoundDevice::PcSpeaker;
    r.sound_silent = false;
    r.recorded_at = 1796000000;
    r.engine = "SkyRoads Definitive 0.1.0";
    r.content_id = "8cf72739f9cc3c1f";
    r.player = "tester";
    r.state_hash_version = 2;
    r.rules_version = 1;
    for (std::uint16_t t = 0; t < 100; ++t) {
        r.ticks.push_back({std::uint8_t(t < 40 ? 0x01 : t < 70 ? 0x09 : 0x11), std::uint16_t(500 + t)});
    }
    r.checkpoints = {0xAAAA0000BBBB1111ull, 0xCCCC2222DDDD3333ull};
    r.exit = RunExit::Completed;
    r.finish_ticks = 100;
    r.fuel = 120;
    r.oxygen = 90;
    r.final_hash = 0x0F0E0D0C0B0A0908ull;
    return r;
}

struct Chunk {
    std::string id;
    std::vector<std::uint8_t> payload;
};

std::vector<Chunk> chunks_of(const std::vector<std::uint8_t>& file) {
    std::vector<Chunk> out;
    std::size_t at = 12;
    while (at + 8 <= file.size()) {
        Chunk c;
        c.id.assign(reinterpret_cast<const char*>(&file[at]), 4);
        const std::uint32_t n = std::uint32_t(file[at + 4]) | std::uint32_t(file[at + 5]) << 8 |
                                std::uint32_t(file[at + 6]) << 16 | std::uint32_t(file[at + 7]) << 24;
        c.payload.assign(file.begin() + std::ptrdiff_t(at + 8), file.begin() + std::ptrdiff_t(at + 8 + n));
        out.push_back(c);
        at += 8 + n;
    }
    return out;
}

// A run file from chunks (the CRC chunk recomputed).
std::vector<std::uint8_t> file_of(const std::vector<std::uint8_t>& header, const std::vector<Chunk>& chunks) {
    std::vector<std::uint8_t> out(header.begin(), header.begin() + 12);
    for (const Chunk& c : chunks) {
        if (c.id == "CRC ") continue;
        out.insert(out.end(), c.id.begin(), c.id.end());
        const std::uint32_t n = std::uint32_t(c.payload.size());
        for (int k = 0; k < 4; ++k) out.push_back(std::uint8_t(n >> (8 * k)));
        out.insert(out.end(), c.payload.begin(), c.payload.end());
    }
    const std::uint32_t crc = crc32(out);
    const std::uint8_t tail[] = {'C', 'R', 'C', ' ', 4, 0, 0, 0, std::uint8_t(crc), std::uint8_t(crc >> 8),
                                 std::uint8_t(crc >> 16), std::uint8_t(crc >> 24)};
    out.insert(out.end(), tail, tail + sizeof tail);
    return out;
}

// The sample as a build before the rules version and pack id wrote it:
// HEAD without its last two fields (u16, and an empty string's one byte).
std::vector<std::uint8_t> before_rules(const std::vector<std::uint8_t>& file) {
    auto chunks = chunks_of(file);
    for (Chunk& c : chunks) {
        if (c.id == "HEAD") c.payload.resize(c.payload.size() - 3);
    }
    return file_of(file, chunks);
}

bool same_run(const RunRecord& a, const RunRecord& b) {
    if (a.ticks.size() != b.ticks.size()) return false;
    for (std::size_t i = 0; i < a.ticks.size(); ++i) {
        if (a.ticks[i].controls != b.ticks[i].controls || a.ticks[i].clock != b.ticks[i].clock) return false;
    }
    return a.road == b.road && a.map == b.map && a.pack == b.pack && a.road_digest == b.road_digest &&
           a.adjust_jumps == b.adjust_jumps && a.sound_device == b.sound_device &&
           a.sound_silent == b.sound_silent && a.recorded_at == b.recorded_at && a.engine == b.engine &&
           a.content_id == b.content_id && a.player == b.player &&
           a.state_hash_version == b.state_hash_version && a.rules_version == b.rules_version &&
           a.checkpoints == b.checkpoints && a.exit == b.exit && a.finish_ticks == b.finish_ticks &&
           a.fuel == b.fuel && a.oxygen == b.oxygen && a.final_hash == b.final_hash;
}

void runs(const fs::path& data, bool write) {
    const fs::path file = data / "run-v1.srrun";
    if (write) {
        RunRecord older = sample_run();
        older.pack.clear();
        write_bytes(file, encode_run(sample_run()));
        write_bytes(data / "run-v1-before-rules.srrun", before_rules(encode_run(older)));
        return;
    }
    const auto bytes = read_bytes(file);
    const RunRecord r = decode_run(bytes);
    check(same_run(r, sample_run()), "run sample: every field as written");
    check(encode_run(r) == bytes, "run sample: written again byte for byte");

    const RunRecord older = decode_run(read_bytes(data / "run-v1-before-rules.srrun"));
    check(older.rules_version == 1 && older.pack.empty() && older.map == "M0003" && older.ticks.size() == 100,
          "a run from before the rules version: rules 1, no pack id");

    auto newer = bytes;
    newer[8] = 2;
    check(says_newer(error_of([&] { decode_run(newer); })), "a newer run format: 'newer version'");
    auto chunks = chunks_of(bytes);
    chunks.insert(chunks.end() - 1, Chunk{"seek", {1, 2, 3}});
    check(same_run(decode_run(file_of(bytes, chunks)), sample_run()), "an optional chunk is skipped");
    chunks.insert(chunks.end() - 1, Chunk{"STRT", {40, 0}});
    check(says_newer(error_of([&] { decode_run(file_of(bytes, chunks)); })),
          "a chunk that changes the run: 'newer version'");
    RunRecord rules = sample_run();
    rules.rules_version = kGameplayRulesVersion + 1;
    check(says_newer(error_of([&] { decode_run(encode_run(rules)); })), "newer gameplay rules: 'newer version'");
}

// ---- settings
void settings(const fs::path& data, const fs::path& out, bool write) {
    const fs::path file = data / "settings-v1.json";
    if (write) {
        Settings s;
        s.presentation = ProductPresentationMode::FaithfulIndexed;
        s.crt = 1;
        s.music_volume = 70;
        std::string text = settings_to_json(s);
        // A key from a later version, to be kept.
        text.insert(text.rfind('}'), ",\"future_option\":{\"level\":3}");
        write_text(file, text);
        return;
    }
    const std::string text = read_text(file);
    const Settings s = settings_from_json(text);
    check(s.presentation == ProductPresentationMode::FaithfulIndexed && s.crt == 1 && s.music_volume == 70 &&
              !s.keep_file,
          "settings sample: values read");
    const std::string again = settings_to_json(s);
    check(again.find("\"future_option\"") != std::string::npos && again.find("\"level\"") != std::string::npos,
          "settings: a key from a later version survives a save");

    std::string newer = text;
    newer.replace(newer.find("settings/1"), 10, "settings/2");
    const Settings n = settings_from_json(newer);
    check(n.keep_file && n.crt == 1, "settings of a newer format: read, marked");
    const fs::path saved = out / "settings-newer.json";
    fs::remove(saved);
    save_settings(saved, n);
    check(!fs::exists(saved), "settings of a newer format are never written over");
}

// ---- packs
RoadDocument sample_road() {
    RoadDocument d;
    d.config.gravity = 8;
    d.config.fuel_distance = 200;
    d.config.oxygen_time = 120;
    for (std::size_t i = 0; i < d.palette.size(); ++i) {
        d.palette[i] = {std::uint8_t(i % 64), std::uint8_t((i * 3) % 64), std::uint8_t((i * 7) % 64)};
    }
    for (int r = 0; r < 40; ++r) {
        RoadRow row{};
        for (std::size_t l = 0; l < row.size(); ++l) row[l] = std::uint16_t(r % 9 == 4 && l == 3 ? 0x0201 : 0x0001);
        d.rows.push_back(row);
    }
    return d;
}

void packs(const fs::path& data, const fs::path& out, bool write) {
    const fs::path folder = data / "pack-v1";
    if (write) {
        fs::remove_all(folder);
        fs::create_directories(folder);
        write_bytes(folder / "M0001.RO", write_ro(sample_road()));
        write_text(folder / "PACK.JSON", R"({
  "format": "skyroads-pack/1",
  "written_by": "SkyRoads Definitive 0.1.0",
  "requires": ["definitive-limits"],
  "id": "0123456789abcdef",
  "name": "Sample Pack",
  "author": "tests",
  "description": "A synthetic pack.",
  "version": "1.0",
  "base_edition": "classic-en",
  "homepage": "a key from a later version",
  "maps": [
    {"id": "M0001", "name": "First", "section": "Easy", "file": "M0001.RO",
     "look": {"world": 2, "music": 4}, "definitive_only": true, "par_ticks": 1234}
  ]
}
)");
        return;
    }
    const Pack p = Pack::load(folder);
    check(p.details.id == "0123456789abcdef" && p.maps.size() == 1 && p.maps[0].definitive_only &&
              p.maps[0].look.world == 2 && p.maps[0].road.rows.size() == 40,
          "pack sample: read");
    const std::string manifest = p.manifest_json();
    check(manifest.find("\"homepage\"") != std::string::npos, "pack: a top-level key from a later version is kept");
    check(manifest.find("\"par_ticks\"") != std::string::npos, "pack: a map key from a later version is kept");
    check(manifest.find("\"music\"") != std::string::npos, "pack: a look key from a later version is kept");
    check(manifest.find("\"definitive-limits\"") != std::string::npos, "pack: requires what its maps need");
    check(manifest.find("\"written_by\"") != std::string::npos, "pack: records its writer");

    // Refused as a newer version's: a newer format, an unknown feature,
    // another road format.
    const auto variant = [&](const std::string& name, const std::string& from, const std::string& to) {
        const fs::path dir = out / name;
        fs::remove_all(dir);
        fs::create_directories(dir);
        fs::copy_file(folder / "M0001.RO", dir / "M0001.RO");
        std::string text = read_text(folder / "PACK.JSON");
        text.replace(text.find(from), from.size(), to);
        write_text(dir / "PACK.JSON", text);
        return error_of([&] { (void)Pack::load(dir); });
    };
    check(says_newer(variant("pack-newer", "skyroads-pack/1", "skyroads-pack/2")), "a newer pack format: 'newer version'");
    check(says_newer(variant("pack-feature", "\"definitive-limits\"", "\"definitive-limits\", \"wide-roads\"")),
          "a pack requiring an unknown feature: 'newer version'");
    check(says_newer(variant("pack-road", "\"file\": \"M0001.RO\"", "\"file\": \"M0001.SRR\"")),
          "a pack with another road format: 'newer version'");

    // Ids and file names become file and folder names: only plain ones are
    // read (letters, digits, '_', '-'; no path, no drive, no device name).
    const auto refused_with = [&](const std::string& name, const std::string& from, const std::string& to) {
        return !variant(name, from, to).empty();
    };
    check(refused_with("pack-id-path", "0123456789abcdef", "../../escaped"), "a pack id with a path is refused");
    check(refused_with("pack-id-drive", "0123456789abcdef", "C:evil"), "a pack id with a drive is refused");
    check(refused_with("pack-id-device", "0123456789abcdef", "NUL"), "a pack id that is a device is refused");
    check(refused_with("map-id-path", "\"id\": \"M0001\", ", "\"id\": \"../AB\", "),
          "a map id with a path is refused");
    check(refused_with("map-id-colon", "\"id\": \"M0001\", ", "\"id\": \"AB:CD\", "),
          "a map id with a colon is refused");
    check(refused_with("map-picture", "\"world\": 2", "\"world\": 2, \"image\": \"PACK.JSON\""),
          "a picture that is not a .PNG is refused");
    check(refused_with("maps-object", "\"maps\": [", "\"maps\": {\"a\": ["), "maps that are not a list are refused");
    check(!refused_with("map-id-plain", "\"id\": \"M0001\", ", "\"id\": \"my_map-1\", "),
          "a plain map id of its own is fine");
}

// ---- stats
void stats(const fs::path& data, const fs::path& out, bool write) {
    const fs::path file = data / "stats-v1.json";
    if (write) {
        write_text(file, R"({"format":"skyroads-road-stats/1","written_by":"SkyRoads Definitive 0.1.0","tick_rate_hz":36.004284852142426,"roads":{"1":{"attempts":5,"completions":2,"best_ticks":400,"last_ticks":420},"M0002":{"attempts":3,"completions":1,"best_ticks":700,"last_ticks":700,"road_digest":"1122334455667788","medal":"gold"}},"profile":"a key from a later version"}
)");
        return;
    }
    const fs::path copy = out / "stats.json";
    fs::copy_file(file, copy, fs::copy_options::overwrite_existing);
    RoadStats s(copy);
    check(s.road("1").best_ticks == 400 && s.road("1", 0x99).best_ticks == 400,
          "stats: a record with no digest counts for any road");
    check(s.road("M0002", 0x1122334455667788ull).best_ticks == 700, "stats: the same road's record");
    check(s.road("M0002", 0x99).best_ticks == 0, "stats: an edited road has no record yet");
    check(s.record("M0002", true, 800, 0x99) && s.road("M0002", 0x99).attempts == 1 &&
              s.road("M0002", 0x99).best_ticks == 800,
          "stats: an edited road's record starts again (its first finish is a new best)");
    s.save();
    const std::string saved = read_text(copy);
    check(saved.find("\"profile\"") != std::string::npos && saved.find("\"medal\"") == std::string::npos,
          "stats: keys from a later version kept (a restarted record's own go with it)");
    check(saved.find("\"written_by\"") != std::string::npos, "stats: records its writer");

    std::string newer = read_text(file);
    newer.replace(newer.find("stats/1"), 7, "stats/2");
    write_text(copy, newer);
    RoadStats n(copy);
    n.record("1", true, 100);
    n.save();
    check(n.keep_file() && read_text(copy) == newer, "stats of a newer format are never written over");
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: formats_test DATA_DIR OUT_DIR [--write]\n";
        return 2;
    }
    const fs::path data = argv[1];
    const fs::path out = fs::path(argv[2]) / "formats";
    const bool write = argc > 3 && std::strcmp(argv[3], "--write") == 0;
    try {
        fs::create_directories(out);
        check(format_version("skyroads-pack/1", "skyroads-pack") == 1 &&
                  format_version("skyroads-pack/12", "skyroads-pack") == 12 &&
                  format_version("skyroads-packs/1", "skyroads-pack") == 0 &&
                  format_version("skyroads-pack/", "skyroads-pack") == 0,
              "format tags");
        runs(data, write);
        settings(data, out, write);
        packs(data, out, write);
        stats(data, out, write);
        // The folder that keeps a game's or pack's progress is named after
        // its id: always inside the data folder, whatever the id says.
        if (!write) {
            const fs::path root = out / "userdata";
            fs::remove_all(root);
            UserDataStore store(root);
            LibraryEntry plain;
            plain.id = "0123456789abcdef0123";
            check(store.installation_dir(plain) == root / "installations" / "0123456789abcdef",
                  "a data folder: the id's first 16 characters");
            for (const char* id : {"../../escaped", "..", ".", "C:evil", "a/b", "NUL:", "tr ailing "}) {
                LibraryEntry odd;
                odd.pack = true;
                odd.id = id;
                const fs::path dir = store.installation_dir(odd);
                check(dir.parent_path() == root / "pack-data" && dir.filename().string().size() == 16 &&
                          fs::exists(dir / "info.json"),
                      std::string("a data folder for the id '") + id + "' stays in its place");
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    if (write) {
        std::cout << "samples written to " << data.string() << '\n';
        return 0;
    }
    if (failures) return 1;
    std::cout << "PASS formats\n";
    return 0;
}
