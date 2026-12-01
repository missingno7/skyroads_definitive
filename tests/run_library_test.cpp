// .srrun encoding and the per-installation run library (no game data
// needed; re-simulation is covered by skyroads-verify ghost-check).
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>

#include "hash.hpp"
#include "run_library.hpp"

using namespace skyroads;

namespace {

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

RunRecord sample(std::uint32_t road, std::uint32_t finish, std::int64_t when) {
    RunRecord r;
    r.road = road;
    r.road_digest = 0x0123456789abcdefull;
    r.recorded_at = when;
    r.engine = "test";
    r.content_id = "abc";
    r.player = "Pilot";
    r.state_hash_version = 2;
    // Clock deltas of 1, repeats (0), a jump and a 16-bit wrap.
    std::uint16_t clock = 65530;
    for (std::uint32_t i = 0; i < finish; ++i) {
        r.ticks.push_back({std::uint8_t((i / 7) % 32), clock});
        clock = std::uint16_t(clock + (i % 50 == 10 ? 0 : i % 90 == 3 ? 5 : 1));
    }
    for (std::uint32_t i = 0; i < finish / kRunCheckpointInterval; ++i) r.checkpoints.push_back(i * 977u);
    r.exit = RunExit::Completed;
    r.finish_ticks = finish;
    r.fuel = 1234;
    r.oxygen = 4321;
    r.final_hash = 0xfeedfacecafebeefull;
    return r;
}

bool same(const RunRecord& a, const RunRecord& b) {
    if (a.ticks.size() != b.ticks.size()) return false;
    for (std::size_t i = 0; i < a.ticks.size(); ++i) {
        if (a.ticks[i].controls != b.ticks[i].controls || a.ticks[i].clock != b.ticks[i].clock) return false;
    }
    return a.road == b.road && a.road_digest == b.road_digest && a.adjust_jumps == b.adjust_jumps &&
           a.recorded_at == b.recorded_at && a.engine == b.engine && a.content_id == b.content_id &&
           a.player == b.player && a.state_hash_version == b.state_hash_version &&
           a.checkpoints == b.checkpoints && a.exit == b.exit && a.crash == b.crash &&
           a.finish_ticks == b.finish_ticks && a.fuel == b.fuel && a.oxygen == b.oxygen &&
           a.final_hash == b.final_hash;
}

bool refused(const std::vector<std::uint8_t>& bytes) {
    try {
        (void)decode_run(bytes);
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    try {
        // Encoding.
        const RunRecord run = sample(7, 1500, 1764600000);
        const std::vector<std::uint8_t> file = encode_run(run);
        check(same(decode_run(file), run), "round trip");
        check(encode_run(decode_run(file)) == file, "stable encoding");
        check(file.size() < 1500, "input is run-length encoded");
        RunRecord empty = sample(1, 0, 0);
        empty.exit = RunExit::Aborted;
        empty.finish_ticks = 0;
        check(same(decode_run(encode_run(empty)), empty), "empty run");
        for (std::size_t at : {std::size_t(3), std::size_t(20), file.size() / 2, file.size() - 1}) {
            std::vector<std::uint8_t> bad = file;
            bad[at] ^= 0x04;
            check(refused(bad), "damaged file refused");
        }
        check(refused(std::vector<std::uint8_t>(file.begin(), file.end() - 9)), "truncated file refused");

        // A chunk from a later version is skipped.
        {
            const std::size_t crc_at = file.size() - 12;
            std::vector<std::uint8_t> later(file.begin(), file.begin() + std::ptrdiff_t(crc_at));
            const std::uint8_t extra[] = {'S', 'N', 'A', 'P', 2, 0, 0, 0, 0xAA, 0xBB};
            later.insert(later.end(), extra, extra + sizeof extra);
            const std::uint32_t crc = crc32(later);
            const std::uint8_t tail[] = {'C', 'R', 'C', ' ', 4, 0, 0, 0, std::uint8_t(crc),
                                         std::uint8_t(crc >> 8), std::uint8_t(crc >> 16),
                                         std::uint8_t(crc >> 24)};
            later.insert(later.end(), tail, tail + sizeof tail);
            check(same(decode_run(later), run), "unknown chunk skipped");
        }

        // Library.
        const std::filesystem::path dir =
            (argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::temp_directory_path()) /
            "run_library_test";
        std::filesystem::remove_all(dir);
        RunLibrary library(dir);
        check(!library.best(7, run.road_digest), "no best yet");
        check(library.offer_best(sample(7, 1500, 1)), "first finish kept");
        check(!library.offer_best(sample(7, 1600, 2)), "slower not kept");
        check(!library.offer_best(sample(7, 1500, 3)), "equal not kept");
        check(library.offer_best(sample(7, 1400, 4)), "faster kept");
        RunRecord crashed = sample(7, 900, 5);
        crashed.exit = RunExit::Crashed;
        crashed.finish_ticks = 0;
        check(!library.offer_best(crashed), "crash never best");
        const auto best = library.best(7, run.road_digest);
        check(best && best->finish_ticks == 1400 && best->recorded_at == 4, "best persists");
        check(!library.best(7, run.road_digest ^ 1), "best is per road version");
        RunRecord edited = sample(7, 2000, 6);
        edited.road_digest ^= 1;
        check(library.offer_best(edited), "edited road starts its own best");
        check(library.best(7, run.road_digest)->finish_ticks == 1400, "old version's best kept");

        for (std::int64_t t = 0; t < 8; ++t) library.add_recent(sample(7, 100, 1764600000 + t * 60));
        library.add_recent(sample(8, 100, 1764600000));
        RunRecord aborted = sample(7, 100, 1764609999);
        aborted.exit = RunExit::Aborted;
        library.add_recent(aborted);
        std::size_t road7 = 0, road8 = 0;
        std::int64_t oldest = INT64_MAX;
        for (const auto& e : std::filesystem::directory_iterator(dir / "replays" / "recent")) {
            const std::string name = e.path().filename().string();
            if (name.rfind("ROAD07-", 0) == 0) {
                ++road7;
                oldest = std::min(oldest, load_run(e.path())->recorded_at);
            }
            if (name.rfind("ROAD08-", 0) == 0) ++road8;
        }
        check(road7 == RunLibrary::kRecentPerRoad && road8 == 1, "recent capped per road");
        check(oldest == 1764600000 + 3 * 60, "oldest recent dropped first");

        const auto a = library.save(run);
        const auto b = library.save(run);
        check(a != b && std::filesystem::exists(a) && std::filesystem::exists(b), "saved runs never overwrite");
        check(same(*load_run(b), run), "saved run loads");
        check(std::filesystem::directory_iterator(dir / "replays" / "best") != std::filesystem::directory_iterator(),
              "best directory");
        for (const auto& e : std::filesystem::recursive_directory_iterator(dir)) {
            check(e.path().extension() != ".tmp", "no temporary files left");
        }
        std::filesystem::remove_all(dir);
        std::cout << "PASS run-library bytes=" << file.size() << " ticks=" << run.ticks.size() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL run-library: " << error.what() << '\n';
        return 1;
    }
}
