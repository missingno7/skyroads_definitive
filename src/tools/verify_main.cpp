// skyroads-verify: gameplay verification harness CLI.
// See docs/accuracy/README.md for formats and src/tools/verify_engine.hpp
// for the drivers.
#include "replay.hpp"
#include "replay_playback.hpp"
#include "road_run.hpp"
#include "verify_engine.hpp"

#include <chrono>
#include <cctype>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <iostream>

using namespace skyroads;
using namespace skyroads::verify;

namespace {

struct Args {
    std::vector<std::string> positional;
    std::map<std::string, std::string> options;
    std::vector<std::string> flags;

    bool has(const std::string& k) const {
        return options.count(k) != 0 ||
               std::find(flags.begin(), flags.end(), k) != flags.end();
    }
    std::string get(const std::string& k, const std::string& fallback = {}) const {
        const auto it = options.find(k);
        return it == options.end() ? fallback : it->second;
    }
    uint64_t number(const std::string& k, uint64_t fallback) const {
        const auto it = options.find(k);
        if (it == options.end()) return fallback;
        std::size_t used = 0;
        const unsigned long long v = std::stoull(it->second, &used, 10);
        if (used != it->second.size()) throw std::invalid_argument(k + " needs an integer");
        return v;
    }
};

const std::vector<std::string> kFlagOptions = {
    "--demo", "--no-adjust-jumps", "--quiet", "--keep-going", "--long", "--verbose"};

Args parse_args(int argc, char** argv, int first) {
    Args a;
    for (int i = first; i < argc; ++i) {
        const std::string s = argv[i];
        if (s.rfind("--", 0) == 0) {
            if (std::find(kFlagOptions.begin(), kFlagOptions.end(), s) != kFlagOptions.end()) {
                a.flags.push_back(s);
            } else {
                if (i + 1 >= argc) throw std::invalid_argument(s + " requires a value");
                a.options[s] = argv[++i];
            }
        } else {
            a.positional.push_back(s);
        }
    }
    return a;
}

std::string hex(uint64_t v) { return state_hash_hex(v); }

std::string summary_line(const std::string& edition, const std::string& road,
                         const std::string& script, const RunSummary& s) {
    std::ostringstream o;
    o << "SKYROADS_VERIFY_V1 edition=" << edition << " road=" << road
      << " script=" << script
      << " frames=" << s.frames << " reads=" << s.reads << " ticks=" << s.ticks
      << " exit=" << s.exit << " crash=" << s.crash << " sfx=" << s.sfx
      << " trace_digest=" << hex(s.trace_digest)
      << " frame_digest=" << hex(s.frame_digest)
      << " final_hash=" << hex(s.final_session_hash);
    if (s.video_digest) o << " video_digest=" << hex(s.video_digest);
    if (s.pixel_digest) o << " pixel_digest=" << hex(s.pixel_digest);
    if (s.scene_digest) o << " scene_digest=" << hex(s.scene_digest);
    return o.str();
}

std::string road_label(const RunConfig& c) {
    if (c.attract) return "0";
    return std::to_string(c.playable_level + 1);
}

// Compares what both drivers can observe.
std::vector<std::string> compare_drivers(const RunSummary& t, const RunSummary& p) {
    std::vector<std::string> d;
    if (t.exit != p.exit) d.push_back("exit " + t.exit + " vs " + p.exit);
    if (t.crash != p.crash) d.push_back("crash differs");
    if (t.frames != p.frames) d.push_back("frames " + std::to_string(t.frames) + " vs " + std::to_string(p.frames));
    if (t.reads != p.reads) d.push_back("reads " + std::to_string(t.reads) + " vs " + std::to_string(p.reads));
    if (t.sfx != p.sfx || t.sfx_digest != p.sfx_digest) d.push_back("sfx stream differs");
    if (t.final_session_hash != p.final_session_hash) d.push_back("final session differs");
    if (t.read_masks != p.read_masks) d.push_back("control reads differ");
    if (t.frame_hashes != p.frame_hashes) {
        std::size_t i = 0;
        while (i < t.frame_hashes.size() && i < p.frame_hashes.size() &&
               t.frame_hashes[i] == p.frame_hashes[i]) ++i;
        d.push_back("displayed frame " + std::to_string(i) + " differs");
    }
    return d;
}

// Compares two TraceDriver runs (determinism / presentation independence).
std::vector<std::string> compare_traces(const RunSummary& a, const RunSummary& b) {
    std::vector<std::string> d;
    if (a.trace_digest != b.trace_digest) {
        std::size_t i = 0;
        while (i < a.tick_events.size() && i < b.tick_events.size() &&
               a.tick_events[i].hash == b.tick_events[i].hash) ++i;
        d.push_back("trace differs (first differing tick " + std::to_string(i) + ")");
    }
    if (a.frame_digest != b.frame_digest) d.push_back("frame digest differs");
    if (a.final_session_hash != b.final_session_hash) d.push_back("final session differs");
    if (a.sfx_digest != b.sfx_digest) d.push_back("sfx differs");
    if (a.frames != b.frames || a.ticks != b.ticks || a.reads != b.reads) d.push_back("counts differ");
    return d;
}

struct Common {
    LoadedEdition edition;
    std::unique_ptr<Engine> engine;
};

Common open_game(const Args& a) {
    const std::string game = a.get("--game");
    if (game.empty()) throw std::invalid_argument("--game <directory> is required");
    Common c;
    c.edition = load_edition(game);
    if (a.has("--edition")) c.edition.id = a.get("--edition");
    c.engine = std::make_unique<Engine>(*c.edition.resources, c.edition.demo);
    return c;
}

InputScript script_from(const Args& a, uint64_t frames) {
    if (a.has("--script")) return InputScript::load(a.get("--script"));
    if (a.has("--random")) return InputScript::random(a.number("--random", 0), frames * 2 + 16);
    return InputScript::pattern(a.get("--pattern", "cruise"), frames + 16);
}

void configure_road(const Args& a, RunConfig& c) {
    if (a.has("--demo")) {
        c.attract = true;
        c.demo = true;
        return;
    }
    const uint64_t road = a.number("--road", 1);
    if (road == 0) {
        c.attract = true;
        return;
    }
    if (road > kPlayableLevelCount) throw std::out_of_range("--road must be 0..30");
    c.playable_level = static_cast<std::size_t>(road - 1);
}

// --sound speaker|sound-blaster (default) and --silent 1: the sound device and
// the game's sound-off option, which decide when a bounce starts its sound.
void configure_sound(const Args& a, RunConfig& c) {
    const std::string device = a.get("--sound", "sound-blaster");
    if (device == "speaker" || device == "pc-speaker") c.sound_device = GameplaySoundDevice::PcSpeaker;
    else if (device == "sound-blaster") c.sound_device = GameplaySoundDevice::SoundBlaster;
    else throw std::invalid_argument("--sound must be speaker or sound-blaster");
    c.sound_silent = a.number("--silent", 0) != 0;
}

// ------------------------------------------------------------ trace

int cmd_trace(const Args& a) {
    Common g = open_game(a);
    RunConfig c;
    configure_road(a, c);
    configure_sound(a, c);
    c.max_frames = a.number("--frames", c.demo ? 4000 : 900);
    c.adjust_jumps = !a.has("--no-adjust-jumps");
    c.video = parse_video_kind(a.get("--video", "digest"));
    c.demo_controller = g.engine->demo();
    if (c.demo && !c.demo_controller) throw std::runtime_error("edition has no DEMO.REC");
    const InputScript script = script_from(a, c.max_frames);
    if (!c.demo) c.script = &script;
    if (a.has("--dump-script")) {
        std::ofstream f(a.get("--dump-script"), std::ios::binary);
        f << script.serialize();
    }
    const std::string driver = a.get("--driver", "trace");
    if (driver != "trace" && driver != "product" && driver != "driven") {
        throw std::invalid_argument("--driver must be trace, product or driven");
    }
    const RunSummary s = driver == "product"  ? g.engine->product(c)
                         : driver == "driven" ? g.engine->driven(c)
                                              : g.engine->trace(c);
    const std::string script_name = c.demo ? "DEMO.REC" : script.name;
    if (a.has("--out")) {
        std::ofstream f(a.get("--out"), std::ios::binary);
        if (!f) throw std::runtime_error("cannot write " + a.get("--out"));
        std::ostringstream h;
        h << "{\"format\":\"SKYROADS_TRACE_V1\",\"state_hash_version\":" << kStateHashVersion
          << ",\"edition\":\"" << json_escape(g.edition.id) << "\",\"road\":" << road_label(c)
          << ",\"driver\":\"" << driver
          << "\",\"video\":\"" << video_kind_name(c.video) << "\",\"script\":\""
          << json_escape(script_name) << "\",\"script_digest\":\""
          << hex(c.demo ? 0 : script.digest()) << "\",\"adjust_jumps\":"
          << (c.adjust_jumps ? "true" : "false") << ",\"max_frames\":" << c.max_frames
          << "}";
        write_trace_jsonl(f, h.str(), s);
    }
    std::cout << summary_line(g.edition.id, road_label(c), script_name, s) << '\n';
    for (const std::string& f : s.invariant_failures) std::cout << "INVARIANT " << f << '\n';
    return s.invariant_failures.empty() ? 0 : 1;
}

// ------------------------------------------------------------ cross-check

int cmd_cross_check(const Args& a) {
    Common g = open_game(a);
    const uint64_t frames = a.number("--frames", 600);
    int failures = 0, runs = 0;
    const std::vector<std::string> patterns = {"idle", "cruise", "slalom", "jump"};
    for (std::size_t road = 0; road < kPlayableLevelCount; ++road) {
        if (!g.engine->road_present(road_archive_index_for_playable(road))) continue;
        for (const std::string& pattern : patterns) {
            const InputScript script = InputScript::pattern(pattern, frames + 16);
            RunConfig c;
            c.playable_level = road;
            c.max_frames = frames;
            c.script = &script;
            c.keep_events = false;
            const auto diffs = compare_drivers(g.engine->trace(c), g.engine->product(c));
            ++runs;
            if (!diffs.empty()) {
                ++failures;
                std::cout << "MISMATCH road=" << road + 1
                          << " pattern=" << pattern << ": " << diffs.front() << '\n';
            }
        }
        // A tick-indexed random script exercises the per-tick read index.
        const InputScript random = InputScript::random(road + 1, frames * 2 + 16);
        RunConfig c;
        c.playable_level = road;
        c.max_frames = frames;
        c.script = &random;
        c.keep_events = false;
        const auto diffs = compare_drivers(g.engine->trace(c), g.engine->product(c));
        ++runs;
        if (!diffs.empty()) {
            ++failures;
            std::cout << "MISMATCH road=" << road + 1
                      << " random=" << road + 1 << ": " << diffs.front() << '\n';
        }
    }
    if (g.engine->demo()) {
        RunConfig c;
        c.attract = true;
        c.demo = true;
        c.demo_controller = g.engine->demo();
        c.max_frames = 4000;
        c.keep_events = false;
        const auto diffs = compare_drivers(g.engine->trace(c), g.engine->product(c));
        ++runs;
        if (!diffs.empty()) {
            ++failures;
            std::cout << "MISMATCH demo: " << diffs.front() << '\n';
        }
    }
    std::cout << (failures ? "FAIL" : "PASS") << " verify-cross-check edition=" << g.edition.id
              << " runs=" << runs << " mismatches=" << failures << '\n';
    return failures ? 1 : 0;
}

// ------------------------------------------------------------ fuzz

// Records real product runs tick by tick, round-trips them through the
// .srrun format and replays them through the native GameplayStepper:
// replays and ghosts must reproduce the run exactly.
class RecordingObserver final : public ProductTickObserver {
public:
    struct Entry {
        InputActions controls;
        uint16_t clock = 0;
        GameplayState state;
        GameplayPersistent persistent;
        bool road_end = false;
    };
    void on_tick(const InputActions& controls, uint16_t clock, const GameplayTickResult& r) override {
        entries.push_back({controls, clock, r.state, r.persistent, r.exit == GameplayTickExit::RoadEnd});
        if (also != nullptr) also->on_tick(controls, clock, r);
    }
    std::vector<Entry> entries;
    ProductTickObserver* also = nullptr;
};

bool same_persistent(const GameplayPersistent& a, const GameplayPersistent& b) {
    return a.jump_adjusted == b.jump_adjusted && a.jumping == b.jumping &&
           a.jump_start_height == b.jump_start_height && a.on_ground == b.on_ground &&
           a.slippery == b.slippery && a.sticky == b.sticky && a.sink_distance == b.sink_distance &&
           a.previous_target_height == b.previous_target_height;
}

// RoadRun (native, caller-driven) against run_product_level (the session
// with ProductHost): identical displayed frames, control reads, SFX, exit
// and final session state.
class ScriptControls final : public RoadRunControls {
public:
    ScriptControls(const RunConfig& c, std::vector<uint8_t>& masks) : c_(c), masks_(masks) {}
    const RoadRun* run = nullptr;
    InputActions read(const GameplayState& live) override {
        InputActions a;
        if (c_.demo) {
            a = c_.demo_controller->sample(live.position.x);
        } else {
            const uint64_t index = c_.script && c_.script->unit == ScriptUnit::Tick
                ? run->ticks_before_frame() : ordinal_;
            const uint8_t mask = c_.script ? c_.script->at(index) : 0;
            a = actions_from_mask(mask);
            ++ordinal_;
            masks_.push_back(mask);  // the raw script mask, as the product records it
            return a;
        }
        ++ordinal_;
        masks_.push_back(mask_from_actions(a));
        return a;
    }

private:
    const RunConfig& c_;
    std::vector<uint8_t>& masks_;
    uint64_t ordinal_ = 0;
};

struct RoadRunOutcome {
    std::vector<uint64_t> frame_hashes;
    std::vector<uint8_t> masks;
    uint64_t sfx_digest = 0;
    uint64_t sfx = 0;
    uint64_t session_hash = 0;
    std::string exit;
    uint64_t frames = 0;
};

RoadRunOutcome run_roadrun(const Engine& engine, const RunConfig& c) {
    RoadRunOutcome o;
    const std::size_t archive = c.attract ? 0u : road_archive_index_for_playable(c.playable_level);
    RoadRunConfig rc;
    rc.adjust_jumps = c.adjust_jumps;
    rc.device = c.demo ? GameplayControlDevice::Demo : GameplayControlDevice::Keyboard;
    rc.sound = GameplaySoundGate(c.sound_device, c.sound_silent);
    RoadRun run(engine.resources().roads().decode(archive), rc);
    ScriptControls controls(c, o.masks);
    controls.run = &run;
    TraceAudio audio;
    RoadRunFrame f;
    while (run.frame(controls, run.displayed_frames() >= c.max_frames, f)) {
        if (f.displayed) o.frame_hashes.push_back(gameplay_state_hash(f.state));
        audio.advance_by(f.clock_ticks);
        for (const auto& e : f.sfx) audio.emit_sfx(e);
    }
    o.sfx_digest = audio.digest();
    o.sfx = audio.events;
    o.session_hash = session_state_hash(run.session());
    o.exit = exit_name(run.result().exit);
    o.frames = run.displayed_frames();
    return o;
}

int cmd_roadrun_check(const Args& a) {
    Common g = open_game(a);
    const uint64_t seeds = a.number("--seeds", 2);
    const uint64_t frames = a.number("--frames", 700);
    uint64_t runs = 0, compared_frames = 0;
    int failures = 0;
    std::map<std::string, uint64_t> exits;
    auto compare = [&](const RunConfig& c, const std::string& label) {
        const RunSummary product = g.engine->product(c);
        const RoadRunOutcome native = run_roadrun(*g.engine, c);
        // The shell path: every adapter call (DigestVideo), frame, read,
        // sound and the final state against run_product_level.
        RunConfig digest = c;
        digest.video = VideoKind::Digest;
        const RunSummary product_calls = g.engine->product(digest);
        const RunSummary driven = g.engine->driven(digest);
        std::string why;
        if (driven.video_digest != product_calls.video_digest) why = "driver adapter calls";
        else if (driven.frame_hashes != product_calls.frame_hashes) why = "driver frames";
        else if (driven.read_masks != product_calls.read_masks) why = "driver control reads";
        else if (driven.sfx_digest != product_calls.sfx_digest) why = "driver sfx";
        else if (driven.final_session_hash != product_calls.final_session_hash) why = "driver final session";
        else if (driven.ticks != product_calls.ticks) why = "driver audio ticks";
        else if (product.frame_hashes != native.frame_hashes) why = "displayed frames";
        else if (product.read_masks != native.masks) why = "control reads";
        else if (product.sfx_digest != native.sfx_digest) why = "sfx";
        else if (product.final_session_hash != native.session_hash) why = "final session";
        else if (product.exit != native.exit) why = "exit";
        if (!why.empty()) {
            ++failures;
            std::size_t at = 0;
            while (at < product.frame_hashes.size() && at < native.frame_hashes.size() &&
                   product.frame_hashes[at] == native.frame_hashes[at]) ++at;
            std::size_t m = 0;
            while (m < product.read_masks.size() && m < native.masks.size() &&
                   product.read_masks[m] == native.masks[m]) ++m;
            std::cout << "  masks: product=" << product.read_masks.size() << " native=" << native.masks.size()
                      << " first-diff=" << m;
            if (m < product.read_masks.size() && m < native.masks.size())
                std::cout << " product_mask=" << int(product.read_masks[m])
                          << " native_mask=" << int(native.masks[m]) << " unit="
                          << (c.script && c.script->unit == ScriptUnit::Tick ? "tick" : "frame");
            std::cout << '\n';
            std::cout << "FAIL roadrun differs (" << why << ") " << label
                      << " first-frame-diff=" << at << " product_frames=" << product.frame_hashes.size()
                      << " native_frames=" << native.frame_hashes.size() << " product_exit=" << product.exit
                      << " native_exit=" << native.exit << '\n';
        }
        ++runs;
        ++exits[native.exit];
        compared_frames += native.frame_hashes.size();
    };
    for (std::size_t road = 0; road < kPlayableLevelCount; ++road) {
        if (!g.engine->road_present(road_archive_index_for_playable(road))) continue;
        std::vector<InputScript> scripts;
        for (const char* p : {"cruise", "slalom", "jump"}) scripts.push_back(InputScript::pattern(p, frames * 2 + 16));
        for (uint64_t seed = 1; seed <= seeds; ++seed) {
            scripts.push_back(InputScript::random(seed * 104729 + road, frames * 2 + 16));
        }
        for (const InputScript& script : scripts) {
            RunConfig c;
            c.playable_level = road;
            c.max_frames = frames;
            c.script = &script;
            c.video = VideoKind::Null;
            compare(c, "road=" + std::to_string(road + 1) + " script=" + script.name);
        }
    }
    if (g.engine->demo() != nullptr) {
        RunConfig c;
        c.attract = true;
        c.demo = true;
        c.demo_controller = g.engine->demo();
        c.max_frames = 4000;
        c.video = VideoKind::Null;
        compare(c, "DEMO.REC");
    }
    if (failures == 0) {
        std::cout << "PASS verify-roadrun runs=" << runs << " frames=" << compared_frames;
        for (const auto& [exit, n] : exits) std::cout << ' ' << exit << '=' << n;
        std::cout << '\n';
        return 0;
    }
    return 1;
}

int cmd_ghost_check(const Args& a) {
    Common g = open_game(a);
    const uint64_t seeds = a.number("--seeds", 2);
    const uint64_t frames = a.number("--frames", 600);
    uint64_t runs = 0, ticks = 0, completions = 0, bytes = 0;
    int failures = 0;
    // One recorded run: the file round trip, check_run, then tick by tick
    // against what the product computed.
    auto verify = [&](const RecordingObserver& rec, const RunRecorder& recorder,
                      const DecodedRoadLevel& level, bool adjust_jumps, const std::string& what) {
        const std::vector<uint8_t> file = encode_run(recorder.record());
        bytes += file.size();
        const RunRecord loaded = decode_run(file);
        if (encode_run(loaded) != file) {
            ++failures;
            std::cout << "FAIL run file does not round-trip " << what << '\n';
            return;
        }
        const RunCheck check = check_run(loaded, level);
        if (!check.ok) {
            ++failures;
            std::cout << "FAIL check_run " << what << ": " << check.problem << " at tick " << check.tick << '\n';
            return;
        }
        GameplayStepper stepper(level, adjust_jumps);
        for (std::size_t i = 0; i < loaded.ticks.size(); ++i) {
            stepper.step(unpack_controls(loaded.ticks[i].controls), loaded.ticks[i].clock);
            const auto& e = rec.entries[i];
            if (gameplay_state_hash(stepper.state()) != gameplay_state_hash(e.state) ||
                !same_persistent(stepper.persistent(), e.persistent) ||
                stepper.finished() != e.road_end) {
                ++failures;
                std::cout << "FAIL replay diverges " << what << " tick=" << i << '\n';
                return;
            }
        }
        completions += loaded.completed() ? 1 : 0;
        ticks += loaded.ticks.size();
        ++runs;
    };
    bool tamper_checked = false;
    for (std::size_t road = 0; road < kPlayableLevelCount; ++road) {
        const std::size_t archive = road_archive_index_for_playable(road);
        if (!g.engine->road_present(archive)) continue;
        const DecodedRoadLevel level = g.engine->resources().roads().decode(archive);
        std::vector<InputScript> scripts;
        for (const char* p : {"cruise", "slalom", "jump"}) scripts.push_back(InputScript::pattern(p, frames * 2 + 16));
        for (uint64_t seed = 1; seed <= seeds; ++seed) {
            scripts.push_back(InputScript::random(seed * 7919 + road, frames * 2 + 16));
        }
        for (const InputScript& script : scripts) {
            RunConfig c;
            c.playable_level = road;
            c.max_frames = frames;
            c.script = &script;
            c.video = VideoKind::Null;
            RunRecorder recorder(uint32_t(road + 1), level, c.adjust_jumps, g.edition.id);
            RecordingObserver rec;
            rec.also = &recorder;
            c.observer = &rec;
            const RunSummary summary = g.engine->product(c);
            recorder.finish(summary.session_result);
            verify(rec, recorder, level, c.adjust_jumps, "road=" + std::to_string(road + 1));

            // A damaged file is refused, and a run is refused on another road.
            if (!tamper_checked && recorder.record().ticks.size() > 100) {
                tamper_checked = true;
                std::vector<uint8_t> file = encode_run(recorder.record());
                file[file.size() / 2] ^= 0x10;
                bool refused = false;
                try {
                    (void)decode_run(file);
                } catch (const std::exception&) {
                    refused = true;
                }
                RunRecord other = recorder.record();
                other.road_digest ^= 1;
                if (!refused || check_run(other, level).ok) {
                    ++failures;
                    std::cout << "FAIL damaged or foreign run accepted\n";
                }
            }
        }
    }
    // DEMO.REC drives the attract road to its end: a completed run.
    if (g.engine->demo() != nullptr) {
        RunConfig c;
        c.attract = true;
        c.demo = true;
        c.demo_controller = g.engine->demo();
        c.max_frames = 4000;
        c.video = VideoKind::Null;
        const DecodedRoadLevel level = g.engine->resources().roads().decode(0);
        RunRecorder recorder(1, level, c.adjust_jumps, g.edition.id);
        RecordingObserver rec;
        rec.also = &recorder;
        c.observer = &rec;
        const RunSummary summary = g.engine->product(c);
        recorder.finish(summary.session_result);
        verify(rec, recorder, level, c.adjust_jumps, "DEMO.REC");
    }
    if (failures == 0) {
        std::cout << "PASS verify-ghost runs=" << runs << " ticks=" << ticks
                  << " completed=" << completions << " bytes=" << bytes << '\n';
        return 0;
    }
    return 1;
}

int cmd_fuzz(const Args& a) {
    Common g = open_game(a);
    const bool long_mode = a.has("--long");
    const uint64_t seeds = a.number("--seeds", long_mode ? 64 : 2);
    const uint64_t base = a.number("--seed-base", 1);
    const uint64_t frames = a.number("--frames", long_mode ? 2400 : 500);
    std::vector<VideoKind> videos = {VideoKind::Digest, VideoKind::Faithful, VideoKind::Scene,
                                     VideoKind::SceneWide, VideoKind::SceneNoInterp};
    if (a.has("--videos")) {
        videos.clear();
        std::istringstream in(a.get("--videos"));
        std::string item;
        while (std::getline(in, item, ',')) videos.push_back(parse_video_kind(item));
    }
    const auto started = std::chrono::steady_clock::now();
    int failures = 0;
    uint64_t runs = 0, ticks = 0;
    std::map<std::string, uint64_t> exits;
    auto report = [&](const std::string& what, const RunConfig& c, uint64_t seed) {
        ++failures;
        std::cout << "FAIL " << what << "\n  repro: skyroads-verify trace --game \"" << g.edition.path.string()
                  << "\" --road " << road_label(c)
                  << " --random " << seed << " --frames " << c.max_frames << " --video "
                  << video_kind_name(c.video) << '\n';
    };
    for (uint64_t seed = base; seed < base + seeds; ++seed) {
        for (std::size_t road = 0; road < kPlayableLevelCount; ++road) {
            if (!g.engine->road_present(road_archive_index_for_playable(road))) continue;
            const uint64_t script_seed = seed * 1000 + road;
            const InputScript script = InputScript::random(script_seed, frames * 2 + 16);
            RunConfig c;
            c.playable_level = road;
            c.max_frames = frames;
            c.script = &script;
            c.video = VideoKind::Null;
            RunSummary reference;
            try {
                reference = g.engine->trace(c);
                const RunSummary again = g.engine->trace(c);
                runs += 2;
                ticks += reference.ticks * 2;
                ++exits[reference.exit];
                for (const auto& f : reference.invariant_failures)
                    report("invariant " + f, c, script_seed);
                const auto d = compare_traces(reference, again);
                if (!d.empty()) report("nondeterminism: " + d.front(), c, script_seed);
                for (VideoKind v : videos) {
                    RunConfig cv = c;
                    cv.video = v;
                    const RunSummary other = g.engine->trace(cv);
                    ++runs;
                    const auto dv = compare_traces(reference, other);
                    if (!dv.empty())
                        report(std::string("presentation coupling (") + video_kind_name(v) + "): " + dv.front(), cv, script_seed);
                }
                RunConfig cp = c;
                cp.keep_events = false;
                const auto dp = compare_drivers(reference, g.engine->product(cp));
                ++runs;
                if (!dp.empty()) report("product/trace driver mismatch: " + dp.front(), c, script_seed);
            } catch (const std::exception& error) {
                report(std::string("exception: ") + error.what(), c, script_seed);
            }
        }
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::cout << (failures ? "FAIL" : "PASS") << " verify-fuzz edition=" << g.edition.id
              << " seeds=" << seeds << " frames=" << frames << " runs=" << runs
              << " ticks=" << ticks << " failures=" << failures;
    for (const auto& [k, v] : exits) std::cout << " exit_" << k << '=' << v;
    std::cout << " seconds=" << static_cast<int>(seconds + 0.5) << '\n';
    return failures ? 1 : 0;
}

// ------------------------------------------------------------ golden

struct GoldenRow {
    std::string key;
    std::string value;
};

std::vector<GoldenRow> golden_rows(Engine& engine) {
    std::vector<GoldenRow> rows;
    const uint64_t frames = 900;
    for (const std::string pattern : {"cruise", "slalom", "jump"}) {
        const InputScript script = InputScript::pattern(pattern, frames + 16);
        for (std::size_t road = 0; road < kPlayableLevelCount; ++road) {
            char label[64];
            std::snprintf(label, sizeof label, "%s road=%02zu", pattern.c_str(), road + 1);
            if (!engine.road_present(road_archive_index_for_playable(road))) {
                rows.push_back({label, "absent"});
                continue;
            }
            RunConfig c;
            c.playable_level = road;
            c.max_frames = frames;
            c.script = &script;
            c.keep_events = false;
            const RunSummary t = engine.trace(c);
            const RunSummary p = engine.product(c);
            const auto d = compare_drivers(t, p);
            std::ostringstream v;
            v << "frames=" << t.frames << " reads=" << t.reads << " ticks=" << t.ticks
              << " exit=" << t.exit << " crash=" << t.crash << " sfx=" << t.sfx
              << " trace=" << hex(t.trace_digest) << " frame=" << hex(t.frame_digest)
              << " final=" << hex(t.final_session_hash);
            if (!d.empty()) v << " DRIVER_MISMATCH";
            rows.push_back({label, v.str()});
        }
    }
    if (engine.demo()) {
        RunConfig c;
        c.attract = true;
        c.demo = true;
        c.demo_controller = engine.demo();
        c.max_frames = 4000;
        c.keep_events = false;
        const RunSummary t = engine.trace(c);
        std::ostringstream v;
        v << "frames=" << t.frames << " reads=" << t.reads << " ticks=" << t.ticks
          << " exit=" << t.exit << " crash=" << t.crash << " sfx=" << t.sfx
          << " trace=" << hex(t.trace_digest) << " frame=" << hex(t.frame_digest)
          << " final=" << hex(t.final_session_hash);
        if (!compare_drivers(t, engine.product(c)).empty()) v << " DRIVER_MISMATCH";
        rows.push_back({"demo road=00", v.str()});
    }
    return rows;
}

int cmd_golden(const Args& a) {
    Common g = open_game(a);
    const std::vector<GoldenRow> rows = golden_rows(*g.engine);
    const std::string header = "SKYROADS_GOLDEN_V1 edition=" + g.edition.id +
                               " state_hash_version=" + std::to_string(kStateHashVersion);
    if (a.has("--write")) {
        std::ofstream f(a.get("--write"), std::ios::binary);
        f << "# Golden gameplay trace digests. Regenerate deliberately with:\n"
          << "#   skyroads-verify golden --game games/" << g.edition.id
          << " --write tests/expected/verification_golden_" << g.edition.id << ".txt\n"
          << "# See docs/accuracy/README.md.\n"
          << header << '\n';
        for (const auto& r : rows) f << r.key << ' ' << r.value << '\n';
        std::cout << "WROTE " << rows.size() << " golden rows\n";
        return 0;
    }
    if (!a.has("--check")) throw std::invalid_argument("golden needs --write FILE or --check FILE");
    std::ifstream f(a.get("--check"), std::ios::binary);
    if (!f) throw std::runtime_error("cannot read " + a.get("--check"));
    std::map<std::string, std::string> expected;
    std::string line;
    bool header_ok = false;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("SKYROADS_GOLDEN_V1", 0) == 0) {
            header_ok = line == header;
            if (!header_ok) std::cout << "header differs: expected '" << line << "' got '" << header << "'\n";
            continue;
        }
        const auto road = line.find(" road=");
        const auto space = line.find(' ', road + 1);
        expected[line.substr(0, space)] = space == std::string::npos ? "" : line.substr(space + 1);
    }
    int failures = header_ok ? 0 : 1;
    for (const auto& r : rows) {
        const auto it = expected.find(r.key);
        if (it == expected.end()) {
            ++failures;
            std::cout << "MISSING " << r.key << '\n';
        } else if (it->second != r.value) {
            ++failures;
            std::cout << "DIFF " << r.key << "\n  expected " << it->second << "\n  actual   " << r.value << '\n';
        }
        if (r.value.find("DRIVER_MISMATCH") != std::string::npos) {
            ++failures;
            std::cout << "DRIVER_MISMATCH " << r.key << '\n';
        }
    }
    if (expected.size() != rows.size()) {
        ++failures;
        std::cout << "row count differs: expected " << expected.size() << " got " << rows.size() << '\n';
    }
    std::cout << (failures ? "FAIL" : "PASS") << " verify-golden edition=" << g.edition.id
              << " rows=" << rows.size() << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}

// ------------------------------------------------------------ demo

int cmd_demo(const Args& a) {
    Common g = open_game(a);
    if (!g.engine->demo()) throw std::runtime_error("edition has no DEMO.REC");
    RunConfig c;
    c.attract = true;
    c.demo = true;
    c.demo_controller = g.engine->demo();
    c.max_frames = 4000;
    c.video = VideoKind::Digest;
    const RunSummary trace = g.engine->trace(c);
    const RunSummary product = g.engine->product(c);
    std::cout << summary_line(g.edition.id, "0", "DEMO.REC", trace) << '\n';
    const bool drivers_agree = compare_drivers(trace, product).empty();
    std::cout << "DEMO exit=" << trace.exit
              << " product_equals_trace=" << (drivers_agree ? "yes" : "no") << '\n';
    return drivers_agree && trace.exit == "complete" && trace.invariant_failures.empty() ? 0 : 1;
}

// ------------------------------------------------------------ oracle

// Flat JSON object of integer fields (the compact SKYROADS_ORACLE_TRACE_V1
// lines under tests/expected/oracle/).
// The integer members of one JSON object line, top level only: the raw
// oracle traces nest the state before the tick under "pre", whose keys must
// not replace the state after it.
std::map<std::string, long long> parse_flat_ints(const std::string& line) {
    std::map<std::string, long long> out;
    int depth = 0;
    std::size_t i = 0;
    while (i < line.size()) {
        const char ch = line[i];
        if (ch == '{' || ch == '[') { ++depth; ++i; continue; }
        if (ch == '}' || ch == ']') { --depth; ++i; continue; }
        if (ch != '"') { ++i; continue; }
        const std::size_t end = line.find('"', i + 1);
        if (end == std::string::npos) break;
        std::size_t v = end + 1;
        if (depth == 1 && v < line.size() && line[v] == ':') {
            ++v;
            if (v < line.size() && (line[v] == '-' || std::isdigit(static_cast<unsigned char>(line[v])))) {
                std::size_t used = 0;
                out[line.substr(i + 1, end - i - 1)] = std::stoll(line.substr(v), &used);
                i = v + used;
                continue;
            }
        }
        i = end + 1;
    }
    return out;
}

int cmd_oracle(const Args& a) {
    Common g = open_game(a);
    std::ifstream f(a.get("--oracle"), std::ios::binary);
    if (!f) throw std::runtime_error("cannot read --oracle file");
    std::vector<std::map<std::string, long long>> oracle;
    std::string line;
    while (std::getline(f, line)) {
        if (line.find("\"format\"") != std::string::npos || line.find("\"tick\"") == std::string::npos) continue;
        oracle.push_back(parse_flat_ints(line));
    }
    RunConfig c;
    configure_road(a, c);
    configure_sound(a, c);
    c.max_frames = a.number("--frames", 4000);
    c.demo_controller = g.engine->demo();
    const InputScript script = script_from(a, c.max_frames);
    if (!c.demo) c.script = &script;
    const RunSummary s = g.engine->trace(c);
    uint64_t mismatches = 0;
    std::size_t first = SIZE_MAX;
    const std::size_t common = std::min(oracle.size(), s.tick_events.size());
    for (std::size_t i = 0; i < common; ++i) {
        const auto& o = oracle[i];
        const TickEvent& t = s.tick_events[i];
        const GameplayState& n = t.state;
        const std::vector<std::pair<const char*, long long>> fields = {
            {"x", n.position.x}, {"y", n.position.y}, {"z", t.road_end ? -1 : n.position.z},
            {"vx", n.forward_velocity}, {"fuel", n.fuel}, {"oxygen", n.oxygen},
            {"steering_angle", n.steering_angle}, {"vertical_velocity", n.vertical_velocity},
            {"crash", static_cast<long long>(n.crash)}, {"burning_time", n.burning_time},
            {"clock", t.road_end ? -1 : n.clock}, {"on_ground", t.on_ground},
            // when the trace has it: the start of the latest sound effect
            {"sound_fx_time", n.sound_started_at}};
        for (const auto& [name, value] : fields) {
            if (value == -1 && (std::strcmp(name, "z") == 0 || std::strcmp(name, "clock") == 0)) continue;
            const auto it = o.find(name);
            if (it == o.end()) continue;
            if (it->second != value) {
                if (mismatches < 8)
                    std::cout << "MISMATCH tick=" << i << " field=" << name << " oracle=" << it->second
                              << " native=" << value << '\n';
                ++mismatches;
                first = std::min(first, i);
            }
        }
    }
    const bool ok = mismatches == 0 && oracle.size() == s.tick_events.size();
    std::cout << (ok ? "PASS" : "FAIL") << " verify-oracle edition=" << g.edition.id
              << " road=" << road_label(c)
              << " oracle_ticks=" << oracle.size() << " native_ticks=" << s.tick_events.size()
              << " mismatches=" << mismatches;
    if (first != SIZE_MAX) std::cout << " first_mismatch_tick=" << first;
    std::cout << '\n';
    return ok ? 0 : 1;
}

// ------------------------------------------------------------ coverage

// Greedy lookahead planner: builds a frame-indexed script chunk by chunk,
// keeping the candidate that survives a lookahead (then throttle only) and
// gets furthest. Used only to find scenarios that random input never reaches.
InputScript plan_road(Engine& engine, std::size_t road, uint64_t frames, uint64_t seed,
                      uint8_t base) {
    constexpr std::size_t kChunk = 6;
    constexpr std::size_t kLook = 90;
    std::vector<uint8_t> cands = {base, uint8_t(base | kInLeft), uint8_t(base | kInRight),
                                  uint8_t(base | kInJump), uint8_t(base | kInLeft | kInJump),
                                  uint8_t(base | kInRight | kInJump), 0, kInDown};
    uint64_t rng = seed * 0x9E3779B97F4A7C15ull + road;
    InputScript script;
    script.unit = ScriptUnit::Frame;
    auto simulate = [&](const std::vector<uint8_t>& masks, uint64_t limit, RunSummary& out) {
        InputScript s2;
        s2.unit = ScriptUnit::Frame;
        s2.masks = masks;
        RunConfig c;
        c.playable_level = road - 1;
        c.max_frames = limit;
        c.script = &s2;
        c.video = VideoKind::Null;
        out = engine.trace(c);
    };
    while (script.masks.size() < frames) {
        rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
        const std::size_t rot = rng % cands.size();
        long long best_score = LLONG_MIN;
        uint8_t best = base;
        bool finished = false;
        for (std::size_t k = 0; k < cands.size(); ++k) {
            const uint8_t m = cands[(k + rot) % cands.size()];
            std::vector<uint8_t> trial = script.masks;
            trial.insert(trial.end(), kChunk, m);
            trial.insert(trial.end(), kLook, base);
            RunSummary r;
            simulate(trial, trial.size(), r);
            long long score;
            if (r.exit == "complete") {
                score = LLONG_MAX - 1;
            } else if (r.tick_events.empty()) {
                score = LLONG_MIN + 1;
            } else {
                const GameplayState& st = r.tick_events.back().state;
                const bool alive = st.crash == CrashType::None && st.burning_time == 0;
                score = alive ? (1ll << 40) + st.position.x
                              : static_cast<long long>(r.tick_events.size());
            }
            if (score > best_score) { best_score = score; best = m; }
        }
        script.masks.insert(script.masks.end(), kChunk, best);
        if (best_score == LLONG_MAX - 1) finished = true;
        if (best_score < (1ll << 40) && !finished) break;  // every candidate dies
        if (finished) {
            script.masks.insert(script.masks.end(), kLook, base);
            break;
        }
    }
    return script;
}

// Random frame-indexed runs on every road, each logged with the features it
// exercised (RunFeature). Prints every run and then, per feature, the shortest
// run that has it; --dump DIR writes those scripts (SKYROADS_INPUT_V1) for
// tools/oracle_trace.py --script.
int cmd_coverage(const Args& a) {
    Common g = open_game(a);
    const uint64_t seeds = a.number("--seeds", 40);
    const uint64_t frames = a.number("--frames", 2000);
    const bool verbose = a.has("--verbose");
    struct Found {
        std::size_t road = 0;
        uint64_t seed = 0;
        uint64_t ticks = 0;
        uint32_t features = 0;
    };
    std::vector<Found> runs;
    for (std::size_t road = 1; road <= kPlayableLevelCount; ++road) {
        if (!g.engine->road_present(road_archive_index_for_playable(road - 1))) continue;
        for (uint64_t seed = 0; seed < seeds; ++seed) {
            InputScript script = InputScript::random(seed * 1000 + road, frames + 16);
            script.unit = ScriptUnit::Frame;
            RunConfig c;
            c.playable_level = road - 1;
            c.max_frames = frames;
            c.script = &script;
            c.video = VideoKind::Null;
            c.keep_events = false;
            const RunSummary r = g.engine->trace(c);
            runs.push_back({road, seed, r.ticks, r.features});
            if (verbose)
                std::cout << "run road=" << road << " seed=" << seed << " ticks=" << r.ticks
                          << " exit=" << r.exit << " features=" << feature_names(r.features) << '\n';
        }
    }
    std::vector<InputScript> planned;
    if (a.has("--plan")) {
        for (std::size_t road = 1; road <= kPlayableLevelCount; ++road) {
            if (!g.engine->road_present(road_archive_index_for_playable(road - 1))) continue;
            for (const uint8_t base : {uint8_t(kInUp), uint8_t(0)}) {
                InputScript script = plan_road(*g.engine, road, frames, a.number("--plan", 1), base);
                RunConfig c;
                c.playable_level = road - 1;
                c.max_frames = script.masks.size() + 400;
                c.script = &script;
                c.video = VideoKind::Null;
                c.keep_events = false;
                const RunSummary r = g.engine->trace(c);
                const uint64_t seed = 900000 + road * 10 + (base ? 1 : 0);
                runs.push_back({road, seed, r.ticks, r.features});
                char name[64];
                std::snprintf(name, sizeof name, "road%02zu_plan%s", road, base ? "U" : "0");
                script.name = name;
                planned.push_back(script);
                std::cout << "plan road=" << road << " base=" << (base ? "U" : "-") << " ticks=" << r.ticks
                          << " exit=" << r.exit << " features=" << feature_names(r.features) << std::endl;
            }
        }
    }
    std::vector<const Found*> chosen;
    for (unsigned bit = 0; bit < 32; ++bit) {
        const Found* best = nullptr;
        for (const Found& f : runs)
            if ((f.features & (1u << bit)) && (best == nullptr || f.ticks < best->ticks)) best = &f;
        if (best == nullptr) continue;
        std::cout << "feature " << feature_names(1u << bit) << ": road=" << best->road
                  << " seed=" << best->seed << " ticks=" << best->ticks << '\n';
        if (std::find(chosen.begin(), chosen.end(), best) == chosen.end()) chosen.push_back(best);
    }
    if (a.has("--dump")) {
        const std::filesystem::path dir = a.get("--dump");
        std::filesystem::create_directories(dir);
        for (const Found* f : chosen) {
            if (f->seed >= 900000) {
                const bool up = f->seed % 10 == 1;
                char name[64];
                std::snprintf(name, sizeof name, "road%02zu_plan%s", f->road, up ? "U" : "0");
                for (InputScript script : planned)
                    if (script.name == name) {
                        script.name = std::string(name) + " " + feature_names(f->features);
                        std::ofstream out(dir / (std::string(name) + ".input.txt"), std::ios::binary);
                        out << script.serialize();
                    }
                continue;
            }
            InputScript script = InputScript::random(f->seed * 1000 + f->road, frames + 16);
            script.unit = ScriptUnit::Frame;
            char name[64];
            std::snprintf(name, sizeof name, "road%02zu_seed%03llu", f->road,
                          static_cast<unsigned long long>(f->seed));
            script.name = std::string(name) + " " + feature_names(f->features);
            std::ofstream out(dir / (std::string(name) + ".input.txt"), std::ios::binary);
            out << script.serialize();
        }
    }
    uint32_t all = 0;
    for (const Found& f : runs) all |= f.features;
    std::cout << "PASS coverage runs=" << runs.size() << " chosen=" << chosen.size()
              << " features=" << feature_names(all) << '\n';
    return 0;
}

// ------------------------------------------------------------ frames

// One displayed mode 13h frame: 64000 palette indices and the DAC as 768
// six-bit components (the oracle harness's .vga dumps).
struct VgaFrame {
    std::vector<uint8_t> pixels;
    std::array<uint8_t, 768> dac{};
};

uint64_t fnv64(const uint8_t* p, std::size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

std::string hex64(uint64_t v) {
    char b[17];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v));
    return b;
}

// The original's frames of session 1, in order (s1_f00000.vga, ...).
std::vector<VgaFrame> read_oracle_frames(const std::filesystem::path& dir) {
    std::vector<VgaFrame> out;
    for (std::size_t f = 0;; ++f) {
        char name[32];
        std::snprintf(name, sizeof name, "s1_f%05zu.vga", f);
        std::ifstream in(dir / name, std::ios::binary);
        if (!in) break;
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (bytes.size() != kFaithfulPixels + 768) throw std::runtime_error(std::string("bad frame ") + name);
        VgaFrame v;
        v.pixels.assign(bytes.begin(), bytes.begin() + kFaithfulPixels);
        std::copy(bytes.begin() + kFaithfulPixels, bytes.end(), v.dac.begin());
        out.push_back(std::move(v));
    }
    if (out.empty()) throw std::runtime_error("no s1_f*.vga frames in " + dir.string());
    return out;
}

void write_ppm(const std::filesystem::path& path, const VgaFrame& f, const std::vector<uint8_t>* mark = nullptr) {
    std::ofstream o(path, std::ios::binary);
    o << "P6\n320 200\n255\n";
    for (std::size_t i = 0; i < kFaithfulPixels; ++i) {
        const uint8_t* c = &f.dac[f.pixels[i] * 3u];
        if (mark != nullptr && (*mark)[i]) {
            o.put(char(255)); o.put(0); o.put(char(255));
        } else {
            o.put(char(c[0] << 2 | c[0] >> 4)); o.put(char(c[1] << 2 | c[1] >> 4)); o.put(char(c[2] << 2 | c[2] >> 4));
        }
    }
}

// Faithful-mode frames against the original's, pixel for pixel. The
// reference is either the oracle's frame dumps (--oracle-frames DIR, from
// `tools/oracle_trace.py SCENARIO --frames`) or a committed list of their
// hashes (--check FILE; --write FILE makes one from the dumps). Game
// pictures stay out of the repository: only hashes are committed.
// The faithful frames the replay player shows for a scripted run: the run is
// recorded through the product driver, then played back with the player's
// own ReplayPlayback and show_view_state, a tick at a time from `seek`.
std::vector<VgaFrame> replay_faithful_frames(Common& g, const RunConfig& base, const InputScript& script,
                                             uint64_t seek) {
    const std::size_t archive = road_archive_index_for_playable(base.playable_level);
    const std::size_t world = product_world_for_level(base.playable_level);
    const DecodedRoadLevel level = g.engine->resources().roads().decode(archive);
    RunConfig c = base;
    c.script = &script;
    c.video = VideoKind::Null;
    RunRecorder recorder(uint32_t(base.playable_level + 1), level, c.adjust_jumps, g.edition.id);
    c.observer = &recorder;
    const RunSummary summary = g.engine->product(c);
    recorder.finish(summary.session_result);

    const ProductResources& res = g.engine->resources();
    GameplayPicture picture;
    std::vector<VgaFrame> frames;
    auto keep = [&](const FaithfulFrameResult& r) {
        VgaFrame f;
        f.pixels.assign(r.pixels.begin(), r.pixels.end());
        for (std::size_t i = 0; i < 256; ++i) {
            f.dac[i * 3] = r.palette[i].red;
            f.dac[i * 3 + 1] = r.palette[i].green;
            f.dac[i * 3 + 2] = r.palette[i].blue;
        }
        frames.push_back(std::move(f));
    };
    struct View {
        GameplayPicture& picture;
        std::function<void(const FaithfulFrameResult&)> keep;
        void draw_opening_ship(const GameplayOpeningShip& o) { (void)picture.render_opening(o); }
        void redraw_whole_next() { picture.redraw_whole_next(); }
        void advance_dashboard(const GameplayState& state) { picture.advance_dashboard(state); }
        void draw_gameplay_frame(const GameplayState& state, bool sticky) {
            keep(picture.render_state(state, sticky));
        }
    } view{picture, keep};
    auto begin = [&]() {
        frames.clear();
        picture.begin_level(base.playable_level, world, level, res.trek(), res.visuals(),
                            res.visuals().palette(level.palette, world));
    };
    ReplayPlayback playback(recorder.record(), level);
    playback.set_paused(true);
    if (seek != 0) playback.seek(double(seek));
    for (;;) {
        playback.sync([&](const GameplayState& state, bool sticky, bool fresh, ReplayFrame frame) {
            show_view_state(view, begin, state, sticky, fresh, frame);
        });
        if (playback.at_end()) break;
        playback.step(1);
    }
    return frames;
}

int cmd_frames(const Args& a) {
    Common g = open_game(a);
    RunConfig c;
    configure_road(a, c);
    configure_sound(a, c);
    c.max_frames = a.number("--frames", 4000);
    c.demo_controller = g.engine->demo();
    if (c.demo && !c.demo_controller) throw std::runtime_error("edition has no DEMO.REC");
    const InputScript script = script_from(a, c.max_frames);
    if (!c.demo) c.script = &script;
    c.video = VideoKind::Faithful;
    std::vector<VgaFrame> native;
    c.on_faithful_frame = [&](const IndexedFrame& px, const GameplayPalette& pal) {
        VgaFrame f;
        f.pixels.assign(px.begin(), px.end());
        for (std::size_t i = 0; i < 256; ++i) {
            f.dac[i * 3] = pal[i].red;
            f.dac[i * 3 + 1] = pal[i].green;
            f.dac[i * 3 + 2] = pal[i].blue;
        }
        native.push_back(std::move(f));
    };
    // --replay T: the replay player's frames instead, from tick T (0: from the
    // start); compared with the original's frames from T on.
    std::size_t skip = 0;
    if (a.has("--replay")) {
        if (c.demo || c.attract) throw std::invalid_argument("--replay needs --road 1..30");
        skip = static_cast<std::size_t>(a.number("--replay", 0));
        native = replay_faithful_frames(g, c, script, skip);
    } else {
        (void)g.engine->trace(c);
    }

    const std::string header = "SKYROADS_FRAMES_V1 edition=" + g.edition.id + " road=" + road_label(c);
    if (a.has("--write")) {
        const std::vector<VgaFrame> oracle = read_oracle_frames(a.get("--oracle-frames"));
        std::ofstream f(a.get("--write"), std::ios::binary);
        f << "# Hashes (FNV-1a 64) of the original's displayed frames: frame, the 64000\n"
          << "# palette indices, the 768 six-bit DAC bytes. See docs/accuracy/oracle.md.\n"
          << header << '\n';
        for (std::size_t i = 0; i < oracle.size(); ++i)
            f << i << ' ' << hex64(fnv64(oracle[i].pixels.data(), kFaithfulPixels)) << ' '
              << hex64(fnv64(oracle[i].dac.data(), 768)) << '\n';
        std::cout << "WROTE " << oracle.size() << " frame hashes\n";
        return 0;
    }

    // Reference hashes, and the pictures when they are at hand.
    std::vector<std::pair<uint64_t, uint64_t>> want;
    std::vector<VgaFrame> oracle;
    if (a.has("--oracle-frames")) {
        oracle = read_oracle_frames(a.get("--oracle-frames"));
        for (const VgaFrame& f : oracle)
            want.emplace_back(fnv64(f.pixels.data(), kFaithfulPixels), fnv64(f.dac.data(), 768));
    } else if (a.has("--check")) {
        std::ifstream f(a.get("--check"), std::ios::binary);
        if (!f) throw std::runtime_error("cannot read " + a.get("--check"));
        std::string line;
        bool header_ok = false;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            if (line.rfind("SKYROADS_FRAMES_V1", 0) == 0) {
                header_ok = line == header;
                continue;
            }
            std::istringstream in(line);
            std::size_t index = 0;
            std::string px, pal;
            in >> index >> px >> pal;
            want.emplace_back(std::stoull(px, nullptr, 16), std::stoull(pal, nullptr, 16));
        }
        if (!header_ok) throw std::runtime_error("frame hash file is for another game or road");
    } else {
        throw std::invalid_argument("frames needs --oracle-frames DIR or --check FILE");
    }
    if (skip != 0) {
        // A seek to T shows T-1 and T, the two states the view interpolates.
        --skip;
        if (skip > want.size()) throw std::out_of_range("--replay tick is past the run");
        // (the frames passed over before it are not shown)
        want.erase(want.begin(), want.begin() + static_cast<std::ptrdiff_t>(skip));
        if (!oracle.empty()) oracle.erase(oracle.begin(), oracle.begin() + static_cast<std::ptrdiff_t>(skip));
    }
    // The player also shows the state after the last tick, which the run
    // itself never displayed (game_body returns first).
    if (a.has("--replay") && native.size() == want.size() + 1) native.pop_back();

    const std::filesystem::path diff_dir = a.get("--diff-out");
    if (!diff_dir.empty()) std::filesystem::create_directories(diff_dir);
    std::size_t exact = 0, pixel_frames = 0, palette_frames = 0, written = 0;
    std::size_t first_pixel = SIZE_MAX, first_palette = SIZE_MAX;
    const std::size_t common = std::min(want.size(), native.size());
    for (std::size_t i = 0; i < common; ++i) {
        const bool px_ok = fnv64(native[i].pixels.data(), kFaithfulPixels) == want[i].first;
        const bool pal_ok = fnv64(native[i].dac.data(), 768) == want[i].second;
        if (px_ok && pal_ok) { ++exact; continue; }
        if (!px_ok) { ++pixel_frames; first_pixel = std::min(first_pixel, i); }
        if (!pal_ok) { ++palette_frames; first_palette = std::min(first_palette, i); }
        if (oracle.empty()) continue;
        // Where and how much, when the pictures are at hand.
        std::vector<uint8_t> mark(kFaithfulPixels, 0);
        std::size_t n = 0;
        int x0 = 320, y0 = 200, x1 = -1, y1 = -1;
        for (std::size_t p = 0; p < kFaithfulPixels; ++p) {
            const uint8_t* oc = &oracle[i].dac[oracle[i].pixels[p] * 3u];
            const uint8_t* nc = &native[i].dac[native[i].pixels[p] * 3u];
            if (oracle[i].pixels[p] == native[i].pixels[p] && std::equal(oc, oc + 3, nc)) continue;
            mark[p] = 1;
            ++n;
            const int x = int(p % 320), y = int(p / 320);
            x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
        }
        std::size_t dac_diff = 0;
        for (std::size_t k = 0; k < 768; k += 3)
            if (!std::equal(&oracle[i].dac[k], &oracle[i].dac[k] + 3, &native[i].dac[k])) ++dac_diff;
        if (written < 12)
            std::cout << "frame " << i << ": " << n << " pixels differ"
                      << (n ? " in x " + std::to_string(x0) + ".." + std::to_string(x1) + " y " +
                                  std::to_string(y0) + ".." + std::to_string(y1)
                            : std::string())
                      << ", " << dac_diff << " palette entries differ\n";
        if (!diff_dir.empty() && written < 12) {
            const std::string stem = "f" + std::to_string(i);
            write_ppm(diff_dir / (stem + "_original.ppm"), oracle[i]);
            write_ppm(diff_dir / (stem + "_native.ppm"), native[i]);
            write_ppm(diff_dir / (stem + "_diff.ppm"), oracle[i], &mark);
            // The indices too: several palette entries share a colour.
            std::ofstream raw(diff_dir / (stem + "_native.vga"), std::ios::binary);
            raw.write(reinterpret_cast<const char*>(native[i].pixels.data()), std::streamsize(kFaithfulPixels));
            raw.write(reinterpret_cast<const char*>(native[i].dac.data()), 768);
        }
        ++written;
    }
    const bool ok = exact == common && want.size() == native.size();
    std::cout << (ok ? "PASS" : "FAIL") << " verify-frames edition=" << g.edition.id << " road=" << road_label(c)
              << " original_frames=" << want.size() << " native_frames=" << native.size()
              << " exact=" << exact << " pixel_mismatch_frames=" << pixel_frames
              << " palette_mismatch_frames=" << palette_frames;
    if (first_pixel != SIZE_MAX) std::cout << " first_pixel_mismatch=" << first_pixel;
    if (first_palette != SIZE_MAX) std::cout << " first_palette_mismatch=" << first_palette;
    std::cout << '\n';
    return ok ? 0 : 1;
}

// The state after every tick of a saved run (.srrun), one line each.
int cmd_run_dump(const Args& a) {
    Common g = open_game(a);
    const auto run = load_run(a.get("--run"));
    if (!run) throw std::runtime_error("not a readable run: " + a.get("--run"));
    const DecodedRoadLevel level =
        g.engine->resources().roads().decode(road_archive_index_for_playable(std::size_t(run->road - 1)));
    GameplayStepper stepper(level, run->adjust_jumps, run->sound_gate());
    for (std::size_t i = 0; i < run->ticks.size(); ++i) {
        if (!stepper.step(unpack_controls(run->ticks[i].controls), run->ticks[i].clock)) break;
        const GameplayState& st = stepper.state();
        std::cout << i + 1 << ' ' << st.position.x << ' ' << st.position.y << ' ' << st.position.z << ' '
                  << st.forward_velocity << ' ' << unsigned(st.crash) << ' ' << int(run->ticks[i].controls) << "\n";
    }
    return 0;
}

// Records one scripted product run of a road to a .srrun file.
int cmd_record(const Args& a) {
    Common g = open_game(a);
    const uint64_t road = a.number("--road", 1);
    if (road < 1 || road > kPlayableLevelCount) throw std::invalid_argument("--road must be 1..30");
    const std::string out = a.get("--out");
    if (out.empty()) throw std::invalid_argument("--out <file.srrun> is required");
    const uint64_t frames = a.number("--frames", 4000);
    const InputScript script = a.has("--script") ? InputScript::load(a.get("--script"))
        : a.has("--random")
        ? InputScript::random(a.number("--random", 1), frames * 2 + 16)
        : InputScript::pattern(a.get("--pattern", "cruise"), frames * 2 + 16);
    const std::size_t archive = road_archive_index_for_playable(std::size_t(road - 1));
    if (!g.engine->road_present(archive)) throw std::invalid_argument("road not in this game");
    const DecodedRoadLevel level = g.engine->resources().roads().decode(archive);
    RunConfig c;
    c.playable_level = std::size_t(road - 1);
    c.max_frames = frames;
    c.script = &script;
    c.video = VideoKind::Null;
    RunRecorder recorder(uint32_t(road), level, c.adjust_jumps, g.edition.id);
    c.observer = &recorder;
    const RunSummary summary = g.engine->product(c);
    recorder.finish(summary.session_result);
    save_run(out, recorder.record());
    const RunRecord& r = recorder.record();
    std::cout << "PASS record road=" << road << " ticks=" << r.ticks.size() << " exit="
              << (r.completed() ? "completed" : r.exit == RunExit::Crashed ? "crashed" : "aborted")
              << " bytes=" << encode_run(r).size() << '\n';
    return 0;
}

// Checks recorded .srrun files against a game: each must re-simulate to
// its checkpoints, result and final state on the road it names.
int cmd_run_check(const Args& a) {
    Common g = open_game(a);
    std::vector<std::filesystem::path> files;
    const std::filesystem::path target = a.get("--run");
    if (target.empty()) throw std::invalid_argument("--run <file.srrun|directory> is required");
    if (std::filesystem::is_directory(target)) {
        for (const auto& e : std::filesystem::recursive_directory_iterator(target)) {
            if (e.path().extension() == ".srrun") files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
    } else {
        files.push_back(target);
    }
    int failures = 0;
    uint64_t ticks = 0;
    for (const auto& file : files) {
        const std::optional<RunRecord> run = load_run(file);
        if (!run) {
            ++failures;
            std::cout << "FAIL " << file.filename().string() << ": not a readable run\n";
            continue;
        }
        if (run->road < 1 || run->road > kPlayableLevelCount ||
            !g.engine->road_present(road_archive_index_for_playable(run->road - 1))) {
            ++failures;
            std::cout << "FAIL " << file.filename().string() << ": road " << run->road << " not in this game\n";
            continue;
        }
        const RunCheck check = check_run(
            *run, g.engine->resources().roads().decode(road_archive_index_for_playable(run->road - 1)));
        if (!check.ok) {
            ++failures;
            std::cout << "FAIL " << file.filename().string() << ": " << check.problem << " (tick "
                      << check.tick << ")\n";
            continue;
        }
        ticks += run->ticks.size();
        std::cout << "ok   " << file.filename().string() << " road=" << run->road << " ticks="
                  << run->ticks.size() << " exit="
                  << (run->completed() ? "completed" : run->exit == RunExit::Crashed ? "crashed" : "aborted")
                  << '\n';
    }
    if (failures == 0) {
        std::cout << "PASS run-check runs=" << files.size() << " ticks=" << ticks << '\n';
        return 0;
    }
    return 1;
}

void usage() {
    std::cout <<
        "usage: skyroads-verify <command> --game <dir> [options]\n"
        "  trace        one run -> summary line, optional --out trace.jsonl\n"
        "               --road 0..30 | --demo,\n"
        "               --script FILE | --pattern idle|cruise|slalom|jump | --random SEED,\n"
        "               --frames N, --video null|digest|faithful|scene|scene-wide|scene-nointerp|all,\n"
        "               --driver trace|product|driven (driven: as the game runs a road),\n"
        "               --dump-script FILE\n"
        "  cross-check  the script read directly (TraceHost) vs through the input\n"
        "               adapter (ProductHost), all roads\n"
        "  fuzz         --seeds N --frames N [--long] [--videos a,b]\n"
        "  golden       --write FILE | --check FILE\n"
        "  demo         DEMO.REC playback to the road end\n"
        "  ghost-check  recorded runs: .srrun round trip and exact re-simulation\n"
        "  roadrun-check  native RoadRun and the shell driver vs the session\n"
        "  record       --road N --out FILE [--pattern P | --random SEED | --script FILE] [--frames N]\n"
        "  run-check    --run FILE|DIR: check saved .srrun replays against the game\n"
        "  run-dump     --run FILE: a replay's ticks as text\n"
        "  oracle       compare with the original executable\n"
        "  coverage     random runs on every road, logged by feature [--seeds N] [--frames N]\n"
        "               [--dump DIR] [--verbose]\n"
        "  frames       faithful frames vs the original's: --oracle-frames DIR | --check FILE\n"
        "               [--write FILE] [--diff-out DIR] (road/pattern/demo as for oracle)\n"
        "               [--replay T]: the replay player's frames, from tick T\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            usage();
            return 2;
        }
        const std::string command = argv[1];
        if (command == "--help" || command == "-h") {
            usage();
            return 0;
        }
        const Args args = parse_args(argc, argv, 2);
        if (command == "trace") return cmd_trace(args);
        if (command == "cross-check") return cmd_cross_check(args);
        if (command == "fuzz") return cmd_fuzz(args);
        if (command == "ghost-check") return cmd_ghost_check(args);
        if (command == "run-check") return cmd_run_check(args);
        if (command == "record") return cmd_record(args);
        if (command == "roadrun-check") return cmd_roadrun_check(args);
        if (command == "golden") return cmd_golden(args);
        if (command == "demo") return cmd_demo(args);
        if (command == "oracle") return cmd_oracle(args);
        if (command == "coverage") return cmd_coverage(args);
        if (command == "run-dump") return cmd_run_dump(args);
        if (command == "frames") return cmd_frames(args);
        usage();
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "skyroads-verify: " << error.what() << '\n';
        return 1;
    }
}
