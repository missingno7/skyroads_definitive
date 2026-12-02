#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "product_config.hpp"
#include "product_flow.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

template <typename Exception, typename Action>
void check_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << message
                  << " (wrong exception: " << error.what() << ")\n";
        ++failures;
        return;
    }
    std::cerr << "FAIL: " << message << " (no exception)\n";
    ++failures;
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path);
    input.seekg(0, std::ios::end);
    const std::streamoff end = input.tellg();
    if (end < 0) throw std::runtime_error("cannot size " + path);
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(end));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) throw std::runtime_error("cannot read " + path);
    return bytes;
}

bool has_effect(
    const skyroads::ProductFlowEffects& effects,
    skyroads::ProductFlowEffectKind kind,
    uint16_t value) {
    return std::any_of(
        effects.begin(), effects.end(),
        [&](const skyroads::ProductFlowEffect& effect) {
            return effect.kind == kind && effect.value == value;
        });
}

skyroads::ProductFlowEffects press(
    skyroads::ProductFlow& flow,
    skyroads::ProductFlowInput command,
    uint16_t random_sample = 0) {
    return flow.input({command, true}, random_sample);
}

void test_config(const std::vector<uint8_t>& shipped) {
    check(
        skyroads::kProductConfigBytes == 66,
        "target config shape must remain 66 bytes");
    check(
        shipped.size() == skyroads::kProductConfigBytes,
        "shipped SKYROADS.CFG must contain 66 bytes");

    const skyroads::ProductConfig empty;
    check(
        skyroads::product_config_checksum(empty) == 528,
        "zero config checksum must be 1+...+32 = 528");

    const skyroads::ProductConfigLoad shipped_load =
        skyroads::load_product_config(shipped);
    check(
        shipped_load.status ==
            skyroads::ProductConfigLoadStatus::Accepted &&
            shipped_load.stored_checksum == 528 &&
            shipped_load.computed_checksum == 528 &&
            shipped_load.value.road_completed[0] == 1,
        "shipped progress marker must pass the target's weak checksum");

    skyroads::ProductConfig config;
    config.control_device = 2;
    config.silence = 7;
    for (std::size_t index = 0;
         index < config.road_completed.size(); ++index) {
        config.road_completed[index] =
            static_cast<uint16_t>(index * 257u + 3u);
    }
    const std::vector<uint8_t> encoded =
        skyroads::encode_product_config(config);
    const skyroads::ProductConfigLoad decoded =
        skyroads::load_product_config(encoded);
    check(
        decoded.accepted() && decoded.value == config,
        "encoded config must round-trip all raw target words");

    for (std::size_t offset :
         std::array<std::size_t, 2>{{0, 2}}) {
        std::vector<uint8_t> mutant = encoded;
        mutant[offset] ^= 0x80u;
        check(
            skyroads::load_product_config(mutant).status ==
                skyroads::ProductConfigLoadStatus::ChecksumMismatch,
            "single-byte config mutation must reject at byte " +
                std::to_string(offset));
    }
    for (std::size_t offset :
         std::array<std::size_t, 3>{{5, 27, 65}}) {
        std::vector<uint8_t> mutant = encoded;
        mutant[offset] ^= 0x80u;
        check(
            skyroads::load_product_config(mutant).accepted(),
            "target checksum blind spot must preserve mutation at byte " +
                std::to_string(offset));
    }
    check(
        skyroads::load_product_config(nullptr, 0).status ==
            skyroads::ProductConfigLoadStatus::Missing,
        "missing config must use zero fallback");
    check_throws<std::invalid_argument>(
        [] { (void)skyroads::load_product_config(nullptr, 1); },
        "non-empty null config must fail");
    check(
        skyroads::load_product_config(
            encoded.data(), encoded.size() - 1u).status ==
            skyroads::ProductConfigLoadStatus::WrongSize,
        "short config must use zero fallback");

    skyroads::ProductConfig progress;
    progress.road_completed[4] = 0xFFFFu;
    progress.record_completion(4);
    check(
        progress.road_completed[4] == 0,
        "target completion counter must wrap as uint16_t");
    check_throws<std::out_of_range>(
        [&] { progress.record_completion(30); },
        "completion outside 30 levels must fail");
}

void test_manifest() {
    std::set<std::string> names;
    std::size_t worlds = 0;
    std::size_t mutable_files = 0;
    for (const auto& resource :
         skyroads::kProductResourceManifest) {
        check(
            resource.name != nullptr &&
                names.insert(resource.name).second,
            "resource manifest names must be non-null and unique");
        if (resource.stage ==
            skyroads::ProductResourceStage::WorldOnDemand) {
            ++worlds;
        }
        if (resource.mutable_user_data) ++mutable_files;
    }
    check(
        names.size() == 28 && worlds == 10 &&
            mutable_files == 1,
        "manifest must classify 27 immutable runtime assets "
        "and one mutable config");
    const auto* config =
        skyroads::find_product_resource("SKYROADS.CFG");
    check(
        config != nullptr && !config->required_for_full_product &&
            config->mutable_user_data,
        "config must be optional mutable user data");
    check(
        skyroads::find_product_resource("SKYROADS.EXE") == nullptr &&
            skyroads::find_product_resource("LOGO.PCX") == nullptr,
        "executable and unused logo must not be runtime resources");
}

void test_clock_and_music_selection() {
    skyroads::ProductFixedClock clock;
    check(
        clock.advance_nanoseconds(500000000) == 18 &&
            clock.advance_nanoseconds(500000000) == 18 &&
            clock.logical_ticks() == 36 &&
            clock.remainder() == 0,
        "two half seconds must produce exactly 36 logical ticks");
    skyroads::ProductFixedClock fractional;
    uint64_t ticks = 0;
    for (unsigned index = 0; index < 36; ++index) {
        ticks += fractional.advance_nanoseconds(27777777);
    }
    ticks += fractional.advance_nanoseconds(28);
    check(
        ticks == 36 && fractional.remainder() == 0,
        "rational clock must retain sub-tick remainder without drift");

    for (uint16_t sample = 0; sample < 256; ++sample) {
        const uint16_t base = static_cast<uint16_t>(sample % 9u);
        check(
            skyroads::target_road_music_index(sample, -1, 9) == base,
            "first road music must be random modulo nine");
        check(
            skyroads::target_road_music_index(sample, base, 9) ==
                static_cast<uint16_t>((base + 1u) % 9u),
            "immediate road music repeat must advance modulo nine");
    }
}

void test_intro_and_menus() {
    skyroads::ProductFlow attract;
    check(
        has_effect(
            attract.start(),
            skyroads::ProductFlowEffectKind::PlaySong, 0),
        "startup must select intro song zero");
    auto effects = attract.finish_intro(false);
    check(
        attract.screen() ==
                skyroads::ProductFlowScreen::AttractGameplay &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::StartAttractLevel,
                0),
        "unskipped intro must route to attract road zero");
    effects = attract.finish_game(
        skyroads::ProductGameResult::WallCrash);
    check(
        attract.screen() == skyroads::ProductFlowScreen::Intro &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::EnterIntro, 0),
        "completed/crashed attract run must route back to intro");
    (void)attract.finish_intro(false);
    effects = attract.finish_game(
        skyroads::ProductGameResult::Abort);
    check(
        attract.screen() ==
                skyroads::ProductFlowScreen::MainMenu &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::DrawMainMenu, 1),
        "aborted attract run must open the main menu");

    skyroads::ProductFlow flow({}, 2);
    (void)flow.start();
    effects = flow.finish_intro(true);
    check(
        flow.screen() == skyroads::ProductFlowScreen::MainMenu &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::DrawMainMenu, 0) &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::PlaySong, 2) &&
            flow.current_song() == 2,
        "a ten-song archive (1993) must enter its menu with song two");

    // Without an edition, the layout follows the archive's size.
    auto menu_song = [](skyroads::ProductFlow f) {
        const auto menu = f.finish_intro(true);
        return has_effect(menu, skyroads::ProductFlowEffectKind::PlaySong, f.current_song())
                   ? int(f.current_song())
                   : -1;
    };
    check(menu_song(skyroads::ProductFlow({}, 2, skyroads::kFullMusicSongCount)) == 1,
          "a fourteen-song archive must default to menu song one");
    check(menu_song(skyroads::ProductFlow({}, 3, skyroads::kBetaMusicSongCount)) == 1,
          "the eight-song beta archive must default to menu song one");

    // The executable decides: the German builds play the 1993 songs from
    // their fourteen-song archive.
    check(menu_song(skyroads::ProductFlow({}, 2, skyroads::kFullMusicSongCount,
                                          skyroads::kMusicLayout1993)) == 2,
          "the German layout must play menu song two");
    {
        skyroads::ProductFlow german({}, 2, skyroads::kFullMusicSongCount,
                                     skyroads::kMusicLayout1993);
        (void)german.finish_intro(true);
        (void)german.input({skyroads::ProductFlowInput::Confirm, true}, 0);
        bool in_range = true;
        for (uint16_t sample = 0; sample < 256; ++sample) {
            skyroads::ProductFlow g = german;
            (void)g.input({skyroads::ProductFlowInput::Confirm, true}, sample);
            in_range = in_range && g.current_song() >= 1 && g.current_song() <= 9;
        }
        check(in_range, "German road songs must be 1..9");
    }
    {
        skyroads::ProductFlow beta({}, 3, skyroads::kBetaMusicSongCount,
                                   skyroads::kMusicLayoutBeta);
        (void)beta.finish_intro(true);
        (void)beta.input({skyroads::ProductFlowInput::Confirm, true}, 0);
        bool in_range = true;
        for (uint16_t sample = 0; sample < 256; ++sample) {
            skyroads::ProductFlow g = beta;
            (void)g.input({skyroads::ProductFlowInput::Confirm, true}, sample);
            in_range = in_range && g.current_song() >= 2 && g.current_song() <= 7;
        }
        check(in_range, "beta road songs must be 2..7");
    }
    check_throws<std::invalid_argument>(
        [] { skyroads::ProductFlow({}, 3, skyroads::kBetaMusicSongCount, skyroads::kMusicLayoutXmas); },
        "a layout naming songs the archive lacks must be refused");
    check_throws<std::invalid_argument>(
        [] { skyroads::ProductFlow({}, 3, 9); },
        "an unsupported music song count must be refused");

    check(
        skyroads::target_road_music_index(11, -1, 12) == 11 &&
            skyroads::target_road_music_index(11, 11, 12) == 0,
        "full music archive must select all twelve road songs");

    // sky2.c rnd() yields one byte, so the twelve road songs come out of
    // 256 equally likely samples: songs 0-3 have 22 chances, 4-11 have 21.
    {
        std::array<int, 12> chances{};
        for (uint16_t sample = 0; sample < 256; ++sample) {
            ++chances[skyroads::target_road_music_index(sample, -1, 12)];
        }
        bool bias = true;
        for (std::size_t song = 0; song < chances.size(); ++song) {
            bias = bias && chances[song] == (song < 4 ? 22 : 21);
        }
        check(bias, "road music keeps the one-byte rnd() bias");

        skyroads::ProductTimerNoise a(7);
        skyroads::ProductTimerNoise b(7);
        skyroads::ProductTimerNoise other(8);
        std::array<int, 256> seen{};
        bool same = true;
        bool differs = false;
        int last = -1;
        bool repeats = false;
        for (int i = 0; i < 256 * 200; ++i) {
            const uint16_t value = a.next();
            same = same && value == b.next();
            differs = differs || value != other.next();
            if (value > 255) throw std::runtime_error("timer noise is one byte");
            ++seen[value];
            const int song = skyroads::target_road_music_index(value, last, 12);
            repeats = repeats || song == last;
            last = song;
        }
        check(same && differs, "timer noise repeats only for the same seed");
        const auto [low, high] = std::minmax_element(seen.begin(), seen.end());
        check(*low > 120 && *high < 290, "timer noise covers every byte evenly");
        check(!repeats, "a road song never plays twice in a row");
    }

    (void)press(flow, skyroads::ProductFlowInput::Down);
    effects = press(flow, skyroads::ProductFlowInput::Confirm);
    check(
        flow.screen() == skyroads::ProductFlowScreen::Settings &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::DrawSettings, 0),
        "main-menu item one must enter settings");

    (void)press(flow, skyroads::ProductFlowInput::Down);
    check(
        flow.settings_cursor() == 3,
        "settings down from keyboard must select sound-on");
    (void)press(flow, skyroads::ProductFlowInput::Right);
    (void)press(flow, skyroads::ProductFlowInput::Confirm);
    check(
        flow.settings_cursor() == 4 && flow.config().silence == 1,
        "settings item four must enable silence");
    (void)press(flow, skyroads::ProductFlowInput::Up);
    (void)press(flow, skyroads::ProductFlowInput::Confirm);
    check(
        flow.settings_cursor() == 1 &&
            flow.config().control_device == 1,
        "settings up from silence must select joystick");
    effects = press(flow, skyroads::ProductFlowInput::Back);
    check(
        flow.screen() == skyroads::ProductFlowScreen::MainMenu &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::SaveConfig, 0),
        "leaving settings must persist config");

    (void)press(flow, skyroads::ProductFlowInput::Down);
    effects = press(flow, skyroads::ProductFlowInput::Confirm);
    check(
        flow.screen() == skyroads::ProductFlowScreen::Help &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::DrawHelpPage, 0),
        "main-menu item two must enter help");
    effects = press(flow, skyroads::ProductFlowInput::Confirm);
    check(
        flow.help_page() == 1 &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::DrawHelpPage, 1),
        "help confirm must advance a page");
    effects = press(flow, skyroads::ProductFlowInput::Skip);
    check(
        flow.screen() == skyroads::ProductFlowScreen::MainMenu &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::DrawMainMenu, 2),
        "last help page must return to menu");
    effects = press(flow, skyroads::ProductFlowInput::Back);
    check(
        flow.screen() == skyroads::ProductFlowScreen::Exit &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::Quit, 0),
        "main-menu back must quit");
}

void test_level_flow() {
    skyroads::ProductFlow flow;
    (void)flow.start();
    (void)flow.finish_intro(true);
    auto effects = press(flow, skyroads::ProductFlowInput::Confirm);
    check(
        flow.screen() ==
                skyroads::ProductFlowScreen::LevelSelect &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::DrawLevelSelect,
                0),
        "main-menu start must enter level selection");

    (void)press(flow, skyroads::ProductFlowInput::Right);
    check(
        flow.selected_level() == 15,
        "level-select right must cross to the second 15-level page");
    (void)press(flow, skyroads::ProductFlowInput::Down);
    (void)press(flow, skyroads::ProductFlowInput::Left);
    check(
        flow.selected_level() == 1,
        "level-select left must preserve the row within a page");
    (void)press(flow, skyroads::ProductFlowInput::Up);
    (void)press(flow, skyroads::ProductFlowInput::Up);
    check(
        flow.selected_level() == 0,
        "level-select up must clamp at zero");

    effects = press(
        flow, skyroads::ProductFlowInput::Confirm, 17);
    check(
        flow.screen() ==
                skyroads::ProductFlowScreen::PlayerGameplay &&
            flow.current_song() == 9 &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::StartPlayerLevel,
                0),
        "demo level start must select song 1+(sample mod 9)");
    effects = flow.finish_game(
        skyroads::ProductGameResult::Explosion);
    check(
        flow.screen() ==
                skyroads::ProductFlowScreen::PlayerGameplay &&
            flow.current_song() == 9 &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::RestartPlayerLevel,
                0),
        "crash must retry without selecting another song");
    effects = flow.finish_game(
        skyroads::ProductGameResult::NoCrash);
    check(
        flow.screen() ==
                skyroads::ProductFlowScreen::LevelSelect &&
            flow.selected_level() == 1 &&
            flow.config().road_completed[0] == 1 &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::SaveConfig, 0),
        "completion must increment progress, advance, save, and select");

    effects = press(
        flow, skyroads::ProductFlowInput::Confirm, 8);
    check(
        flow.current_song() == 1,
        "immediate repeat of music index eight must advance to zero");
    effects = flow.finish_game(
        skyroads::ProductGameResult::Abort);
    check(
        flow.screen() ==
                skyroads::ProductFlowScreen::LevelSelect &&
            has_effect(
                effects,
                skyroads::ProductFlowEffectKind::DrawLevelSelect, 1),
        "player abort must return to level selection");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: product_flow_test SKYROADS.CFG\n";
        return 2;
    }
    try {
        test_config(read_file(argv[1]));
        test_manifest();
        test_clock_and_music_selection();
        test_intro_and_menus();
        test_level_flow();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: unexpected exception: "
                  << error.what() << '\n';
        return 1;
    }
    if (failures != 0) {
        std::cerr << failures
                  << " product flow test(s) failed\n";
        return 1;
    }
    std::cout
        << "PASS product-flow config_bytes=66 levels=30 "
           "resources=28 road_songs=9 tick_hz=36 "
           "negative_cases=8 detached=yes\n";
    return 0;
}
