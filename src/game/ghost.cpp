#include "ghost.hpp"

#include <cstring>
#include <fstream>
#include <stdexcept>

#include "hash.hpp"

namespace skyroads {

std::uint8_t ghost_pack(const InputActions& a) {
    std::uint8_t m = 0;
    if (a.throttle > 0) m |= 0x01;
    if (a.throttle < 0) m |= 0x02;
    if (a.steer < 0) m |= 0x04;
    if (a.steer > 0) m |= 0x08;
    if (a.jump) m |= 0x10;
    return m;
}

InputActions ghost_unpack(std::uint8_t m) {
    InputActions a;
    a.throttle = std::int16_t(((m & 0x01) ? 1 : 0) - ((m & 0x02) ? 1 : 0));
    a.steer = std::int16_t(((m & 0x08) ? 1 : 0) - ((m & 0x04) ? 1 : 0));
    a.jump = (m & 0x10) != 0;
    return a;
}

std::uint64_t ghost_road_digest(const DecodedRoadLevel& level) {
    std::uint64_t h = kFnvOffset;
    const std::uint16_t cfg[3] = {level.config.gravity, level.config.fuel_distance,
                                  level.config.oxygen_time};
    h = fnv1a(cfg, sizeof cfg, h);
    for (const auto& row : level.rows) h = fnv1a(row.data(), row.size() * sizeof(row[0]), h);
    return h;
}

namespace {
constexpr char kMagic[8] = {'S', 'R', 'G', 'H', 'O', 'S', 'T', '1'};
void put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int i = 0; i < 4; ++i) v.push_back(std::uint8_t(x >> (8 * i)));
}
std::uint32_t get32(const std::vector<std::uint8_t>& v, std::size_t p) {
    return std::uint32_t(v[p]) | (std::uint32_t(v[p + 1]) << 8) | (std::uint32_t(v[p + 2]) << 16) |
           (std::uint32_t(v[p + 3]) << 24);
}
} // namespace

std::vector<std::uint8_t> encode_ghost(const GhostTape& t) {
    std::vector<std::uint8_t> out(kMagic, kMagic + 8);
    put32(out, t.road);
    put32(out, std::uint32_t(t.road_digest));
    put32(out, std::uint32_t(t.road_digest >> 32));
    put32(out, t.adjust_jumps ? 1u : 0u);
    put32(out, t.finish_ticks);
    put32(out, std::uint32_t(t.ticks.size()));
    for (const auto& k : t.ticks) {
        out.push_back(k.controls);
        out.push_back(std::uint8_t(k.clock));
        out.push_back(std::uint8_t(k.clock >> 8));
    }
    put32(out, crc32(out));
    return out;
}

GhostTape decode_ghost(const std::vector<std::uint8_t>& b) {
    if (b.size() < 36 || std::memcmp(b.data(), kMagic, 8) != 0) throw std::runtime_error("not a ghost file");
    if (get32(b, b.size() - 4) != crc32(b.data(), b.size() - 4)) throw std::runtime_error("ghost file CRC mismatch");
    GhostTape t;
    t.road = get32(b, 8);
    t.road_digest = std::uint64_t(get32(b, 12)) | (std::uint64_t(get32(b, 16)) << 32);
    t.adjust_jumps = get32(b, 20) != 0;
    t.finish_ticks = get32(b, 24);
    const std::uint32_t n = get32(b, 28);
    if (32 + std::size_t(n) * 3 + 4 != b.size()) throw std::runtime_error("ghost file length mismatch");
    t.ticks.resize(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::size_t p = 32 + std::size_t(i) * 3;
        t.ticks[i].controls = b[p];
        t.ticks[i].clock = std::uint16_t(b[p + 1] | (b[p + 2] << 8));
    }
    return t;
}

std::optional<GhostTape> load_ghost(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
    try {
        return decode_ghost(bytes);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void save_ghost(const std::filesystem::path& file, const GhostTape& tape) {
    std::filesystem::create_directories(file.parent_path());
    const auto bytes = encode_ghost(tape);
    const auto tmp = file.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        if (!out) throw std::runtime_error("cannot write " + tmp);
    }
    std::filesystem::rename(tmp, file);
}

GameplayStepper::GameplayStepper(DecodedRoadLevel level, bool adjust_jumps)
    : level_(std::move(level)),
      config_(product_gameplay_config(level_, adjust_jumps)),
      session_(initialize_gameplay_session(config_)) {}

bool GameplayStepper::step(const InputActions& controls, std::uint16_t clock) {
    if (finished_) return false;
    session_.gameplay.clock = clock;
    const auto road_word = [&](const RoadCellResult& cell) { return product_road_word(level_, cell); };
    const auto max_h = [](std::uint16_t s) { return kTargetTunnelProfile.maximum(s); };
    const auto min_h = [](std::uint16_t s) { return kTargetTunnelProfile.minimum(s); };
    const GameplayTickResult tick = gameplay_tick(
        session_.gameplay, session_.persistent, config_, controls, road_word, max_h, min_h,
        [](const GameplayState& s) { return gameplay_detail::timer_sound_playing(s); });
    session_.gameplay = tick.state;
    session_.persistent = tick.persistent;
    ++ticks_;
    if (tick.exit == GameplayTickExit::RoadEnd) finished_ = true;
    return true;
}

GhostSession::GhostSession(std::uint32_t road, const DecodedRoadLevel& level, bool adjust_jumps,
                           std::optional<GhostTape> ghost) {
    recording_.road = road;
    recording_.road_digest = ghost_road_digest(level);
    recording_.adjust_jumps = adjust_jumps;
    if (ghost && ghost->road == road && ghost->road_digest == recording_.road_digest &&
        ghost->adjust_jumps == adjust_jumps && !ghost->ticks.empty()) {
        ghost_ = std::move(ghost);
        stepper_.emplace(level, adjust_jumps);
        previous_ = stepper_->state();
    }
}

void GhostSession::on_tick(const InputActions& controls, std::uint16_t clock,
                           const GameplayTickResult& result) {
    recording_.ticks.push_back({ghost_pack(controls), clock});
    if (result.exit == GameplayTickExit::RoadEnd && !completed_) {
        completed_ = true;
        recording_.finish_ticks = std::uint32_t(recording_.ticks.size());
    }
    if (stepper_) {
        previous_ = stepper_->state();
        if (cursor_ < ghost_->ticks.size() && !stepper_->finished()) {
            const GhostTick& t = ghost_->ticks[cursor_++];
            stepper_->step(ghost_unpack(t.controls), t.clock);
        }
    }
}

const GameplayState* GhostSession::ghost_state() const {
    return stepper_ ? &stepper_->state() : nullptr;
}

const GameplayState* GhostSession::ghost_previous_state() const {
    return stepper_ ? &previous_ : nullptr;
}

bool GhostSession::ghost_finished() const {
    return !stepper_ || stepper_->finished() || cursor_ >= ghost_->ticks.size();
}

} // namespace skyroads
