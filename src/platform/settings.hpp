// The player's settings: how the game is shown and heard, and the racing
// aids. One record for every edition, stored as settings.json in the user
// data folder. Progress (SKYROADS.CFG) is separate and per installation;
// nothing here changes the driving. The sound device does decide which
// bounces make a sound, as the original's hardware did (gameplay_sound.hpp).
#pragma once

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <string>

#include "gameplay_sound.hpp"
#include "file_format.hpp"
#include "file_io.hpp"
#include "json.hpp"
#include "product_presentation.hpp"

namespace skyroads {

// How often the 3D view is redrawn, in the order the settings list them.
enum class FrameLimit : std::uint8_t { Display, Hz60, Hz120, Hz144, Hz165, Hz240, Unlimited };

inline constexpr const char* kFrameLimitNames[] = {"display", "60", "120", "144", "165", "240", "unlimited"};

// Redraws per second; 0 = as often as possible.
inline constexpr double frame_limit_hz(FrameLimit limit, double display_hz) {
    switch (limit) {
    case FrameLimit::Display: return display_hz > 1.0 ? display_hz : 60.0;
    case FrameLimit::Hz60: return 60.0;
    case FrameLimit::Hz120: return 120.0;
    case FrameLimit::Hz144: return 144.0;
    case FrameLimit::Hz165: return 165.0;
    case FrameLimit::Hz240: return 240.0;
    case FrameLimit::Unlimited: return 0.0;
    }
    return 60.0;
}

struct Settings {
    // Presentation.
    bool fullscreen = false;  // borderless, on the window's display
    ProductPresentationMode presentation = ProductPresentationMode::EnhancedGeometry;
    ProductPixelAspect pixel_aspect = ProductPixelAspect::VgaCorrected4x3;
    bool widescreen = true;
    WideBackground wide_background = WideBackground::Fill;
    bool interpolation = true;  // smooth motion between 36 Hz ticks
    FrameLimit frame_limit = FrameLimit::Display;
    int crt = 0;  // 0 off, 1 light, 2 strong
    bool show_frame_rate = false;
    // Racing.
    bool ghost = true;      // race your best run (3D view)
    bool run_timer = true;  // time and gap to the ghost at the top
    // Audio.
    bool stereo = true;
    bool muted = false;
    // Where the effects play: the Sound Blaster samples (SFX.SND) or the PC
    // speaker's tones, as on a machine without a Sound Blaster.
    GameplaySoundDevice sound_device = GameplaySoundDevice::SoundBlaster;
    // Volumes in percent (0..100, steps of 10 in the menu).
    int music_volume = 100;
    int sound_volume = 100;

    // Not settings: keys this version does not know (written back as they
    // were); whether the file must be kept as it is (a newer format
    // version, or a file that could not be read); and what was wrong with
    // the file when it was loaded, for the log.
    Json unknown;
    bool keep_file = false;
    std::string load_problem;

    bool operator==(const Settings& o) const {
        return fullscreen == o.fullscreen && presentation == o.presentation &&
               pixel_aspect == o.pixel_aspect && widescreen == o.widescreen &&
               wide_background == o.wide_background && interpolation == o.interpolation &&
               frame_limit == o.frame_limit && crt == o.crt && show_frame_rate == o.show_frame_rate &&
               ghost == o.ghost && run_timer == o.run_timer && stereo == o.stereo && muted == o.muted &&
               sound_device == o.sound_device && music_volume == o.music_volume &&
               sound_volume == o.sound_volume;
    }
};

// A fresh install, on a desktop and a phone alike: the 3D view filling a
// wide screen (the world picture zoomed to fill it), smooth motion, the
// ghost and the run timer, stereo effects. The original picture is one
// setting away (Display mode).
inline Settings default_settings(bool phone) {
    (void)phone;
    return Settings{};
}

// The original's presentation (smoke runs, which must repeat exactly):
// the faithful 320x200 picture, no widescreen, centred effects.
inline Settings original_presentation_settings() {
    Settings s;
    s.presentation = ProductPresentationMode::FaithfulIndexed;
    s.widescreen = false;
    s.wide_background = WideBackground::Mirror;
    s.stereo = false;
    return s;
}

inline float crt_strength(int level) {
    return level <= 0 ? 0.0f : level == 1 ? 0.45f : 0.8f;
}

inline constexpr int kSettingsFormatVersion = 1;

namespace settings_detail {

inline constexpr const char* kSettingsFormatName = "skyroads-definitive-settings";

inline constexpr const char* kWide[] = {"mirror", "fill", "stretch", "black"};
// Every key this version reads or writes (the rest are kept as they were).
inline constexpr const char* kSettingsKeys[] = {
    "format", "written_by", "fullscreen", "display", "pixel_shape", "widescreen", "wide_background",
    "smooth_motion", "frame_limit", "crt", "show_frame_rate", "ghost", "run_timer", "stereo", "mute",
    "sound_effects", "music_volume", "sound_volume"};

template <std::size_t N>
int index_of(const std::string& value, const char* const (&names)[N], int otherwise) {
    for (std::size_t i = 0; i < N; ++i) {
        if (value == names[i]) return int(i);
    }
    return otherwise;
}

} // namespace settings_detail

// Reads the settings.json object. Anything absent or not understood keeps
// its default, so older and newer files both load.
inline Settings settings_from_object(const Json& j, bool phone) {
    using namespace settings_detail;
    Settings s = default_settings(phone);
    if (!j.is_object()) return s;
    s.keep_file = format_version(j["format"].as_string(""), kSettingsFormatName) > kSettingsFormatVersion;
    s.unknown = Json::object();
    for (const auto& [key, value] : j.members()) {
        bool known = false;
        for (const char* k : kSettingsKeys) known = known || key == k;
        if (!known) s.unknown[key] = value;
    }
    s.fullscreen = j["fullscreen"].as_bool(s.fullscreen);
    const std::string display = j["display"].as_string("");
    if (display == "faithful") s.presentation = ProductPresentationMode::FaithfulIndexed;
    if (display == "3d") s.presentation = ProductPresentationMode::EnhancedGeometry;
    const std::string shape = j["pixel_shape"].as_string("");
    if (shape == "vga") s.pixel_aspect = ProductPixelAspect::VgaCorrected4x3;
    if (shape == "square") s.pixel_aspect = ProductPixelAspect::Square;
    s.widescreen = j["widescreen"].as_bool(s.widescreen);
    s.wide_background = static_cast<WideBackground>(
        index_of(j["wide_background"].as_string(""), kWide, int(s.wide_background)));
    s.interpolation = j["smooth_motion"].as_bool(s.interpolation);
    s.frame_limit = static_cast<FrameLimit>(
        index_of(j["frame_limit"].as_string(""), kFrameLimitNames, int(s.frame_limit)));
    s.crt = int(std::clamp<std::int64_t>(j["crt"].as_int(s.crt), 0, 2));
    s.show_frame_rate = j["show_frame_rate"].as_bool(s.show_frame_rate);
    s.ghost = j["ghost"].as_bool(s.ghost);
    s.run_timer = j["run_timer"].as_bool(s.run_timer);
    s.stereo = j["stereo"].as_bool(s.stereo);
    s.muted = j["mute"].as_bool(s.muted);
    const std::string effects = j["sound_effects"].as_string("");
    if (effects == "sound-blaster") s.sound_device = GameplaySoundDevice::SoundBlaster;
    if (effects == "pc-speaker") s.sound_device = GameplaySoundDevice::PcSpeaker;
    s.music_volume = int(std::clamp<std::int64_t>(j["music_volume"].as_int(s.music_volume), 0, 100));
    s.sound_volume = int(std::clamp<std::int64_t>(j["sound_volume"].as_int(s.sound_volume), 0, 100));
    return s;
}

inline std::string settings_to_json(const Settings& s) {
    using namespace settings_detail;
    Json j = Json::object();
    j["format"] = std::string(kSettingsFormatName) + "/" + std::to_string(kSettingsFormatVersion);
    j["written_by"] = written_by();
    j["fullscreen"] = s.fullscreen;
    j["display"] = s.presentation == ProductPresentationMode::EnhancedGeometry ? "3d" : "faithful";
    j["pixel_shape"] = s.pixel_aspect == ProductPixelAspect::Square ? "square" : "vga";
    j["widescreen"] = s.widescreen;
    j["wide_background"] = kWide[static_cast<int>(s.wide_background)];
    j["smooth_motion"] = s.interpolation;
    j["frame_limit"] = kFrameLimitNames[static_cast<int>(s.frame_limit)];
    j["crt"] = s.crt;
    j["show_frame_rate"] = s.show_frame_rate;
    j["ghost"] = s.ghost;
    j["run_timer"] = s.run_timer;
    j["stereo"] = s.stereo;
    j["mute"] = s.muted;
    j["sound_effects"] = s.sound_device == GameplaySoundDevice::PcSpeaker ? "pc-speaker" : "sound-blaster";
    j["music_volume"] = s.music_volume;
    j["sound_volume"] = s.sound_volume;
    if (s.unknown.is_object()) {
        for (const auto& [key, value] : s.unknown.members()) {
            if (!j.contains(key)) j[key] = value;
        }
    }
    return j.dump() + '\n';
}

// The same from text; text that is not JSON gives the defaults.
inline Settings settings_from_json(const std::string& text, bool phone) {
    try {
        return settings_from_object(Json::parse(text), phone);
    } catch (const std::exception&) {
        return default_settings(phone);
    }
}

// The settings file. No file is the defaults; a damaged one is moved aside
// (settings.json.corrupt) and the defaults returned (read_stored_json).
inline Settings load_settings(const std::filesystem::path& file, bool phone) {
    const StoredJson stored = read_stored_json(file, settings_detail::kSettingsFormatName, kSettingsFormatVersion);
    Settings s = settings_from_object(stored.value, phone);
    s.keep_file = stored.keep_file;
    s.load_problem = stored.problem;
    return s;
}

// Replaces the file (write_file_atomic); a file that must be kept is left
// as it is. Throws when it cannot be written.
inline void save_settings(const std::filesystem::path& file, const Settings& s) {
    if (s.keep_file) return;
    write_file_atomic(file, settings_to_json(s));
}

} // namespace skyroads
