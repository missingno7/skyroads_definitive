// skyroads-verify: gameplay verification harness CLI.
// See docs/accuracy/README.md for formats and src/tools/verify_engine.hpp
// for the drivers.
#include "ghost.hpp"
#include "road_run.hpp"
#include "verify_engine.hpp"

#include <chrono>
#include <cctype>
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
    "--demo", "--no-adjust-jumps", "--quiet", "--keep-going", "--long"};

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

std::vector<ProductFrameCadence> cadences_from(const Args& a, const std::string& fallback) {
    const std::string v = a.get("--cadence", fallback);
    if (v == "all") return {ProductFrameCadence::Original36, ProductFrameCadence::Forged30};
    return {parse_cadence(v)};
}

std::string hex(uint64_t v) { return state_hash_hex(v); }

std::string summary_line(const std::string& edition, const std::string& road,
                         ProductFrameCadence cadence, const std::string& script,
                         const RunSummary& s) {
    std::ostringstream o;
    o << "SKYROADS_VERIFY_V1 edition=" << edition << " road=" << road
      << " cadence=" << to_string(cadence) << " script=" << script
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

// ------------------------------------------------------------ trace

int cmd_trace(const Args& a) {
    Common g = open_game(a);
    RunConfig c;
    configure_road(a, c);
    c.cadence = parse_cadence(a.get("--cadence", "original36"));
    c.max_frames = a.number("--frames", c.demo ? 4000 : 900);
    c.adjust_jumps = !a.has("--no-adjust-jumps");
    c.video = parse_video_kind(a.get("--video", "digest"));
    c.timer_phase = static_cast<int>(a.number("--timer-phase", 0));
    c.initial_intervals = static_cast<uint32_t>(a.number("--initial-intervals", 1));
    c.demo_indexing = a.get("--demo-indexing", "live") == "bridge" ? DemoIndexing::DisplayBridge
                                                                    : DemoIndexing::Live;
    c.demo_controller = g.engine->demo();
    if (c.demo && !c.demo_controller) throw std::runtime_error("edition has no DEMO.REC");
    const InputScript script = script_from(a, c.max_frames);
    if (!c.demo) c.script = &script;
    if (a.has("--dump-script")) {
        std::ofstream f(a.get("--dump-script"), std::ios::binary);
        f << script.serialize();
    }
    const std::string driver = a.get("--driver", "trace");
    const RunSummary s = driver == "product" ? g.engine->product(c) : g.engine->trace(c);
    const std::string script_name = c.demo ? "DEMO.REC" : script.name;
    if (a.has("--out")) {
        std::ofstream f(a.get("--out"), std::ios::binary);
        if (!f) throw std::runtime_error("cannot write " + a.get("--out"));
        std::ostringstream h;
        h << "{\"format\":\"SKYROADS_TRACE_V1\",\"state_hash_version\":" << kStateHashVersion
          << ",\"edition\":\"" << json_escape(g.edition.id) << "\",\"road\":" << road_label(c)
          << ",\"cadence\":\"" << to_string(c.cadence) << "\",\"driver\":\"" << driver
          << "\",\"video\":\"" << video_kind_name(c.video) << "\",\"script\":\""
          << json_escape(script_name) << "\",\"script_digest\":\""
          << hex(c.demo ? 0 : script.digest()) << "\",\"adjust_jumps\":"
          << (c.adjust_jumps ? "true" : "false") << ",\"max_frames\":" << c.max_frames
          << ",\"demo_indexing\":\"" << (c.demo_indexing == DemoIndexing::Live ? "live" : "bridge")
          << "\",\"timer_phase\":" << c.timer_phase << "}";
        write_trace_jsonl(f, h.str(), s);
    }
    std::cout << summary_line(g.edition.id, road_label(c), c.cadence, script_name, s) << '\n';
    for (const std::string& f : s.invariant_failures) std::cout << "INVARIANT " << f << '\n';
    return s.invariant_failures.empty() ? 0 : 1;
}

// ------------------------------------------------------------ cross-check

int cmd_cross_check(const Args& a) {
    Common g = open_game(a);
    const uint64_t frames = a.number("--frames", 600);
    int failures = 0, runs = 0;
    const std::vector<std::string> patterns = {"idle", "cruise", "slalom", "jump"};
    for (ProductFrameCadence cadence : cadences_from(a, "all")) {
        for (std::size_t road = 0; road < kPlayableLevelCount; ++road) {
            if (!g.engine->road_present(road_archive_index_for_playable(road))) continue;
            for (const std::string& pattern : patterns) {
                const InputScript script = InputScript::pattern(pattern, frames + 16);
                RunConfig c;
                c.playable_level = road;
                c.cadence = cadence;
                c.max_frames = frames;
                c.script = &script;
                c.keep_events = false;
                const auto diffs = compare_drivers(g.engine->trace(c), g.engine->product(c));
                ++runs;
                if (!diffs.empty()) {
                    ++failures;
                    std::cout << "MISMATCH road=" << road + 1 << " cadence=" << to_string(cadence)
                              << " pattern=" << pattern << ": " << diffs.front() << '\n';
                }
            }
            // A tick-indexed random script exercises the per-tick read index.
            const InputScript random = InputScript::random(road + 1, frames * 2 + 16);
            RunConfig c;
            c.playable_level = road;
            c.cadence = cadence;
            c.max_frames = frames;
            c.script = &random;
            c.keep_events = false;
            const auto diffs = compare_drivers(g.engine->trace(c), g.engine->product(c));
            ++runs;
            if (!diffs.empty()) {
                ++failures;
                std::cout << "MISMATCH road=" << road + 1 << " cadence=" << to_string(cadence)
                          << " random=" << road + 1 << ": " << diffs.front() << '\n';
            }
        }
        if (g.engine->demo()) {
            // The product's demo input can only see the last displayed state
            // (DisplayBridge); compare like with like.
            RunConfig c;
            c.attract = true;
            c.demo = true;
            c.demo_controller = g.engine->demo();
            c.demo_indexing = DemoIndexing::DisplayBridge;
            c.cadence = cadence;
            c.max_frames = 4000;
            c.keep_events = false;
            const auto diffs = compare_drivers(g.engine->trace(c), g.engine->product(c));
            ++runs;
            if (!diffs.empty()) {
                ++failures;
                std::cout << "MISMATCH demo cadence=" << to_string(cadence) << ": " << diffs.front() << '\n';
            }
        }
    }
    std::cout << (failures ? "FAIL" : "PASS") << " verify-cross-check edition=" << g.edition.id
              << " runs=" << runs << " mismatches=" << failures << '\n';
    return failures ? 1 : 0;
}

// ------------------------------------------------------------ fuzz

// Records real product runs tick by tick and replays them through the
// native GameplayStepper: ghosts must reproduce the run exactly.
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
    }
    std::vector<Entry> entries;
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
    rc.cadence = c.cadence;
    rc.timer_phase = c.timer_phase;
    rc.initial_intervals = c.initial_intervals;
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
        std::string why;
        if (product.frame_hashes != native.frame_hashes) why = "displayed frames";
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
            std::cout << "FAIL roadrun differs (" << why << ") " << label << " cadence="
                      << to_string(c.cadence) << " phase=" << c.timer_phase
                      << " first-frame-diff=" << at << " product_frames=" << product.frame_hashes.size()
                      << " native_frames=" << native.frame_hashes.size() << " product_exit=" << product.exit
                      << " native_exit=" << native.exit << '\n';
        }
        ++runs;
        ++exits[native.exit];
        compared_frames += native.frame_hashes.size();
    };
    for (ProductFrameCadence cadence : cadences_from(a, "all")) {
        const std::vector<int> phases = cadence == ProductFrameCadence::Forged30
            ? std::vector<int>{0, 3, 7} : std::vector<int>{0};
        for (int phase : phases) {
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
                    c.cadence = cadence;
                    c.timer_phase = phase;
                    c.initial_intervals = cadence == ProductFrameCadence::Forged30 ? 2 : 1;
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
                c.demo_indexing = DemoIndexing::Live;
                c.cadence = cadence;
                c.timer_phase = phase;
                c.initial_intervals = cadence == ProductFrameCadence::Forged30 ? 2 : 1;
                c.max_frames = 4000;
                c.video = VideoKind::Null;
                compare(c, "DEMO.REC");
            }
        }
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
    uint64_t runs = 0, ticks = 0, completions = 0;
    int failures = 0;
    for (ProductFrameCadence cadence : cadences_from(a, "all")) {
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
                RecordingObserver rec;
                RunConfig c;
                c.playable_level = road;
                c.cadence = cadence;
                c.max_frames = frames;
                c.script = &script;
                c.video = VideoKind::Null;
                c.observer = &rec;
                (void)g.engine->product(c);
                GhostTape tape;
                for (const auto& e : rec.entries) tape.ticks.push_back({ghost_pack(e.controls), e.clock});
                // Round trip through the on-disk format.
                tape.road = uint32_t(road + 1);
                tape.road_digest = ghost_road_digest(level);
                const GhostTape loaded = decode_ghost(encode_ghost(tape));
                GameplayStepper stepper(level, c.adjust_jumps);
                for (std::size_t i = 0; i < loaded.ticks.size(); ++i) {
                    stepper.step(ghost_unpack(loaded.ticks[i].controls), loaded.ticks[i].clock);
                    const auto& e = rec.entries[i];
                    if (gameplay_state_hash(stepper.state()) != gameplay_state_hash(e.state) ||
                        !same_persistent(stepper.persistent(), e.persistent) ||
                        stepper.finished() != e.road_end) {
                        ++failures;
                        std::cout << "FAIL ghost replay diverges road=" << road + 1 << " cadence="
                                  << to_string(cadence) << " tick=" << i << '\n';
                        break;
                    }
                }
                completions += !rec.entries.empty() && rec.entries.back().road_end ? 1 : 0;
                ticks += rec.entries.size();
                ++runs;
            }
        }
    }
    // DEMO.REC drives the attract road to its end: a completed run.
    if (g.engine->demo() != nullptr) {
        for (ProductFrameCadence cadence : cadences_from(a, "all")) {
            RecordingObserver rec;
            RunConfig c;
            c.attract = true;
            c.demo = true;
            c.demo_controller = g.engine->demo();
            c.cadence = cadence;
            c.max_frames = 4000;
            c.video = VideoKind::Null;
            c.observer = &rec;
            (void)g.engine->product(c);
            GameplayStepper stepper(g.engine->resources().roads().decode(0), c.adjust_jumps);
            for (std::size_t i = 0; i < rec.entries.size(); ++i) {
                stepper.step(rec.entries[i].controls, rec.entries[i].clock);
                if (gameplay_state_hash(stepper.state()) != gameplay_state_hash(rec.entries[i].state) ||
                    stepper.finished() != rec.entries[i].road_end) {
                    ++failures;
                    std::cout << "FAIL ghost replay of DEMO.REC diverges at tick " << i << '\n';
                    break;
                }
            }
            completions += stepper.finished() ? 1 : 0;
            ticks += rec.entries.size();
            ++runs;
        }
    }
    if (failures == 0) {
        std::cout << "PASS verify-ghost runs=" << runs << " ticks=" << ticks
                  << " completed=" << completions << '\n';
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
                  << "\" --road " << road_label(c) << " --cadence " << to_string(c.cadence)
                  << " --random " << seed << " --frames " << c.max_frames << " --video "
                  << video_kind_name(c.video) << '\n';
    };
    for (ProductFrameCadence cadence : cadences_from(a, "all")) {
        for (uint64_t seed = base; seed < base + seeds; ++seed) {
            for (std::size_t road = 0; road < kPlayableLevelCount; ++road) {
                if (!g.engine->road_present(road_archive_index_for_playable(road))) continue;
                const uint64_t script_seed = seed * 1000 + road;
                const InputScript script = InputScript::random(script_seed, frames * 2 + 16);
                RunConfig c;
                c.playable_level = road;
                c.cadence = cadence;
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
    for (ProductFrameCadence cadence : {ProductFrameCadence::Original36, ProductFrameCadence::Forged30}) {
        for (const std::string pattern : {"cruise", "slalom", "jump"}) {
            const InputScript script = InputScript::pattern(pattern, frames + 16);
            for (std::size_t road = 0; road < kPlayableLevelCount; ++road) {
                char label[64];
                std::snprintf(label, sizeof label, "%s %s road=%02zu", to_string(cadence),
                              pattern.c_str(), road + 1);
                if (!engine.road_present(road_archive_index_for_playable(road))) {
                    rows.push_back({label, "absent"});
                    continue;
                }
                RunConfig c;
                c.playable_level = road;
                c.cadence = cadence;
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
            for (DemoIndexing indexing : {DemoIndexing::Live, DemoIndexing::DisplayBridge}) {
                RunConfig c;
                c.attract = true;
                c.demo = true;
                c.demo_controller = engine.demo();
                c.demo_indexing = indexing;
                c.cadence = cadence;
                c.max_frames = 4000;
                c.keep_events = false;
                const RunSummary t = engine.trace(c);
                std::ostringstream label, v;
                label << to_string(cadence) << " demo-"
                      << (indexing == DemoIndexing::Live ? "live" : "bridge") << " road=00";
                v << "frames=" << t.frames << " reads=" << t.reads << " ticks=" << t.ticks
                  << " exit=" << t.exit << " crash=" << t.crash << " sfx=" << t.sfx
                  << " trace=" << hex(t.trace_digest) << " frame=" << hex(t.frame_digest)
                  << " final=" << hex(t.final_session_hash);
                if (indexing == DemoIndexing::DisplayBridge) {
                    RunConfig cp = c;
                    if (!compare_drivers(t, engine.product(cp)).empty()) v << " DRIVER_MISMATCH";
                }
                rows.push_back({label.str(), v.str()});
            }
        }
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
          << "# Keyed by cadence; see docs/accuracy/README.md.\n"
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
    int status = 0;
    for (ProductFrameCadence cadence : cadences_from(a, "all")) {
        RunConfig c;
        c.attract = true;
        c.demo = true;
        c.demo_controller = g.engine->demo();
        c.cadence = cadence;
        c.max_frames = 4000;
        c.video = VideoKind::Digest;
        const RunSummary live = g.engine->trace(c);
        c.demo_indexing = DemoIndexing::DisplayBridge;
        const RunSummary bridge = g.engine->trace(c);
        const RunSummary product = g.engine->product(c);
        std::cout << summary_line(g.edition.id, "0", cadence, "DEMO.REC-live", live) << '\n';
        std::cout << summary_line(g.edition.id, "0", cadence, "DEMO.REC-bridge", bridge) << '\n';
        const bool product_matches_bridge = compare_drivers(bridge, product).empty();
        std::size_t first = 0;
        while (first < live.tick_events.size() && first < bridge.tick_events.size() &&
               live.tick_events[first].hash == bridge.tick_events[first].hash) ++first;
        const bool same = live.trace_digest == bridge.trace_digest;
        std::cout << "DEMO cadence=" << to_string(cadence) << " live_exit=" << live.exit
                  << " product_equals_bridge=" << (product_matches_bridge ? "yes" : "no")
                  << " live_equals_bridge=" << (same ? "yes" : "no");
        if (!same) std::cout << " first_divergent_tick=" << first;
        std::cout << '\n';
        if (!product_matches_bridge || live.exit != "complete" || !live.invariant_failures.empty())
            status = 1;
    }
    return status;
}

// ------------------------------------------------------------ oracle

// Flat JSON object of integer fields (the compact SKYROADS_ORACLE_TRACE_V1
// lines under tests/expected/oracle/).
std::map<std::string, long long> parse_flat_ints(const std::string& line) {
    std::map<std::string, long long> out;
    std::size_t i = 0;
    while ((i = line.find('"', i)) != std::string::npos) {
        const std::size_t end = line.find('"', i + 1);
        if (end == std::string::npos) break;
        const std::string key = line.substr(i + 1, end - i - 1);
        std::size_t v = end + 1;
        if (v < line.size() && line[v] == ':') {
            ++v;
            if (v < line.size() && (line[v] == '-' || std::isdigit(static_cast<unsigned char>(line[v])))) {
                std::size_t used = 0;
                out[key] = std::stoll(line.substr(v), &used);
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
    c.cadence = parse_cadence(a.get("--cadence", "original36"));
    c.max_frames = a.number("--frames", 4000);
    c.demo_controller = g.engine->demo();
    c.demo_indexing = a.get("--demo-indexing", "live") == "bridge" ? DemoIndexing::DisplayBridge
                                                                    : DemoIndexing::Live;
    const InputScript script = script_from(a, c.max_frames);
    if (!c.demo) c.script = &script;
    const RunSummary s = g.engine->trace(c);
    const bool compare_clock = c.cadence == ProductFrameCadence::Original36;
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
            {"clock", (t.road_end || !compare_clock) ? -1 : n.clock}, {"on_ground", t.on_ground}};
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
              << " road=" << road_label(c) << " cadence=" << to_string(c.cadence)
              << " oracle_ticks=" << oracle.size() << " native_ticks=" << s.tick_events.size()
              << " mismatches=" << mismatches;
    if (first != SIZE_MAX) std::cout << " first_mismatch_tick=" << first;
    std::cout << '\n';
    return ok ? 0 : 1;
}

void usage() {
    std::cout <<
        "usage: skyroads-verify <command> --game <dir> [options]\n"
        "  trace        one run -> summary line, optional --out trace.jsonl\n"
        "               --road 0..30 | --demo, --cadence original36|forged30,\n"
        "               --script FILE | --pattern idle|cruise|slalom|jump | --random SEED,\n"
        "               --frames N, --video null|digest|faithful|scene|scene-wide|scene-nointerp|all,\n"
        "               --driver trace|product, --demo-indexing live|bridge,\n"
        "               --timer-phase 0..9, --initial-intervals N, --dump-script FILE\n"
        "  cross-check  TraceHost mirror vs shipping ProductHost, all roads (--cadence all)\n"
        "  fuzz         --seeds N --frames N [--long] [--videos a,b] [--cadence all]\n"
        "  golden       --write FILE | --check FILE\n"
        "  demo         DEMO.REC playback (live vs display-bridge indexing)\n";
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
        if (command == "roadrun-check") return cmd_roadrun_check(args);
        if (command == "golden") return cmd_golden(args);
        if (command == "demo") return cmd_demo(args);
        if (command == "oracle") return cmd_oracle(args);
        usage();
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "skyroads-verify: " << error.what() << '\n';
        return 1;
    }
}
