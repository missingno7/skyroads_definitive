// SkyRoads Definitive -- headless PortForge oracle tracer (feasibility tool).
//
// Runs the ORIGINAL SKYROADS.EXE (from the PortForge unpoisoned boot
// snapshot) in the PortForge real-mode interpreter, delivers a scripted
// keyboard scancode timeline, and dumps per-physics-tick gameplay state read
// directly from guest memory.
//
// It deliberately bypasses ArtifactV2/ReplaySession provenance (those are
// blocked in skyroads_forged, see MIGRATION.md): this is an observational
// harness, not replay authority. Execution itself is the same DosServices +
// Interpreter + Sound Blaster compatibility projection the Forged oracle tools
// use (tools/oracle_binding.hpp configure_rm_world()).
//
// Sampling: the interpreter's begin_instruction seam fires once per executed
// guest instruction after decode and before any architectural effect, with
// CS:IP still at the instruction. A tick is sampled
//   pre  : when the instruction at 1010:2324 (gameplay fixed-tick entry) is
//          about to execute  -> state BEFORE physics tick n
//   post : when the instruction at 1010:2AF9 (normal tick continuation,
//          `computed_time++`) is about to execute -> state AFTER physics tick n
// Frame counter: hits of 1010:2304 (switch_pages after the Time-change wait)
// since the latest game_body entry (1010:1FD9).
//
// usage: oracle_trace_harness <snapshot> <game_root> <game.json> <script.json>
//        <out.jsonl> [--no-sb] [--max-ms N] [--max-ticks N] [--shots DIR]
//        [--shot-every-ms N] [--frames DIR]
// --frames writes every displayed gameplay frame (at each switch_pages) as
// DIR/s<session>_f<frame>.vga: 64000 indices + the 768-byte six-bit DAC.
// script.json: {"events":[{"time_ms":N | "point":"1FD9","occurrence":K,
//               "delay_ms":D, "scancodes":[..]}...]}
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "src/platform/dos_rm/framebuffer.hpp"
#include "src/platform/dos_rm/services.hpp"
#include "src/platform/dos_rm/snapshot.hpp"
#include "src/platform/dos_rm/sound_blaster_runtime.hpp"
#include "src/arch/x86_16/interp.hpp"
#include "src/core/io.hpp"
#include "src/core/json.hpp"
#include "src/devices/mouse.hpp"
// skyroads_forged/native (pure, header-only) for road identification only
#include "roads_archive.hpp"

namespace {

constexpr uint16_t kCS = 0x1010;
constexpr uint16_t kGameBody = 0x1FD9;
constexpr uint16_t kAfterDisplay = 0x22F8;
constexpr uint16_t kSwitchPages = 0x2304;
constexpr uint16_t kTickEntry = 0x2324;
constexpr uint16_t kRoadEndCall = 0x241B;
// display_road_end (1010:0F05) shows each of its frames with its own
// switch_pages call: display(0), wait_for_time_tick(), then this.
constexpr uint16_t kRoadEndSwitchPages = 0x0F3C;
constexpr uint16_t kTickPost = 0x2AF9;
constexpr uint16_t kGameBodyRet = 0x2B0B;

// DS offsets (skyroads_forged tools/gameplay_tick_oracle.cpp kXxxOffset).
constexpr uint16_t kClock = 0x1600;
// Sound (1993 EXE, gen_sound_fx at 1010:03C2 and sound_fx_playing at 1010:0476).
constexpr uint16_t kSoundFxTime = 0xAF38;   // sound_fx_time = Time at gen_sound_fx
constexpr uint16_t kSilence = 0x451A;       // cfg.silence
constexpr uint16_t kSbPort = 0x0CB6;        // sbport: 0 selects the PC-speaker path
constexpr uint16_t kSoundFxPtr = 0x0BD0;    // Sound_FX_Ptr (near, DS)
constexpr uint16_t kRoadLength = 0x41C0;
constexpr uint16_t kCrashTime = 0x4558;
constexpr uint16_t kGravity = 0x4562;
constexpr uint16_t kOxygenTime = 0x4566;
constexpr uint16_t kSteeringAngle = 0x4568;
constexpr uint16_t kBurningTime = 0x456A;
constexpr uint16_t kCrashType = 0x456E;
constexpr uint16_t kJumpControl = 0x547A;
constexpr uint16_t kFuel = 0x5494;
constexpr uint16_t kSinkVelocity = 0x5496;
constexpr uint16_t kFuelDistance = 0x54A2;
constexpr uint16_t kVerticalAccel = 0x54AA;
constexpr uint16_t kForwardVelocity = 0x54AC;
constexpr uint16_t kThrottle = 0x9330;
constexpr uint16_t kVerticalVelocity = 0x9336;
constexpr uint16_t kSteer = 0x95F4;
constexpr uint16_t kTrack = 0x9618;
constexpr uint16_t kCross = 0xAF1C;
constexpr uint16_t kHeight = 0xAF2C;
constexpr uint16_t kOxygen = 0xB13C;
constexpr uint16_t kControlDevice = 0x95F6; // port_snapshot_bridge.cpp
// game_body BP frame (gameplay_tick_oracle.cpp kXxxBp)
constexpr int kComputedTimeBp = -2;
constexpr int kOnGroundBp = -12;
constexpr int kJumpingBp = -8;

struct Event {
    std::optional<uint64_t> time_ns;
    std::optional<uint16_t> point;
    uint64_t occurrence = 0;
    uint64_t delay_ns = 0;
    std::vector<uint8_t> scancodes;
    bool armed = false;      // point reached, waiting for delay
    uint64_t due_ns = 0;
    bool done = false;
    std::string desc;
};

int16_t s16(uint16_t v) { return static_cast<int16_t>(v); }
int32_t s32(uint32_t v) { return static_cast<int32_t>(v); }

void write_bmp(const std::string& path, const pf::rm::Frame& f) {
    if (f.rgb.empty()) return;
    const int w = f.width, h = f.height;
    const int row = (w * 3 + 3) & ~3;
    const uint32_t size = 54 + row * h;
    std::vector<uint8_t> out(size, 0);
    auto put32 = [&](int o, uint32_t v) {
        for (int i = 0; i < 4; ++i) out[o + i] = (v >> (8 * i)) & 0xFF;
    };
    out[0] = 'B'; out[1] = 'M'; put32(2, size); put32(10, 54); put32(14, 40);
    put32(18, w); put32(22, h); out[26] = 1; out[28] = 24; put32(34, row * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t* c = &f.rgb[(static_cast<size_t>(y) * w + x) * 3];
            uint8_t* d = &out[54 + (h - 1 - y) * row + x * 3];
            d[0] = c[2]; d[1] = c[1]; d[2] = c[0];
        }
    std::FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return;
    std::fwrite(out.data(), 1, out.size(), fp);
    std::fclose(fp);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 6) {
        std::fprintf(stderr,
                     "usage: oracle_trace_harness <snapshot> <game_root> "
                     "<game.json> <script.json> <out.jsonl> [--no-sb] "
                     "[--max-ms N] [--max-ticks N] [--shots DIR] "
                     "[--shot-every-ms N] [--frames DIR]\n");
        return 2;
    }
    try {
        const std::filesystem::path snapshot = argv[1];
        const std::filesystem::path game_root = argv[2];
        const std::filesystem::path game_json = argv[3];
        const std::filesystem::path script_path = argv[4];
        const std::string out_path = argv[5];
        bool use_sb = true;
        uint64_t max_ns = 600ull * 1'000'000'000ull;
        uint64_t max_ticks = ~0ull;
        std::string shots_dir;
        uint64_t shot_every_ns = 0;
        std::string frames_dir;
        uint64_t stop_after_sessions = 0;
        for (int i = 6; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--no-sb") use_sb = false;
            else if (a == "--max-ms" && i + 1 < argc)
                max_ns = std::stoull(argv[++i]) * 1'000'000ull;
            else if (a == "--max-ticks" && i + 1 < argc)
                max_ticks = std::stoull(argv[++i]);
            else if (a == "--stop-after-sessions" && i + 1 < argc)
                stop_after_sessions = std::stoull(argv[++i]);
            else if (a == "--shots" && i + 1 < argc) shots_dir = argv[++i];
            else if (a == "--shot-every-ms" && i + 1 < argc)
                shot_every_ns = std::stoull(argv[++i]) * 1'000'000ull;
            else if (a == "--frames" && i + 1 < argc) frames_dir = argv[++i];
            else throw std::runtime_error("unknown argument " + a);
        }

        // ---- script ----------------------------------------------------
        std::vector<Event> events;
        {
            const pf::json::Value script =
                pf::json::parse(pf::io::read_file(script_path));
            for (const auto& ev : script.get("events").as_array()) {
                Event e;
                if (ev.find("time_ms"))
                    e.time_ns = static_cast<uint64_t>(
                        ev.get("time_ms").as_int()) * 1'000'000ull;
                if (ev.find("point"))
                    e.point = static_cast<uint16_t>(std::stoul(
                        ev.get("point").as_string(), nullptr, 16));
                if (ev.find("occurrence"))
                    e.occurrence = static_cast<uint64_t>(
                        ev.get("occurrence").as_int());
                if (ev.find("delay_ms"))
                    e.delay_ns = static_cast<uint64_t>(
                        ev.get("delay_ms").as_int()) * 1'000'000ull;
                for (const auto& sc : ev.get("scancodes").as_array())
                    e.scancodes.push_back(
                        static_cast<uint8_t>(sc.as_int()));
                if (ev.find("desc")) e.desc = ev.get("desc").as_string();
                events.push_back(e);
            }
        }

        // ---- world (mirrors skyroads_forged oracle configure_rm_world) --
        pf::Machine m = pf::load_snapshot(snapshot);
        pf::services::DosServices dos(game_root);
        pf::devices::SoundBlaster sb;
        if (use_sb)
            pf::rm::attach_project_sound_blaster_runtime(sb, m, dos, game_json);
        else
            dos.attach(m);
        const pf::json::Value snapshot_devices =
            pf::load_snapshot_devices(snapshot);
        if (pf::snapshot_has_device_state(snapshot_devices))
            dos.devices_from_json(snapshot_devices);
        pf::devices::configure_mouse_from_game_json(dos.mouse,
                                                    game_json.string());
        const pf::rm::RenderFacts render_facts = pf::rm::load_render_facts(
            pf::json::parse(pf::io::read_file(game_json)));

        pf::oracle::Interpreter interp(m);
        interp.int_handler = [&](pf::Machine& mm, uint8_t n) {
            dos.interrupt(mm, n);
        };
        interp.port_in = [&](pf::Machine& mm, uint16_t p, int b) {
            return dos.port_read(mm, p, b);
        };
        interp.port_out = [&](pf::Machine& mm, uint16_t p, uint16_t v, int b) {
            dos.port_write(mm, p, v, b);
        };
        interp.prepare_instruction = [&] { dos.pre_step(m); };

        std::FILE* out = std::fopen(out_path.c_str(), "wb");
        if (!out) throw std::runtime_error("cannot open " + out_path);

        std::map<uint16_t, uint64_t> point_hits;
        uint64_t session = 0;        // game_body entries
        int64_t frame = -1;          // 2304 hits in current game_body - 1
        uint64_t tick = 0;           // 2324 hits in current game_body
        uint64_t total_ticks = 0;
        bool in_body = false;
        bool pending_pre = false;
        std::string pre_json;
        uint64_t key_events = 0;
        uint64_t pending_armed = 0;
        auto next_time_event = [&]() {
            uint64_t due = ~0ull;
            for (const Event& e : events)
                if (!e.done && e.time_ns && !e.point && *e.time_ns < due)
                    due = *e.time_ns;
            return due;
        };
        uint64_t next_time_due = next_time_event();
        bool stop = false;
        uint64_t next_shot = shot_every_ns;
        uint64_t shot_index = 0;

        auto now_ns = [&] { return dos.machine_time_ticks(); };
        auto rd16 = [&](uint16_t off) { return m.memory.read16(m.cpu.ds, off); };
        auto rd32 = [&](uint16_t off) {
            return static_cast<uint32_t>(rd16(off)) |
                   (static_cast<uint32_t>(
                        rd16(static_cast<uint16_t>(off + 2))) << 16);
        };
        const skyroads::RoadsArchive roads_archive = [&] {
            const std::string raw = pf::io::read_file(game_root / "ROADS.LZS");
            return skyroads::RoadsArchive::parse(
                std::vector<uint8_t>(raw.begin(), raw.end()));
        }();
        // Match the live guest road table (DS:162C) and level config against
        // every ROADS.LZS entry (archive 0 = attract road, playable n = n+1),
        // as skyroads_forged tools/port_snapshot_bridge.cpp does.
        auto identify_road = [&]() -> std::string {
            std::ostringstream o;
            o << "[";
            bool first = true;
            for (std::size_t idx = 0; idx <= skyroads::kPlayableLevelCount;
                 ++idx) {
                skyroads::DecodedRoadLevel level;
                try { level = roads_archive.decode(idx); }
                catch (const std::exception&) { continue; }
                if (level.rows.size() != rd16(kRoadLength) ||
                    level.config.gravity != rd16(kGravity) ||
                    level.config.oxygen_time != rd16(kOxygenTime) ||
                    level.config.fuel_distance != rd16(kFuelDistance))
                    continue;
                bool equal = true;
                for (std::size_t row = 0; equal && row < level.rows.size();
                     ++row)
                    for (std::size_t lane = 0; lane < skyroads::kRoadLanes;
                         ++lane)
                        if (rd16(static_cast<uint16_t>(
                                skyroads::kRoadTableBase +
                                row * skyroads::kRoadRowBytes + lane * 2u)) !=
                            level.rows[row][lane]) {
                            equal = false;
                            break;
                        }
                if (equal) { o << (first ? "" : ",") << idx; first = false; }
            }
            o << "]";
            return o.str();
        };
        auto bpw = [&](int d) {
            return m.memory.read16(
                m.cpu.ss, static_cast<uint16_t>(
                              static_cast<int32_t>(m.cpu.bp) + d));
        };
        auto state_json = [&]() {
            std::ostringstream o;
            o << "\"x\":" << rd32(kTrack)
              << ",\"y\":" << rd16(kCross)
              << ",\"z\":" << rd16(kHeight)
              << ",\"vx\":" << s32(rd32(kForwardVelocity))
              << ",\"fuel\":" << rd16(kFuel)
              << ",\"oxygen\":" << rd16(kOxygen)
              << ",\"steering_angle\":" << s16(rd16(kSteeringAngle))
              << ",\"vertical_velocity\":" << s16(rd16(kVerticalVelocity))
              << ",\"sink_velocity\":" << s16(rd16(kSinkVelocity))
              << ",\"vertical_acceleration\":" << s16(rd16(kVerticalAccel))
              << ",\"crash\":" << rd16(kCrashType)
              << ",\"crash_time\":" << rd16(kCrashTime)
              << ",\"burning_time\":" << rd16(kBurningTime)
              << ",\"clock\":" << rd16(kClock)
              << ",\"sound_fx_time\":" << rd16(kSoundFxTime)
              << ",\"speaker_word\":" << rd16(rd16(kSoundFxPtr))
              << ",\"sbport\":" << rd16(kSbPort)
              << ",\"silence\":" << rd16(kSilence)
              << ",\"computed_time\":" << bpw(kComputedTimeBp)
              << ",\"on_ground\":" << bpw(kOnGroundBp)
              << ",\"jumping\":" << bpw(kJumpingBp)
              << ",\"in_throttle\":" << s16(rd16(kThrottle))
              << ",\"in_steer\":" << s16(rd16(kSteer))
              << ",\"in_jump\":" << rd16(kJumpControl);
            return o.str();
        };
        // A mode 13h frame as the program left it: 64000 palette indices
        // from A000:0000, then the DAC as 256 x 3 six-bit components.
        auto write_frame = [&](const std::string& dir, uint64_t s, int64_t f) {
            if ((dos.video_mode & 0x7F) != 0x13)
                throw std::runtime_error("--frames needs mode 13h");
            std::vector<uint8_t> bytes(64000 + 768);
            const auto& mem = m.memory.bytes();
            std::memcpy(bytes.data(), &mem[0xA0000], 64000);
            for (int i = 0; i < 256; ++i)
                for (int k = 0; k < 3; ++k)
                    bytes[64000 + i * 3 + k] =
                        static_cast<uint8_t>((dos.vga_palette[i][k] >> 2) & 0x3F);
            char name[64];
            std::snprintf(name, sizeof name, "/s%llu_f%05lld.vga",
                          static_cast<unsigned long long>(s),
                          static_cast<long long>(f));
            std::FILE* fp = std::fopen((dir + name).c_str(), "wb");
            if (!fp) throw std::runtime_error("cannot write " + dir + name);
            std::fwrite(bytes.data(), 1, bytes.size(), fp);
            std::fclose(fp);
        };
        auto log_line = [&](const std::string& s) {
            std::fputs(s.c_str(), out);
            std::fputc('\n', out);
        };
        auto deliver = [&](Event& e, const char* why) {
            for (uint8_t sc : e.scancodes) dos.deliver_scancode(sc);
            key_events += e.scancodes.size();
            e.done = true;
            std::ostringstream o;
            o << "{\"type\":\"input\",\"t_ns\":" << now_ns()
              << ",\"why\":\"" << why << "\",\"desc\":\"" << e.desc
              << "\",\"session\":" << session << ",\"frame\":" << frame
              << ",\"next_tick\":" << tick << ",\"scancodes\":[";
            for (size_t i = 0; i < e.scancodes.size(); ++i)
                o << (i ? "," : "") << static_cast<int>(e.scancodes[i]);
            o << "]}";
            log_line(o.str());
            std::fprintf(stderr, "input @%.3fs %s session=%llu frame=%lld: %s\n",
                         now_ns() / 1e9, why,
                         static_cast<unsigned long long>(session),
                         static_cast<long long>(frame), e.desc.c_str());
        };

        interp.begin_instruction = [&](const pf::ir::SemanticInstr& ins) {
            if (m.cpu.cs == kCS) {
                const uint16_t ip = m.cpu.ip;
                switch (ip) {
                case kGameBody: case kAfterDisplay: case kSwitchPages:
                case kTickEntry: case kRoadEndCall: case kTickPost:
                case kGameBodyRet: {
                    const uint64_t occ = point_hits[ip]++;
                    for (Event& e : events)
                        if (!e.done && !e.armed && e.point && *e.point == ip &&
                            e.occurrence == occ) {
                            e.armed = true;
                            ++pending_armed;
                            e.due_ns = now_ns() + e.delay_ns;
                        }
                    break;
                }
                default: break;
                }
                if (ip == kGameBody) {
                    ++session; frame = -1; tick = 0; in_body = true;
                    std::ostringstream o;
                    o << "{\"type\":\"game_body_enter\",\"session\":" << session
                      << ",\"t_ns\":" << now_ns() << "}";
                    log_line(o.str());
                    std::fprintf(stderr, "game_body enter #%llu @%.3fs\n",
                                 static_cast<unsigned long long>(session),
                                 now_ns() / 1e9);
                } else if (ip == kSwitchPages && in_body) {
                    ++frame;
                    // The finished frame: display() and display_controls()
                    // have drawn it into A000h, switch_pages() shows it.
                    if (!frames_dir.empty()) write_frame(frames_dir, session, frame);
                } else if (ip == kRoadEndSwitchPages && in_body) {
                    // A road-end frame, numbered on from the gameplay frames.
                    ++frame;
                    if (!frames_dir.empty()) write_frame(frames_dir, session, frame);
                } else if (ip == kTickEntry && in_body) {
                    if (tick == 0) {
                        std::ostringstream o;
                        o << "{\"type\":\"road\",\"session\":" << session
                          << ",\"road_archive_matches\":" << identify_road()
                          << ",\"road_length\":" << rd16(kRoadLength)
                          << ",\"gravity\":" << rd16(kGravity)
                          << ",\"oxygen_time\":" << rd16(kOxygenTime)
                          << ",\"fuel_distance\":" << rd16(kFuelDistance)
                          << ",\"control_device\":" << rd16(kControlDevice)
                          << "}";
                        log_line(o.str());
                    }
                    pre_json = state_json();
                    pending_pre = true;
                } else if ((ip == kTickPost || ip == kRoadEndCall) && in_body &&
                           pending_pre) {
                    std::ostringstream o;
                    o << "{\"type\":\"tick\",\"session\":" << session
                      << ",\"tick\":" << tick << ",\"frame\":" << frame
                      << ",\"t_ns\":" << now_ns()
                      << ",\"irq0\":" << dos.irq0_deliveries
                      << ",\"exit\":\""
                      << (ip == kTickPost ? "normal" : "road_end_call")
                      << "\"," << state_json() << ",\"pre\":{" << pre_json
                      << "}}";
                    log_line(o.str());
                    pending_pre = false;
                    ++tick;
                    ++total_ticks;
                    if (total_ticks >= max_ticks) stop = true;
                } else if (ip == kGameBodyRet && in_body) {
                    in_body = false;
                    if (stop_after_sessions && session >= stop_after_sessions)
                        stop = true;
                    std::ostringstream o;
                    o << "{\"type\":\"game_body_return\",\"session\":" << session
                      << ",\"t_ns\":" << now_ns() << ",\"ticks\":" << tick
                      << ",\"ax\":" << m.cpu.ax << ",\"crash\":"
                      << rd16(kCrashType) << "}";
                    log_line(o.str());
                    std::fprintf(stderr,
                                 "game_body return #%llu @%.3fs ticks=%llu\n",
                                 static_cast<unsigned long long>(session),
                                 now_ns() / 1e9,
                                 static_cast<unsigned long long>(tick));
                }
            }
            dos.begin_cpu_instruction(ins);
        };

        // header
        {
            std::ostringstream o;
            o << "{\"type\":\"header\",\"snapshot\":\""
              << snapshot.filename().string() << "\",\"sound_blaster\":"
              << (use_sb ? "true" : "false") << ",\"entry\":\"" << std::hex
              << m.cpu.cs << ":" << m.cpu.ip << std::dec << "\"}";
            log_line(o.str());
        }

        const uint64_t t0 = now_ns();
        uint64_t next_report = 10'000'000'000ull;
        int rc = 0;
        uint64_t input_waits = 0;
        uint64_t next_pcm = (now_ns() / 5'000'000ull + 1) * 5'000'000ull;
        std::vector<int16_t> pcm_scratch;
        try {
            while (!stop && now_ns() - t0 < max_ns) {
                // scripted input at instruction boundaries
                const uint64_t t = now_ns();
                if (pending_armed || t >= next_time_due) {
                    for (Event& e : events) {
                        if (e.done) continue;
                        if (e.time_ns && !e.point && t >= *e.time_ns)
                            deliver(e, "time");
                        else if (e.armed && t >= e.due_ns) {
                            deliver(e, "point");
                            --pending_armed;
                        }
                    }
                    next_time_due = next_time_event();
                }
                if (shot_every_ns && !shots_dir.empty() && t >= next_shot) {
                    char name[64];
                    std::snprintf(name, sizeof name, "/shot_%04llu_%06llums.bmp",
                                  static_cast<unsigned long long>(shot_index++),
                                  static_cast<unsigned long long>(t / 1000000));
                    write_bmp(shots_dir + name,
                              pf::rm::compose(m, dos, render_facts));
                    next_shot += shot_every_ns;
                }
                try {
                    interp.step();
                } catch (const pf::services::BlockedOnInput& blocked) {
                    // Port of PortForge FrameDriver::service_input_wait():
                    // DOS AH=01/07/08 and INT 16h/00 are interruptible waits;
                    // the service rewound CS:IP onto the INT. Idle machine
                    // time to the next interrupt / scripted input / PCM cut.
                    const pf::dos::MachineTime tnow = dos.machine_time();
                    dos.advance_without_cpu_to(tnow);
                    ++input_waits;
                    if (!dos.interrupt_request_pending()) {
                        uint64_t deadline = ~0ull;
                        if (const auto irq =
                                dos.next_input_wait_interrupt_deadline())
                            deadline = irq->ticks;
                        for (const Event& e : events)
                            if (!e.done && e.time_ns && !e.point &&
                                *e.time_ns < deadline)
                                deadline = std::max(*e.time_ns, tnow.ticks);
                        if (use_sb && next_pcm < deadline) deadline = next_pcm;
                        if (deadline == ~0ull)
                            throw std::runtime_error(
                                std::string("input wait with no future "
                                            "interrupt or input: ") +
                                blocked.what());
                        if (!m.cpu.get_flag(pf::flag::IF) &&
                            deadline != ~0ull) {
                            // interrupts masked: only scripted input can
                            // release the wait
                        }
                        if (deadline > tnow.ticks)
                            dos.advance_without_cpu_to(
                                pf::dos::MachineTime{deadline});
                    }
                }
                if (use_sb && now_ns() >= next_pcm) {
                    // Same publication cadence as PortForge pf_run: the SB
                    // renderer must be drained at least every 10 s of
                    // machine time; samples are discarded (headless).
                    sb.render_now();
                    pcm_scratch.clear();
                    sb.render_drain(pcm_scratch);
                    next_pcm = (now_ns() / 5'000'000ull + 1) * 5'000'000ull;
                }
                if (m.halted) throw std::runtime_error("guest halted");
                if (now_ns() >= next_report) {
                    std::fprintf(stderr, "  ... guest %.1fs, %llu Minstr, at "
                                 "%04X:%04X ticks=%llu\n",
                                 now_ns() / 1e9,
                                 static_cast<unsigned long long>(
                                     m.guest_instructions / 1000000),
                                 m.cpu.cs, m.cpu.ip,
                                 static_cast<unsigned long long>(total_ticks));
                    next_report += 10'000'000'000ull;
                }
            }
        } catch (const pf::services::BlockedOnInput& e) {
            std::fprintf(stderr, "blocked on input: %s\n", e.what());
            rc = 3;
        } catch (const pf::services::ProgramExit& e) {
            std::fprintf(stderr, "program exited code %d\n", e.code);
        }
        if (!shots_dir.empty())
            write_bmp(shots_dir + "/final.bmp",
                      pf::rm::compose(m, dos, render_facts));
        {
            std::ostringstream o;
            o << "{\"type\":\"end\",\"t_ns\":" << now_ns()
              << ",\"guest_instructions\":" << m.guest_instructions
              << ",\"total_ticks\":" << total_ticks
              << ",\"key_events\":" << key_events
              << ",\"input_waits\":" << input_waits << ",\"irq0\":"
              << dos.irq0_deliveries << ",\"cs\":" << m.cpu.cs
              << ",\"ip\":" << m.cpu.ip << "}";
            log_line(o.str());
        }
        std::fclose(out);
        std::fprintf(stderr, "done: guest %.3fs, %llu ticks\n", now_ns() / 1e9,
                     static_cast<unsigned long long>(total_ticks));
        return rc;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "oracle_trace_harness: FAILURE: %s\n", e.what());
        return 1;
    }
}
