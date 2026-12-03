// .srrun encoding and the per-installation run library. No game data is
// needed: the showcase checks run on a synthetic flat road; re-simulation
// against real roads is covered by skyroads-verify ghost-check.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>

#include "hash.hpp"
#include "file_io.hpp"
#include "run_library.hpp"
#include "state_hash.hpp"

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
           a.player == b.player && a.state_hash_version == b.state_hash_version && a.map == b.map &&
           a.checkpoints == b.checkpoints && a.exit == b.exit && a.crash == b.crash &&
           a.finish_ticks == b.finish_ticks && a.fuel == b.fuel && a.oxygen == b.oxygen &&
           a.final_hash == b.final_hash && a.sound_device == b.sound_device &&
           a.sound_silent == b.sound_silent && a.rules_version == b.rules_version && a.pack == b.pack;
}

// A plain road that can be driven to its end at full throttle.
DecodedRoadLevel flat_road(std::size_t rows) {
    DecodedRoadLevel level;
    level.archive_index = 1;
    level.config.gravity = 8;          // typical original values
    level.config.fuel_distance = 200;
    level.config.oxygen_time = 42;
    RoadRow row{};
    row.fill(0x0101);
    level.rows.assign(rows, row);
    return level;
}

// A run simulated the way RunRecorder records it.
RunRecord simulate(const DecodedRoadLevel& level, std::uint32_t max_ticks, std::uint8_t controls,
                   std::int64_t when) {
    GameplayStepper stepper(level, true);
    RunRecord r;
    r.road = 1;
    r.road_digest = road_digest(level);
    r.recorded_at = when;
    r.state_hash_version = kStateHashVersion;
    for (std::uint32_t i = 0; i < max_ticks && !stepper.finished(); ++i) {
        const std::uint16_t clock = std::uint16_t(i + 1);
        stepper.step(unpack_controls(controls), clock);
        r.ticks.push_back({controls, clock});
        if (r.ticks.size() % kRunCheckpointInterval == 0) {
            r.checkpoints.push_back(run_state_hash(stepper.state(), stepper.persistent()));
        }
    }
    r.finish_ticks = stepper.finished() ? stepper.ticks() : 0;
    r.exit = stepper.finished() ? RunExit::Completed : RunExit::Crashed;
    r.fuel = stepper.state().fuel;
    r.oxygen = stepper.state().oxygen;
    r.final_hash = run_state_hash(stepper.state(), stepper.persistent());
    return r;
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
        RunRecord speaker = run;
        speaker.sound_device = GameplaySoundDevice::PcSpeaker;
        speaker.sound_silent = true;
        check(same(decode_run(encode_run(speaker)), speaker), "sound device and sound-off round trip");
        check(!same(decode_run(encode_run(speaker)), run), "the sound device is part of the record");
        for (std::size_t at : {std::size_t(3), std::size_t(20), file.size() / 2, file.size() - 1}) {
            std::vector<std::uint8_t> bad = file;
            bad[at] ^= 0x04;
            check(refused(bad), "damaged file refused");
        }
        check(refused(std::vector<std::uint8_t>(file.begin(), file.end() - 9)), "truncated file refused");

        // Chunks from a later version: an optional one (lower-case id) is
        // skipped, one that changes the run (upper-case id) refuses the file.
        {
            const auto with_chunk = [&](const char* id) {
                const std::size_t crc_at = file.size() - 12;
                std::vector<std::uint8_t> later(file.begin(), file.begin() + std::ptrdiff_t(crc_at));
                const std::uint8_t extra[] = {std::uint8_t(id[0]), std::uint8_t(id[1]), std::uint8_t(id[2]),
                                              std::uint8_t(id[3]), 2, 0, 0, 0, 0xAA, 0xBB};
                later.insert(later.end(), extra, extra + sizeof extra);
                const std::uint32_t crc = crc32(later);
                const std::uint8_t tail[] = {'C', 'R', 'C', ' ', 4, 0, 0, 0, std::uint8_t(crc),
                                             std::uint8_t(crc >> 8), std::uint8_t(crc >> 16),
                                             std::uint8_t(crc >> 24)};
                later.insert(later.end(), tail, tail + sizeof tail);
                return later;
            };
            check(same(decode_run(with_chunk("snap")), run), "an optional chunk is skipped");
            check(refused(with_chunk("SNAP")), "a chunk that changes the run is refused");
            std::vector<std::uint8_t> newer = file;
            newer[8] = 2;  // format version 2
            check(refused(newer), "a newer format version is refused");
            // A file claiming two hundred million ticks (the count is the
            // first word of the INPT chunk) is refused for its length, before
            // anything is made of it.
            std::vector<std::uint8_t> endless = file;
            const std::uint8_t inpt[4] = {'I', 'N', 'P', 'T'};
            const auto at_inpt = std::search(endless.begin(), endless.end(), inpt, inpt + 4);
            check(at_inpt != endless.end(), "the run has its input chunk");
            const std::uint32_t claimed = 200000000u;
            for (int i = 0; i < 4; ++i) at_inpt[8 + i] = std::uint8_t(claimed >> (8 * i));
            std::string why;
            try {
                (void)decode_run(endless);
            } catch (const std::exception& error) {
                why = error.what();
            }
            check(why.find("too long") != std::string::npos, ("an endless run is refused: " + why).c_str());
        }

        // Library.
        const std::filesystem::path dir =
            (argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::temp_directory_path()) /
            "run_library_test";
        std::filesystem::remove_all(dir);
        RunLibrary library(dir);
        check(!library.best(road_slot(7), run.road_digest), "no best yet");
        check(library.offer_best(sample(7, 1500, 1)), "first finish kept");
        check(!library.offer_best(sample(7, 1600, 2)), "slower not kept");
        check(!library.offer_best(sample(7, 1500, 3)), "equal not kept");
        check(library.offer_best(sample(7, 1400, 4)), "faster kept");
        RunRecord crashed = sample(7, 900, 5);
        crashed.exit = RunExit::Crashed;
        crashed.finish_ticks = 0;
        check(!library.offer_best(crashed), "crash never best");
        const auto best = library.best(road_slot(7), run.road_digest);
        check(best && best->finish_ticks == 1400 && best->recorded_at == 4, "best persists");
        check(!library.best(road_slot(7), run.road_digest ^ 1), "best is per road version");
        RunRecord edited = sample(7, 2000, 6);
        edited.road_digest ^= 1;
        check(library.offer_best(edited), "edited road starts its own best");
        check(library.best(road_slot(7), run.road_digest)->finish_ticks == 1400, "old version's best kept");

        // A stored best that cannot be used is never simply written over.
        {
            const RunRecord first = sample(9, 1500, 1);
            const std::filesystem::path file = library.best_path(road_slot(9), first.road_digest);
            check(library.offer_best(first), "a best to damage");
            std::vector<std::uint8_t> bytes = read_file(file);
            // From a later version of the format: it stays, whatever is offered.
            std::vector<std::uint8_t> newer = bytes;
            newer[8] = std::uint8_t(newer[8] + 1);
            write_file_atomic(file, newer);
            check(!library.offer_best(sample(9, 1000, 2)) && read_file(file) == newer,
                  "a best of a newer version is never written over");
            // Damaged: kept beside the new best.
            bytes.resize(bytes.size() / 2);
            write_file_atomic(file, bytes);
            check(library.offer_best(sample(9, 1700, 3)), "a damaged best gives way to a new one");
            std::filesystem::path aside = file;
            aside += ".corrupt";
            check(read_file(aside) == bytes, "and is kept beside it");
            check(library.best(road_slot(9), first.road_digest)->finish_ticks == 1700, "the new best is stored");
        }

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

        // The replay browser's listing, renaming and deleting.
        {
            const auto runs7 = library.list(road_slot(7));
            // 2 bests (two road versions), 2 saved, 5 recent.
            check(runs7.size() == 9, "every run of the road listed");
            check(runs7[0].kind == RunFile::Kind::Best && runs7[1].kind == RunFile::Kind::Best &&
                      runs7[2].kind == RunFile::Kind::Saved && runs7[4].kind == RunFile::Kind::Recent,
                  "bests, then saved, then recent");
            check(runs7[0].run.recorded_at == 6 && runs7[1].run.recorded_at == 4, "newest first");
            check(runs7[4].run.recorded_at > runs7[5].run.recorded_at, "recent newest first");
            check(!runs7[2].name.empty() && runs7[4].name.empty(), "saved runs carry their name");
            check(library.list(road_slot(8)).size() == 1 && library.list("M0001").empty(), "per slot");

            const auto renamed = library.rename(a, "My: best/run?");
            check(renamed.filename().string() == "My_ best_run_.srrun" && !std::filesystem::exists(a),
                  "rename cleans the name");
            check(library.rename(b, "My: best/run?").filename().string() == "My_ best_run_ (2).srrun",
                  "rename never overwrites");
            bool refused_rename = false;
            try {
                library.rename(runs7[4].path, "x");
            } catch (const std::runtime_error&) {
                refused_rename = true;
            }
            check(refused_rename, "only saved runs are renamed");

            check(!library.remove(dir / "elsewhere.srrun"), "nothing outside the library is deleted");
            check(!library.remove(dir / "replays" / ".." / ".." / "x.srrun"), "no escaping the library");
            check(library.remove(renamed), "a saved run is deleted");
            check(library.remove(runs7[8].path), "a recent run is deleted");
            check(library.list(road_slot(7)).size() == 7, "deleted runs are gone");
        }
        std::filesystem::remove_all(dir);

        // Which run the road preview shows.
        {
            const DecodedRoadLevel road = flat_road(60);
            const RunRecord finished = simulate(road, 3000, 0x01, 100);
            check(finished.completed(), "flat road completes at full throttle");
            check(check_run(finished, road).ok, "simulated run reproduces");
            RunRecord tampered = finished;
            tampered.ticks[50].controls ^= 0x10;
            check(!check_run(tampered, road).ok, "changed input is detected");

            const std::filesystem::path showroom =
                (argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::temp_directory_path()) /
                "run_library_showcase";
            std::filesystem::remove_all(showroom);
            RunLibrary runs(showroom);
            check(!runs.showcase(road_slot(1), road), "nothing to show");
            runs.add_recent(simulate(road, 90, 0x00, 200));
            runs.add_recent(simulate(road, 120, 0x09, 300));
            check(runs.showcase(road_slot(1), road)->recorded_at == 300, "newest recent run");
            runs.save(simulate(road, 80, 0x05, 400));
            check(runs.showcase(road_slot(1), road)->recorded_at == 400, "newer saved run");
            tampered.recorded_at = 500;
            tampered.exit = RunExit::Crashed;
            tampered.finish_ticks = 0;
            runs.add_recent(tampered);
            check(runs.showcase(road_slot(1), road)->recorded_at == 400, "run that does not reproduce is skipped");
            check(!runs.showcase(road_slot(1), flat_road(61)), "runs of another road version are not shown");
            check(runs.offer_best(finished), "finish becomes best");
            check(runs.showcase(road_slot(1), road)->recorded_at == 100, "best wins over newer runs");
            check(!runs.showcase(road_slot(2), road), "other road");
            RunRecord pack_run = simulate(road, 3000, 0x01, 600);
            pack_run.map = "M0003";
            check(run_slot(pack_run) == "M0003" && run_slot(finished) == "ROAD01", "slots");
            check(same(decode_run(encode_run(pack_run)), pack_run), "map id round trip");
            check(runs.offer_best(pack_run), "a pack map has its own best");
            check(runs.showcase("M0003", road)->recorded_at == 600, "pack map showcase");
            check(runs.showcase(road_slot(1), road)->recorded_at == 100, "game road unchanged");
            std::filesystem::remove_all(showroom);
        }
        std::cout << "PASS run-library bytes=" << file.size() << " ticks=" << run.ticks.size() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL run-library: " << error.what() << '\n';
        return 1;
    }
}
