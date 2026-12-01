// Unit test for src/game/state_hash.hpp: every documented field reaches the
// hash, padding bytes never do, and the serialization is pinned.
#include "state_hash.hpp"

#include <cstdio>
#include <cstring>
#include <functional>
#include <new>
#include <string>
#include <vector>

using namespace skyroads;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("FAIL %s\n", what.c_str());
        ++failures;
    }
}

GameplaySession sample_session() {
    GameplayConfig config;
    config.road_length = 55;
    config.gravity = 8;
    GameplaySession s = initialize_gameplay_session(config);
    s.gameplay.position.x = 0x00123456u;
    s.gameplay.forward_velocity = 0x1234;
    s.gameplay.clock = 17;
    s.computed_time = 16;
    s.frame_time = 16;
    return s;
}

} // namespace

int main() {
    const GameplaySession base = sample_session();
    const uint64_t base_hash = session_state_hash(base);

    using Mutation = std::pair<const char*, std::function<void(GameplaySession&)>>;
    const std::vector<Mutation> mutations = {
        {"position.x", [](GameplaySession& s) { s.gameplay.position.x ^= 1u << 20; }},
        {"position.y", [](GameplaySession& s) { s.gameplay.position.y ^= 1u; }},
        {"position.z", [](GameplaySession& s) { s.gameplay.position.z ^= 1u; }},
        {"forward_velocity", [](GameplaySession& s) { s.gameplay.forward_velocity += 1; }},
        {"steering_angle", [](GameplaySession& s) { s.gameplay.steering_angle += 1; }},
        {"sink_velocity", [](GameplaySession& s) { s.gameplay.sink_velocity += 1; }},
        {"vertical_velocity", [](GameplaySession& s) { s.gameplay.vertical_velocity += 1; }},
        {"jump_velocity_adjustment", [](GameplaySession& s) { s.gameplay.jump_velocity_adjustment += 1; }},
        {"current_jump_adjusted", [](GameplaySession& s) { s.gameplay.current_jump_adjusted ^= 1u; }},
        {"fuel", [](GameplaySession& s) { s.gameplay.fuel -= 1u; }},
        {"oxygen", [](GameplaySession& s) { s.gameplay.oxygen -= 1u; }},
        {"crash", [](GameplaySession& s) { s.gameplay.crash = CrashType::Hole; }},
        {"crash_time", [](GameplaySession& s) { s.gameplay.crash_time += 1u; }},
        {"burning_time", [](GameplaySession& s) { s.gameplay.burning_time += 1u; }},
        {"vertical_acceleration", [](GameplaySession& s) { s.gameplay.vertical_acceleration += 1; }},
        {"clock", [](GameplaySession& s) { s.gameplay.clock += 1u; }},
        {"sound_started_at", [](GameplaySession& s) { s.gameplay.sound_started_at += 1u; }},
        {"jump_adjusted", [](GameplaySession& s) { s.persistent.jump_adjusted ^= 1u; }},
        {"jumping", [](GameplaySession& s) { s.persistent.jumping ^= 1u; }},
        {"jump_start_height", [](GameplaySession& s) { s.persistent.jump_start_height += 1u; }},
        {"on_ground", [](GameplaySession& s) { s.persistent.on_ground ^= 1u; }},
        {"slippery", [](GameplaySession& s) { s.persistent.slippery ^= 1u; }},
        {"sticky", [](GameplaySession& s) { s.persistent.sticky ^= 1u; }},
        {"sink_distance", [](GameplaySession& s) { s.persistent.sink_distance += 1u; }},
        {"previous_target_height", [](GameplaySession& s) { s.persistent.previous_target_height += 1u; }},
        {"computed_time", [](GameplaySession& s) { s.computed_time += 1u; }},
        {"frame_time", [](GameplaySession& s) { s.frame_time += 1u; }},
        {"last_demo_controls", [](GameplaySession& s) { s.last_demo_controls += 1u; }},
        {"previous_warning_blink", [](GameplaySession& s) { s.previous_warning_blink ^= 1u; }},
        {"show_level_only", [](GameplaySession& s) { s.show_level_only = !s.show_level_only; }},
        {"show_level_timer", [](GameplaySession& s) { s.show_level_timer += 1u; }},
    };
    for (const auto& [name, mutate] : mutations) {
        GameplaySession changed = base;
        mutate(changed);
        check(session_state_hash(changed) != base_hash, std::string("field not hashed: ") + name);
    }

    // Padding independence: same values, different garbage in padding.
    alignas(GameplaySession) unsigned char a_bytes[sizeof(GameplaySession)];
    alignas(GameplaySession) unsigned char b_bytes[sizeof(GameplaySession)];
    std::memset(a_bytes, 0x00, sizeof a_bytes);
    std::memset(b_bytes, 0xFF, sizeof b_bytes);
    GameplaySession* a = new (a_bytes) GameplaySession(base);
    GameplaySession* b = new (b_bytes) GameplaySession(base);
    check(session_state_hash(*a) == session_state_hash(*b), "padding leaks into hash");

    // Host timing and config are separate, explicit parts.
    StateHashHostTiming t0, t1;
    t1.timer_count = 5;
    check(authoritative_state_hash(base, t0) != authoritative_state_hash(base, t1),
          "host timer phase not hashed");
    check(authoritative_state_hash(base, t0) != base_hash, "timing tag missing");

    // Serialization pin (kStateHashVersion 1). Changing the field list or
    // order must be deliberate: bump the version and regenerate goldens.
    const std::string pinned = state_hash_hex(base_hash);
    const std::string initial = state_hash_hex(session_state_hash(initialize_gameplay_session({})));
    std::printf("session_hash=%s initial_hash=%s\n", pinned.c_str(), initial.c_str());
    // (pinned by EXPECT_CONTAINS in tests/CMakeLists.txt)

    if (failures == 0)
        std::printf("PASS verification-state-hash fields=%zu padding_independent=yes version=%u\n",
                    mutations.size(), static_cast<unsigned>(kStateHashVersion));
    return failures == 0 ? 0 : 1;
}
