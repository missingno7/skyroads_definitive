// Replay player model: clock, speeds, seeking and stepping, and that every
// state it shows is the recorded run's state at that tick.
#include <cmath>
#include <iostream>
#include <stdexcept>

#include "replay_playback.hpp"
#include "road_stats.hpp"
#include "state_hash.hpp"

using namespace skyroads;

namespace {

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

DecodedRoadLevel flat_road(std::size_t rows) {
    DecodedRoadLevel level;
    level.archive_index = 1;
    level.config.gravity = 8;
    level.config.fuel_distance = 200;
    level.config.oxygen_time = 42;
    RoadRow row{};
    row.fill(0x0101);
    level.rows.assign(rows, row);
    return level;
}

std::uint64_t hash_of(const GameplayState& state) {
    StateHasher h;
    hash_into(h, state);
    return h.value();
}

} // namespace

int main() {
    try {
        const DecodedRoadLevel road = flat_road(60);
        // A run with varied input (jumps, steering) to the road end.
        RunRecord run;
        run.road = 1;
        run.road_digest = road_digest(road);
        run.state_hash_version = kStateHashVersion;
        {
            GameplayStepper stepper(road, true);
            for (std::uint32_t i = 0; i < 4000 && !stepper.finished(); ++i) {
                const std::uint8_t controls = std::uint8_t(
                    0x01 | (i % 40 < 6 ? 0x10 : 0) | (i % 70 < 10 ? 0x04 : i % 70 < 20 ? 0x08 : 0));
                stepper.step(unpack_controls(controls), std::uint16_t(i + 1));
                run.ticks.push_back({controls, std::uint16_t(i + 1)});
            }
            check(run.ticks.size() > 100, "run long enough");
        }
        // The state after `ticks` steps, by a separate simulation.
        auto truth = [&](std::uint32_t ticks) {
            GameplayStepper s(road, true);
            for (std::uint32_t t = 0; t < ticks; ++t) {
                s.step(unpack_controls(run.ticks[t].controls), run.ticks[t].clock);
            }
            return hash_of(s.state());
        };

        // Real-time playback draws every tick, in order, exactly.
        {
            ReplayPlayback q(run, road);
            std::uint32_t drawn = 0;
            bool first = true;
            while (!q.at_end()) {
                q.advance(0.5 / kGameTicksPerSecond);  // half a tick per frame
                q.sync([&](const GameplayState&, bool, bool fresh, ReplayFrame frame) {
                    check(fresh == first, "only the first state starts the view");
                    check(frame == ReplayFrame::Shown, "real time shows every state");
                    if (!first) ++drawn;
                    first = false;
                });
                check(q.displayed_tick() == drawn, "drawn up to the displayed tick");
            }
            check(drawn == q.length(), "played to the end");
            check(q.paused(), "pauses at the end");
            check(q.alpha() == 1.0, "the end shows the last state");
        }

        ReplayPlayback p(run, road);
        int shows = 0;
        int fresh = 0;
        int whole = 0;
        int skipped = 0;
        std::uint64_t last = 0;
        auto sync = [&]() {
            shows = 0;
            fresh = 0;
            whole = 0;
            skipped = 0;
            p.sync([&](const GameplayState& state, bool, bool f, ReplayFrame frame) {
                fresh += f ? 1 : 0;
                if (frame == ReplayFrame::Skipped) {
                    ++skipped;
                    return;
                }
                ++shows;
                whole += frame == ReplayFrame::Whole ? 1 : 0;
                last = hash_of(state);
            });
        };

        // Clock and speeds.
        check(p.speed() == 1.0 && !p.paused(), "starts playing at 1x");
        p.advance(1.0);
        check(std::fabs(p.position() - kGameTicksPerSecond) < 1e-9, "1 s is 36.0043 ticks");
        sync();
        check(fresh == 1 && shows == 2 && whole == 1, "first draw: a fresh view and two states, one whole");
        check(skipped == int(p.displayed_tick()) - 1, "the states before them are passed over in order");
        check(last == truth(p.displayed_tick()), "shows the recorded state");
        for (int i = 0; i < 6; ++i) p.faster();
        check(p.speed() == 4.0, "speed caps at 4x");
        for (int i = 0; i < 6; ++i) p.slower();
        check(p.speed() == 0.25, "speed floors at 0.25x");
        p.faster();
        p.faster();

        // Pause and single steps.
        p.set_paused(true);
        const double before = p.position();
        p.advance(5.0);
        check(p.position() == before, "paused clock stands still");
        p.step(1);
        check(p.position() == std::floor(before) + 1, "step forward to the next whole tick");
        sync();
        check(shows <= 2 && fresh == 0, "a step draws on");
        p.step(-1);
        p.step(-1);
        check(p.position() == std::floor(before) - 1, "step back");
        sync();
        check(fresh == 1, "going back starts the view over");
        check(p.alpha() == 1.0, "whole ticks show their state exactly");
        check(last == truth(p.displayed_tick()), "step back shows the recorded state");

        // Seeking.
        p.seek(-50);
        check(p.position() == 0.0, "seek clamps at the start");
        p.seek(1e9);
        check(p.at_end(), "seek clamps at the end");
        p.seek(10.0);
        sync();
        p.seek(16.25);
        check(p.displayed_tick() == 17, "between ticks shows the next one");
        check(std::fabs(p.alpha() - 0.25) < 1e-9, "a quarter of the way there");
        sync();
        check(fresh == 0 && shows == 7 && whole == 0 && skipped == 0, "a short skip draws the ticks between");
        p.seek(90.0);
        sync();
        check(fresh == 0 && shows == 2 && whole == 1, "a long skip draws the last two, the first whole");
        check(skipped == 90 - 17 - 2, "and passes over the ticks between");
        check(last == truth(90), "and shows the recorded state");

        // Play again from the end.
        p.seek(p.length());
        p.set_paused(true);
        p.toggle_pause();
        check(p.position() == 0.0 && !p.paused(), "play at the end starts again");

        // Random seeks always land on the recorded state.
        std::uint32_t seed = 12345;
        for (int i = 0; i < 200; ++i) {
            seed = seed * 1103515245u + 12345u;
            p.seek(double((seed >> 8) % (p.length() * 4)) / 4.0);
            last = 0;
            sync();
            if (shows > 0) check(last == truth(p.displayed_tick()), "seek shows the recorded state");
        }
        // Sound effects: playing through hands over every tick's effects,
        // in order, once; a seek plays none of the ticks it skips.
        std::size_t expected_sfx = 0;
        {
            GameplayStepper s(road, true);
            for (const RunTick& t : run.ticks) {
                s.step(unpack_controls(t.controls), t.clock);
                expected_sfx += s.last_sfx().count;
            }
        }
        {
            ReplayPlayback p(run, road);
            std::size_t played_sfx = 0;
            while (!p.at_end()) {
                p.advance(1.0 / 60.0);
                p.sync([](const GameplayState&, bool, bool, ReplayFrame) {});
                played_sfx += p.take_sfx().size();
            }
            check(played_sfx == expected_sfx, "every effect of the run once, in play");
            p.seek(double(run.ticks.size()) / 3.0);
            p.sync([](const GameplayState&, bool, bool, ReplayFrame) {});
            check(p.take_sfx().empty(), "a seek is silent");
        }
        check(expected_sfx > 0, "the run makes sounds (bounces)");
        std::cout << "PASS replay-playback ticks=" << run.ticks.size() << " sfx=" << expected_sfx << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL replay-playback: " << error.what() << '\n';
        return 1;
    }
}
