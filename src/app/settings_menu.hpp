// The settings list (launcher, pause menu, F1 over a road or an original
// menu) over the one Settings record.
#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "settings.hpp"
#include "settings_view.hpp"

namespace skyroads {

inline std::vector<skyroads::SettingItem> make_setting_items(const skyroads::Settings& s, double display_hz) {
    using skyroads::SettingItem;
    std::vector<SettingItem> items;
    auto add = [&](const char* key, const char* section, const char* label,
                   const char* help, std::vector<std::string> choices, int value) {
        SettingItem item;
        item.key = key;
        item.section = section;
        item.label = label;
        item.help = help;
        item.choices = std::move(choices);
        item.value = value;
        items.push_back(std::move(item));
    };
#if !defined(SDL_PLATFORM_ANDROID)
    add("fullscreen", "PRESENTATION", "Window", "Alt+Enter or F11 switches at any time.",
        {"Windowed", "Fullscreen"}, s.fullscreen ? 1 : 0);
#endif
    add("mode", "PRESENTATION", "Display mode",
        "Original 320x200 picture, or 3D at any size.",
        {"Faithful 320x200", "Enhanced 3D"},
        s.presentation == skyroads::ProductPresentationMode::EnhancedGeometry ? 1 : 0);
    add("aspect", "PRESENTATION", "Pixel shape", "4:3 matches the monitors the game was made for.",
        {"VGA 4:3", "Square pixels"},
        s.pixel_aspect == skyroads::ProductPixelAspect::Square ? 1 : 0);
    add("widescreen", "PRESENTATION", "Widescreen", "Fills wide screens in the 3D view.",
        {"Off", "On"}, s.widescreen ? 1 : 0);
    add("wide_background", "PRESENTATION", "Wide background",
        "How the picture behind the road fills a widescreen.",
        {"Mirrored sides", "Zoom to fill", "Stretch", "Black bars"},
        static_cast<int>(s.wide_background));
    add("interpolation", "PRESENTATION", "Smooth motion",
        "Smoother movement on high refresh rate displays.",
        {"Off", "On"}, s.interpolation ? 1 : 0);
    add("frame_cap", "PRESENTATION", "Frame rate limit", "How often the 3D view is redrawn.",
        {"Display (" + std::to_string(std::max(1, int(std::lround(display_hz)))) + " Hz)",
         "60 Hz", "120 Hz", "144 Hz", "165 Hz", "240 Hz", "Unlimited"},
        static_cast<int>(s.frame_limit));
    add("crt", "PRESENTATION", "CRT effect", "Scanlines like an old monitor.",
        {"Off", "Light", "Strong"}, std::clamp(s.crt, 0, 2));
    add("perf", "PRESENTATION", "Show frame rate", "Frames and game ticks per second while you drive.",
        {"Off", "On"}, s.show_frame_rate ? 1 : 0);
    add("ghost", "RACING", "Ghost", "Your best run of the road, see-through, in the 3D view.",
        {"Off", "Best run"}, s.ghost ? 1 : 0);
    add("run_timer", "RACING", "Run timer", "Time so far and the gap to your ghost.",
        {"Off", "On"}, s.run_timer ? 1 : 0);
    std::vector<std::string> percent;
    for (int v = 0; v <= 100; v += 10) percent.push_back(std::to_string(v) + "%");
    const auto step = [](int volume) { return std::clamp((volume + 5) / 10, 0, 10); };
    add("music_volume", "AUDIO", "Music volume", "How loud the music plays.", percent, step(s.music_volume));
    items.back().wraps = false;
    items.back().slider = true;
    add("sound_volume", "AUDIO", "Effects volume", "How loud the sound effects play, on either device.", percent,
        step(s.sound_volume));
    items.back().wraps = false;
    items.back().slider = true;
    add("sound_device", "AUDIO", "Effects device",
        "Sound Blaster samples, or the PC speaker's tones as on a machine without one.",
        {"Sound Blaster", "PC speaker"},
        s.sound_device == skyroads::GameplaySoundDevice::PcSpeaker ? 1 : 0);
    add("stereo", "AUDIO", "Sound effects", "Stereo follows the ship across the road.",
        {"Centered", "Stereo"}, s.stereo ? 1 : 0);
    add("mute", "AUDIO", "Mute", "Turns off music and sound effects.", {"Off", "On"}, s.muted ? 1 : 0);
    return items;
}

inline void apply_setting_item(const skyroads::SettingItem& item, skyroads::Settings& s) {
    const int v = item.value;
    if (item.key == "mode") {
        s.presentation = v ? skyroads::ProductPresentationMode::EnhancedGeometry
                           : skyroads::ProductPresentationMode::FaithfulIndexed;
    } else if (item.key == "aspect") {
        s.pixel_aspect = v ? skyroads::ProductPixelAspect::Square
                           : skyroads::ProductPixelAspect::VgaCorrected4x3;
    } else if (item.key == "widescreen") {
        s.widescreen = v != 0;
    } else if (item.key == "interpolation") {
        s.interpolation = v != 0;
    } else if (item.key == "frame_cap") {
        s.frame_limit = static_cast<skyroads::FrameLimit>(
            std::clamp(v, 0, int(skyroads::FrameLimit::Unlimited)));
    } else if (item.key == "ghost") {
        s.ghost = v != 0;
    } else if (item.key == "run_timer") {
        s.run_timer = v != 0;
    } else if (item.key == "fullscreen") {
        s.fullscreen = v != 0;
    } else if (item.key == "crt") {
        s.crt = std::clamp(v, 0, 2);
    } else if (item.key == "wide_background") {
        s.wide_background = static_cast<skyroads::WideBackground>(std::clamp(v, 0, 3));
    } else if (item.key == "perf") {
        s.show_frame_rate = v != 0;
    } else if (item.key == "sound_device") {
        s.sound_device = v ? skyroads::GameplaySoundDevice::PcSpeaker
                           : skyroads::GameplaySoundDevice::SoundBlaster;
    } else if (item.key == "music_volume") {
        s.music_volume = std::clamp(v, 0, 10) * 10;
    } else if (item.key == "sound_volume") {
        s.sound_volume = std::clamp(v, 0, 10) * 10;
    } else if (item.key == "stereo") {
        s.stereo = v != 0;
    } else if (item.key == "mute") {
        s.muted = v != 0;
    }
}

} // namespace skyroads
