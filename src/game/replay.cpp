#include "replay.hpp"

#include <cstring>
#include <ctime>
#include <fstream>
#include <stdexcept>

#include "file_format.hpp"
#include "hash.hpp"
#include "state_hash.hpp"
#include "tunnel_profile.hpp"

#include "build_info.hpp"
#ifndef SKYROADS_VERSION
#define SKYROADS_VERSION "dev"
#endif

namespace skyroads {

std::uint8_t pack_controls(const InputActions& a) {
    std::uint8_t m = 0;
    if (a.throttle > 0) m |= 0x01;
    if (a.throttle < 0) m |= 0x02;
    if (a.steer < 0) m |= 0x04;
    if (a.steer > 0) m |= 0x08;
    if (a.jump) m |= 0x10;
    return m;
}

InputActions unpack_controls(std::uint8_t m) {
    InputActions a;
    a.throttle = std::int16_t(((m & 0x01) ? 1 : 0) - ((m & 0x02) ? 1 : 0));
    a.steer = std::int16_t(((m & 0x08) ? 1 : 0) - ((m & 0x04) ? 1 : 0));
    a.jump = (m & 0x10) != 0;
    return a;
}

std::uint64_t road_digest(const DecodedRoadLevel& level) {
    std::uint64_t h = kFnvOffset;
    const std::uint16_t cfg[3] = {level.config.gravity, level.config.fuel_distance,
                                  level.config.oxygen_time};
    h = fnv1a(cfg, sizeof cfg, h);
    for (const auto& row : level.rows) h = fnv1a(row.data(), row.size() * sizeof(row[0]), h);
    return h;
}

std::uint64_t run_state_hash(const GameplayState& state, const GameplayPersistent& persistent) {
    StateHasher h;
    hash_into(h, state);
    hash_into(h, persistent);
    return h.value();
}

// ------------------------------------------------------------- encoding
namespace {

constexpr std::uint8_t kMagic[8] = {'S', 'R', 'R', 'U', 'N', 0x1A, 0x0D, 0x0A};

class Writer {
public:
    std::vector<std::uint8_t> bytes;
    void u8(std::uint8_t v) { bytes.push_back(v); }
    void u16(std::uint16_t v) { u8(std::uint8_t(v)); u8(std::uint8_t(v >> 8)); }
    void u32(std::uint32_t v) { u16(std::uint16_t(v)); u16(std::uint16_t(v >> 16)); }
    void u64(std::uint64_t v) { u32(std::uint32_t(v)); u32(std::uint32_t(v >> 32)); }
    void varint(std::uint32_t v) {
        while (v >= 0x80) {
            u8(std::uint8_t(v | 0x80));
            v >>= 7;
        }
        u8(std::uint8_t(v));
    }
    void str(const std::string& s) {
        varint(std::uint32_t(s.size()));
        bytes.insert(bytes.end(), s.begin(), s.end());
    }
    void chunk(const char id[4], const Writer& payload) {
        bytes.insert(bytes.end(), id, id + 4);
        u32(std::uint32_t(payload.bytes.size()));
        bytes.insert(bytes.end(), payload.bytes.begin(), payload.bytes.end());
    }
};

class Reader {
public:
    Reader(const std::uint8_t* data, std::size_t size) : p_(data), end_(data + size) {}
    std::uint8_t u8() {
        need(1);
        return *p_++;
    }
    std::uint16_t u16() { const std::uint16_t lo = u8(); return std::uint16_t(lo | (u8() << 8)); }
    std::uint32_t u32() { const std::uint32_t lo = u16(); return lo | (std::uint32_t(u16()) << 16); }
    std::uint64_t u64() { const std::uint64_t lo = u32(); return lo | (std::uint64_t(u32()) << 32); }
    std::uint32_t varint() {
        std::uint32_t v = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            const std::uint8_t b = u8();
            v |= std::uint32_t(b & 0x7F) << shift;
            if (!(b & 0x80)) return v;
        }
        throw std::runtime_error("run file: bad number");
    }
    std::string str() {
        const std::uint32_t n = varint();
        need(n);
        std::string s(reinterpret_cast<const char*>(p_), n);
        p_ += n;
        return s;
    }
    const std::uint8_t* take(std::size_t n) {
        need(n);
        const std::uint8_t* at = p_;
        p_ += n;
        return at;
    }
    std::size_t left() const { return std::size_t(end_ - p_); }
    const std::uint8_t* at() const { return p_; }

private:
    void need(std::size_t n) const {
        if (std::size_t(end_ - p_) < n) throw std::runtime_error("run file: truncated");
    }
    const std::uint8_t* p_;
    const std::uint8_t* end_;
};

// Zigzag for the signed 16-bit clock delta.
std::uint32_t zig(std::int16_t v) { return (std::uint32_t(std::uint16_t(v)) << 1) ^ std::uint32_t(v < 0 ? 0x1FFFF : 0); }
std::int16_t unzig(std::uint32_t v) { return std::int16_t(std::uint16_t((v >> 1) ^ (0u - (v & 1u)))); }

} // namespace

std::vector<std::uint8_t> encode_run(const RunRecord& r) {
    Writer out;
    out.bytes.assign(kMagic, kMagic + 8);
    out.u32(kRunFormatVersion);

    Writer head;
    head.u32(r.road);
    head.u64(r.road_digest);
    head.u8(r.adjust_jumps ? 1 : 0);
    head.u64(std::uint64_t(r.recorded_at));
    head.u16(r.state_hash_version);
    head.str(r.engine);
    head.str(r.content_id);
    head.str(r.player);
    head.str(r.map);
    head.u8(std::uint8_t((r.sound_device == GameplaySoundDevice::PcSpeaker ? 1u : 0u) |
                         (r.sound_silent ? 2u : 0u)));
    head.u16(r.rules_version);
    head.str(r.pack);
    out.chunk("HEAD", head);

    // Runs of ticks sharing the same controls and the same clock delta.
    Writer input;
    input.u32(std::uint32_t(r.ticks.size()));
    if (!r.ticks.empty()) {
        input.u16(r.ticks[0].clock);
        std::size_t i = 0;
        std::uint16_t prev = r.ticks[0].clock;
        while (i < r.ticks.size()) {
            const std::uint8_t controls = r.ticks[i].controls;
            const std::int16_t delta = std::int16_t(std::uint16_t(r.ticks[i].clock - prev));
            std::size_t j = i;
            std::uint16_t clock = prev;
            while (j < r.ticks.size() && r.ticks[j].controls == controls &&
                   std::int16_t(std::uint16_t(r.ticks[j].clock - clock)) == delta) {
                clock = r.ticks[j].clock;
                ++j;
            }
            input.varint(std::uint32_t(j - i));
            input.u8(controls);
            input.varint(zig(delta));
            prev = clock;
            i = j;
        }
    }
    out.chunk("INPT", input);

    Writer checks;
    checks.u32(kRunCheckpointInterval);
    checks.u32(std::uint32_t(r.checkpoints.size()));
    for (std::uint64_t h : r.checkpoints) checks.u64(h);
    out.chunk("CHKP", checks);

    Writer result;
    result.u8(std::uint8_t(r.exit));
    result.u16(r.crash);
    result.u32(r.finish_ticks);
    result.u16(r.fuel);
    result.u16(r.oxygen);
    result.u64(r.final_hash);
    out.chunk("RSLT", result);

    const std::uint32_t crc = crc32(out.bytes);
    Writer tail;
    tail.u32(crc);
    out.chunk("CRC ", tail);
    return out.bytes;
}

RunRecord decode_run(const std::vector<std::uint8_t>& b) {
    if (b.size() < 12 || std::memcmp(b.data(), kMagic, 8) != 0) throw std::runtime_error("not a run file");
    Reader in(b.data(), b.size());
    in.take(8);
    const std::uint32_t version = in.u32();
    if (version > kRunFormatVersion) throw std::runtime_error(newer_version_message("this run file"));
    if (version != kRunFormatVersion) throw std::runtime_error("run file: unsupported version");
    RunRecord r;
    bool head = false, input = false, result = false, crc = false;
    while (in.left() > 0) {
        const std::size_t chunk_start = std::size_t(in.at() - b.data());
        const std::uint8_t* id = in.take(4);
        const std::uint32_t size = in.u32();
        Reader c(in.take(size), size);
        if (std::memcmp(id, "HEAD", 4) == 0) {
            r.road = c.u32();
            r.road_digest = c.u64();
            r.adjust_jumps = c.u8() != 0;
            r.recorded_at = std::int64_t(c.u64());
            r.state_hash_version = c.u16();
            r.engine = c.str();
            r.content_id = c.str();
            r.player = c.str();
            if (c.left() > 0) r.map = c.str();
            if (c.left() > 0) {
                const std::uint8_t sound = c.u8();
                if (sound > 3) throw std::runtime_error("run file: unknown sound device");
                r.sound_device = (sound & 1u) ? GameplaySoundDevice::PcSpeaker : GameplaySoundDevice::SoundBlaster;
                r.sound_silent = (sound & 2u) != 0;
            }
            if (c.left() > 0) r.rules_version = c.u16();
            if (c.left() > 0) r.pack = c.str();
            if (r.rules_version > kGameplayRulesVersion) {
                throw std::runtime_error(newer_version_message("this run (its gameplay rules)"));
            }
            head = true;
        } else if (std::memcmp(id, "INPT", 4) == 0) {
            const std::uint32_t n = c.u32();
            r.ticks.reserve(n);
            if (n) {
                std::uint16_t clock = c.u16();
                bool first = true;
                while (r.ticks.size() < n) {
                    const std::uint32_t count = c.varint();
                    const std::uint8_t controls = c.u8();
                    const std::int16_t delta = unzig(c.varint());
                    if (count == 0 || count > n - r.ticks.size()) throw std::runtime_error("run file: bad input run");
                    for (std::uint32_t k = 0; k < count; ++k) {
                        if (!first) clock = std::uint16_t(clock + delta);
                        else if (delta != 0) throw std::runtime_error("run file: bad first tick");
                        first = false;
                        r.ticks.push_back({controls, clock});
                    }
                }
            }
            input = true;
        } else if (std::memcmp(id, "CHKP", 4) == 0) {
            if (c.u32() != kRunCheckpointInterval) throw std::runtime_error("run file: unsupported checkpoints");
            const std::uint32_t n = c.u32();
            if (std::size_t(n) * 8 != c.left()) throw std::runtime_error("run file: bad checkpoints");
            r.checkpoints.resize(n);
            for (auto& h : r.checkpoints) h = c.u64();
        } else if (std::memcmp(id, "RSLT", 4) == 0) {
            const std::uint8_t exit = c.u8();
            if (exit > std::uint8_t(RunExit::Aborted)) throw std::runtime_error("run file: bad result");
            r.exit = RunExit(exit);
            r.crash = c.u16();
            r.finish_ticks = c.u32();
            r.fuel = c.u16();
            r.oxygen = c.u16();
            r.final_hash = c.u64();
            result = true;
        } else if (std::memcmp(id, "CRC ", 4) == 0) {
            if (c.u32() != crc32(b.data(), chunk_start)) throw std::runtime_error("run file: CRC mismatch");
            if (in.left() != 0) throw std::runtime_error("run file: data after CRC");
            crc = true;
        }
        else if (id[0] >= 'A' && id[0] <= 'Z') {
            // A chunk that changes the run, from a later version.
            throw std::runtime_error(newer_version_message("this run file (section " +
                                                           std::string(reinterpret_cast<const char*>(id), 4) + ")"));
        }
        // Other unknown chunks are optional: skipped.
    }
    if (!head || !input || !result || !crc) throw std::runtime_error("run file: missing chunk");
    return r;
}

std::optional<RunRecord> load_run(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
    try {
        return decode_run(bytes);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void save_run(const std::filesystem::path& file, const RunRecord& run) {
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path());
    const auto bytes = encode_run(run);
    std::filesystem::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        if (!out) throw std::runtime_error("cannot write " + tmp.string());
    }
    std::filesystem::rename(tmp, file);
}

// ------------------------------------------------------------- stepping
GameplayStepper::GameplayStepper(DecodedRoadLevel level, bool adjust_jumps, GameplaySoundGate sound)
    : level_(std::move(level)),
      config_(product_gameplay_config(level_, adjust_jumps)),
      session_(initialize_gameplay_session(config_)),
      sound_(sound) {}

bool GameplayStepper::step(const InputActions& controls, std::uint16_t clock) {
    if (finished_) return false;
    session_.gameplay.clock = clock;
    const auto road_word = [&](const RoadCellResult& cell) { return product_road_word(level_, cell); };
    const auto max_h = [](std::uint16_t s) { return kTargetTunnelProfile.maximum(s); };
    const auto min_h = [](std::uint16_t s) { return kTargetTunnelProfile.minimum(s); };
    const GameplayTickResult tick = gameplay_tick(
        session_.gameplay, session_.persistent, config_, controls, road_word, max_h, min_h,
        [&](const GameplayState& s, const GameplaySfxTape& t) { return sound_.busy(s, t); });
    session_.gameplay = tick.state;
    session_.persistent = tick.persistent;
    last_sfx_ = tick.sfx;
    sound_.after_tick(tick.sfx);
    ++ticks_;
    if (tick.exit == GameplayTickExit::RoadEnd) finished_ = true;
    return true;
}

RunCheck check_run(const RunRecord& run, const DecodedRoadLevel& level) {
    RunCheck check;
    if (run.road_digest != road_digest(level)) {
        check.problem = "recorded on a different version of this road";
        return check;
    }
    if (run.state_hash_version != kStateHashVersion) {
        check.problem = "recorded by an incompatible engine";
        return check;
    }
    if (run.rules_version != kGameplayRulesVersion) {
        check.problem = "recorded under other gameplay rules";
        return check;
    }
    if (run.checkpoints.size() != run.ticks.size() / kRunCheckpointInterval) {
        check.problem = "checkpoint count does not match the run";
        return check;
    }
    GameplayStepper stepper(level, run.adjust_jumps, run.sound_gate());
    std::uint32_t finish = 0;
    for (std::size_t i = 0; i < run.ticks.size(); ++i) {
        check.tick = std::uint32_t(i + 1);
        if (!stepper.step(unpack_controls(run.ticks[i].controls), run.ticks[i].clock)) {
            check.problem = "inputs continue after the road end";
            return check;
        }
        if (stepper.finished() && finish == 0) finish = stepper.ticks();
        if ((i + 1) % kRunCheckpointInterval == 0 &&
            run_state_hash(stepper.state(), stepper.persistent()) !=
                run.checkpoints[(i + 1) / kRunCheckpointInterval - 1]) {
            check.problem = "desynchronised";
            return check;
        }
    }
    const std::uint64_t final_hash =
        run.ticks.empty() ? 0 : run_state_hash(stepper.state(), stepper.persistent());
    if (final_hash != run.final_hash) {
        check.problem = "final state differs";
        return check;
    }
    if (finish != run.finish_ticks || (finish != 0) != run.completed()) {
        check.problem = "result differs";
        return check;
    }
    check.ok = true;
    return check;
}

// ------------------------------------------------------------ recording
RunRecorder::RunRecorder(std::uint32_t road, const DecodedRoadLevel& level, bool adjust_jumps,
                         std::string content_id, std::string map, GameplaySoundGate sound,
                         std::string pack) {
    record_.pack = std::move(pack);
    record_.rules_version = kGameplayRulesVersion;
    record_.sound_device = sound.device();
    record_.sound_silent = sound.silent();
    record_.road = road;
    record_.map = std::move(map);
    record_.road_digest = road_digest(level);
    record_.adjust_jumps = adjust_jumps;
    record_.recorded_at = std::int64_t(std::time(nullptr));
    record_.engine = written_by();
    record_.content_id = std::move(content_id);
    record_.state_hash_version = kStateHashVersion;
}

void RunRecorder::on_tick(const InputActions& controls, std::uint16_t clock,
                          const GameplayTickResult& result) {
    record_.ticks.push_back({pack_controls(controls), clock});
    last_state_ = result.state;
    last_persistent_ = result.persistent;
    if (record_.ticks.size() % kRunCheckpointInterval == 0) {
        record_.checkpoints.push_back(run_state_hash(result.state, result.persistent));
    }
    if (result.exit == GameplayTickExit::RoadEnd && record_.finish_ticks == 0) {
        record_.finish_ticks = std::uint32_t(record_.ticks.size());
    }
}

void RunRecorder::finish(const GameplaySessionResult& result) {
    switch (result.exit) {
    case GameplaySessionExit::RoadCompleted: record_.exit = RunExit::Completed; break;
    case GameplaySessionExit::TerminalCrash: record_.exit = RunExit::Crashed; break;
    case GameplaySessionExit::Aborted: record_.exit = RunExit::Aborted; break;
    }
    record_.crash = static_cast<std::uint16_t>(result.crash);
    if (!record_.completed()) record_.finish_ticks = 0;
    record_.fuel = last_state_.fuel;
    record_.oxygen = last_state_.oxygen;
    record_.final_hash = record_.ticks.empty() ? 0 : run_state_hash(last_state_, last_persistent_);
}

} // namespace skyroads
