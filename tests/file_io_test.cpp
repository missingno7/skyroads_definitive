// The one way our own files reach the disk (file_io.hpp, file_format.hpp),
// and what settings and road statistics make of files that are damaged,
// from a newer version, or cannot be replaced.
//
//   file_io_test OUT_DIR
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "file_format.hpp"
#include "file_io.hpp"
#include "road_stats.hpp"
#include "settings.hpp"

using namespace skyroads;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

template <typename Action>
std::string error_of(Action action) {
    try {
        action();
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

std::string text_of(const fs::path& file) {
    const auto bytes = read_file(file);
    return {bytes.begin(), bytes.end()};
}

// Nothing but the files a test means to leave: no temporary survives a
// write, whether it worked or not.
bool no_temporaries(const fs::path& dir) {
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        if (e.is_regular_file() && e.path().extension() == ".tmp") return false;
    }
    return true;
}

void writing(const fs::path& dir) {
    const fs::path file = dir / "new" / "folder" / "a.bin";
    write_file_atomic(file, std::vector<std::uint8_t>{1, 2, 3});
    check(read_file(file) == std::vector<std::uint8_t>{1, 2, 3}, "a new file, its folders made");
    write_file_atomic(file, std::string_view("second"));
    check(text_of(file) == "second", "an existing file is replaced");
    write_file_atomic(file, std::string_view());
    check(fs::exists(file) && fs::file_size(file) == 0, "an empty file is a file");

    check(!read_file_if_exists(dir / "absent.bin"), "no file: nothing");
    check(!error_of([&] { (void)read_file(dir / "absent.bin"); }).empty(), "reading no file is an error");
    // A folder where a file should be exists and cannot be read: an error,
    // not "no file".
    check(!error_of([&] { (void)read_file_if_exists(dir / "new"); }).empty(), "unreadable is not missing");
}

// A replacement that cannot happen leaves what was there.
void failed_replacements(const fs::path& dir) {
    // The file's place is taken by a folder with something in it.
    const fs::path taken = dir / "taken";
    fs::create_directories(taken);
    write_file_atomic(taken / "inside.txt", std::string_view("kept"));
    check(!error_of([&] { write_file_atomic(taken, std::string_view("x")); }).empty(),
          "writing over a folder fails");
    check(fs::is_directory(taken) && text_of(taken / "inside.txt") == "kept", "the folder and its file are untouched");

    // The temporary cannot be made.
    const fs::path file = dir / "valued.txt";
    write_file_atomic(file, std::string_view("valued"));
    fs::create_directories(dir / "valued.txt.tmp");
    check(!error_of([&] { write_file_atomic(file, std::string_view("lost")); }).empty(),
          "a write that cannot start fails");
    check(text_of(file) == "valued", "the file is as it was");
    fs::remove(dir / "valued.txt.tmp");

#if defined(_WIN32)
    // Another program holds the file open (Windows refuses the rename).
    {
        std::ifstream holder(file, std::ios::binary);
        const std::string error = error_of([&] { write_file_atomic(file, std::string_view("lost")); });
        check(error.find("cannot replace") != std::string::npos, "a held file is not replaced: " + error);
    }
    check(text_of(file) == "valued", "the held file is as it was");
#endif
    write_file_atomic(file, std::string_view("replaced"));
    check(text_of(file) == "replaced", "and is replaced once it can be");
    check(no_temporaries(dir), "no temporary file is left behind");
}

void stored_json(const fs::path& dir) {
    const fs::path file = dir / "thing.json";
    StoredJson none = read_stored_json(file, "thing", 1);
    check(none.value.is_object() && none.value.members().empty() && !none.keep_file && none.problem.empty(),
          "no file: an empty object, nothing to say");

    write_file_atomic(file, std::string_view(R"({"format":"thing/1","x":5})"));
    StoredJson good = read_stored_json(file, "thing", 1);
    check(good.value["x"].as_int() == 5 && !good.keep_file && good.problem.empty(), "a sound file");

    const std::string newer = R"({"format":"thing/2","x":6})";
    write_file_atomic(file, std::string_view(newer));
    StoredJson later = read_stored_json(file, "thing", 1);
    check(later.value["x"].as_int() == 6 && later.keep_file && later.problem.find("newer version") != std::string::npos,
          "a newer version: read, to be kept, and said");
    check(text_of(file) == newer && !fs::exists(dir / "thing.json.corrupt"), "a newer file stays where it is");

    for (const char* damaged : {"{\"format\":\"thing/1\",\"x\":", "[1,2,3]", ""}) {
        write_file_atomic(file, std::string_view(damaged));
        StoredJson bad = read_stored_json(file, "thing", 1);
        check(bad.value.is_object() && bad.value.members().empty() && !bad.keep_file,
              std::string("a damaged file reads as none: ") + damaged);
        check(!fs::exists(file) && text_of(dir / "thing.json.corrupt") == damaged,
              std::string("and is kept beside its place: ") + damaged);
        check(bad.problem.find("thing.json.corrupt") != std::string::npos, "the log is told where it went");
    }
}

void settings_file(const fs::path& dir) {
    const fs::path file = dir / "settings.json";
    Settings chosen;
    chosen.crt = 2;
    chosen.music_volume = 40;
    save_settings(file, chosen);
    check(load_settings(file, false) == chosen && load_settings(file, false).load_problem.empty(),
          "settings round trip through the file");

    // Damaged: the defaults, the damaged file kept, and saving works again.
    const std::string damaged = text_of(file).substr(0, 60);
    write_file_atomic(file, std::string_view(damaged));
    Settings fresh = load_settings(file, false);
    check(fresh == default_settings(false) && !fresh.keep_file && !fresh.load_problem.empty(),
          "damaged settings: the defaults, and a note for the log");
    check(text_of(dir / "settings.json.corrupt") == damaged, "the damaged settings are kept");
    fresh.crt = 1;
    save_settings(file, fresh);
    check(load_settings(file, false).crt == 1, "new settings are saved in their place");

    // Newer: read as far as understood, never written over.
    std::string newer = text_of(file);
    newer.replace(newer.find("settings/1"), 10, "settings/7");
    write_file_atomic(file, std::string_view(newer));
    Settings later = load_settings(file, false);
    check(later.keep_file && later.crt == 1, "newer settings: read, to be kept");
    later.crt = 0;
    save_settings(file, later);
    check(text_of(file) == newer, "newer settings are never written over");

    // A save that cannot replace the file says so and loses nothing.
    const fs::path blocked = dir / "blocked" / "settings.json";
    save_settings(blocked, chosen);
    fs::create_directories(dir / "blocked" / "settings.json.tmp");
    Settings changed = chosen;
    changed.music_volume = 10;
    check(!error_of([&] { save_settings(blocked, changed); }).empty(), "a failed settings save is an error");
    check(load_settings(blocked, false) == chosen, "and the saved settings are as they were");
    fs::remove(dir / "blocked" / "settings.json.tmp");
}

void stats_file(const fs::path& dir) {
    const fs::path file = dir / "stats.json";
    {
        RoadStats stats(file);
        stats.record("3", true, 900);
        stats.save();
    }
    const std::string sound = text_of(file);
    const std::string damaged = sound.substr(0, sound.size() / 2);
    write_file_atomic(file, std::string_view(damaged));
    {
        RoadStats stats(file);
        check(stats.road("3").attempts == 0 && !stats.keep_file() && !stats.load_problem().empty(),
              "damaged stats: none, and a note for the log");
        check(text_of(dir / "stats.json.corrupt") == damaged, "the damaged stats are kept");
        stats.record("3", true, 800);
        stats.save();
    }
    check(RoadStats(file).road("3").best_ticks == 800, "new stats are saved in their place");

    // A save that cannot replace the file says so and loses nothing.
    fs::create_directories(dir / "stats.json.tmp");
    {
        RoadStats stats(file);
        stats.record("3", true, 700);
        check(!error_of([&] { stats.save(); }).empty(), "a failed stats save is an error");
    }
    check(RoadStats(file).road("3").best_ticks == 800, "and the saved stats are as they were");
    fs::remove(dir / "stats.json.tmp");
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: file_io_test OUT_DIR\n";
        return 2;
    }
    try {
        const fs::path dir = fs::path(argv[1]) / "file_io_test";
        fs::remove_all(dir);
        fs::create_directories(dir);
        writing(dir / "writing");
        failed_replacements(dir / "failed");
        stored_json(dir / "json");
        settings_file(dir / "settings");
        stats_file(dir / "stats");
        check(no_temporaries(dir), "no temporary file anywhere");
        if (failures) return 1;
        std::cout << "PASS file-io\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL file-io: " << error.what() << '\n';
        return 1;
    }
}
