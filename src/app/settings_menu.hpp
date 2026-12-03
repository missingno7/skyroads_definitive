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
    // `needs`: empty, or what the row waits for; a row that changes nothing
    // as things are set is dimmed and says so in place of its help.
    auto add = [&](const char* key, const char* section, const char* label,
                   const char* help, std::vector<std::string> choices, int value, const char* needs = "") {
        SettingItem item;
        item.key = key;
        item.section = section;
        item.label = label;
        item.help = *needs ? needs : help;
        item.enabled = !*needs;
        item.choices = std::move(choices);
        item.value = value;
        items.push_back(std::move(item));
    };
    // What each of these changes, and so when it changes nothing:
    //  - Widescreen, Smooth motion and Frame rate limit act on the 3D view
    //    alone (make_product_viewport_layout; ProductPlatform's enhanced
    //    present and its frame pacing), which the Faithful mode does not draw.
    //  - Wide background fills the sides Widescreen adds to the 3D view.
    //  - The ghost is drawn in the 3D view and gives the timer its gap, so
    //    in the Faithful mode it needs the timer (which shows in both).
    //  - Muted, nothing sounds: the volumes, the device and stereo wait.
    const bool enhanced = s.presentation == skyroads::ProductPresentationMode::EnhancedGeometry;
    const char* const view3d = enhanced ? "" : "Needs the Enhanced display mode";
    const char* const sound = s.muted ? "Muted" : "";
#if !defined(__ANDROID__)
    add("fullscreen", "DISPLAY", "Window", "Alt+Enter or F11", {"Windowed", "Fullscreen"}, s.fullscreen ? 1 : 0);
    items.back().help_names_keys = true;
#endif
    add("mode", "DISPLAY", "Display mode",
        "Original 320x200 picture, or 3D at any size.",
        {"Faithful 320x200", "Enhanced 3D"}, enhanced ? 1 : 0);
    add("aspect", "DISPLAY", "Pixel shape", "4:3 is the shape the game was made for.",
        {"VGA 4:3", "Square pixels"},
        s.pixel_aspect == skyroads::ProductPixelAspect::Square ? 1 : 0);
    add("widescreen", "DISPLAY", "Widescreen", "Fills wide screens in the 3D view.",
        {"Off", "On"}, s.widescreen ? 1 : 0, view3d);
    add("wide_background", "DISPLAY", "Wide background",
        "How the background fills a wide screen.",
        {"Mirrored sides", "Zoom to fill", "Stretch", "Black bars"},
        static_cast<int>(s.wide_background), !enhanced ? view3d : s.widescreen ? "" : "Needs Widescreen on");
    add("interpolation", "DISPLAY", "Smooth motion", "", {"Off", "On"}, s.interpolation ? 1 : 0, view3d);
    add("frame_cap", "DISPLAY", "Frame rate limit", "How often the 3D view is redrawn.",
        {"Screen (" + std::to_string(std::max(1, int(std::lround(display_hz)))) + " Hz)",
         "60 Hz", "120 Hz", "144 Hz", "165 Hz", "240 Hz", "Unlimited"},
        static_cast<int>(s.frame_limit), view3d);
    add("crt", "DISPLAY", "CRT effect", "Scanlines like an old monitor.",
        {"Off", "Light", "Strong"}, std::clamp(s.crt, 0, 2));
    add("perf", "DISPLAY", "Show frame rate", "Shown in a corner while you drive.",
        {"Off", "On"}, s.show_frame_rate ? 1 : 0);
    add("ghost", "RACING", "Ghost", "Your best time, see-through, in the 3D view.",
        {"Off", "Best time"}, s.ghost ? 1 : 0,
        enhanced || s.run_timer ? "" : "Needs the Enhanced display mode or the Timer");
    add("run_timer", "RACING", "Timer", "Time so far and the gap to your ghost.",
        {"Off", "On"}, s.run_timer ? 1 : 0);
    std::vector<std::string> percent;
    for (int v = 0; v <= 100; v += 10) percent.push_back(std::to_string(v) + "%");
    const auto step = [](int volume) { return std::clamp((volume + 5) / 10, 0, 10); };
    add("music_volume", "AUDIO", "Music volume", "", percent, step(s.music_volume), sound);
    items.back().wraps = false;
    items.back().slider = true;
    add("sound_volume", "AUDIO", "Effects volume", "", percent, step(s.sound_volume), sound);
    items.back().wraps = false;
    items.back().slider = true;
    add("sound_device", "AUDIO", "Effects device", "Sound Blaster samples or PC speaker tones.",
        {"Sound Blaster", "PC speaker"},
        s.sound_device == skyroads::GameplaySoundDevice::PcSpeaker ? 1 : 0, sound);
    add("stereo", "AUDIO", "Stereo effects", "Effects follow the ship across the road.",
        {"Off", "On"}, s.stereo ? 1 : 0, sound);
    add("mute", "AUDIO", "Mute", "", {"Off", "On"}, s.muted ? 1 : 0);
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
