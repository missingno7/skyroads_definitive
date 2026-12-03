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

// One setting, said once: its row as the record has it and, given `store`,
// that value written to the record first. The list is made of these rows
// and a changed row goes back into the record through the same case, so a
// new setting is a SettingId and its case here.
inline SettingItem setting_row(SettingId id, Settings& s, double display_hz, const int* store = nullptr) {
    SettingItem item;
    item.id = id;
    // The row in words. `needs`: empty, or what the row waits for; a row
    // that changes nothing as things are set is dimmed and says so in place
    // of its help.
    const auto row = [&](const char* section, const char* label, const char* help,
                         std::vector<std::string> choices, const char* needs = "") {
        item.section = section;
        item.label = label;
        item.help = *needs ? needs : help;
        item.enabled = !*needs;
        item.choices = std::move(choices);
    };
    // The row's value: the record's field, after `store` went into it.
    const auto on_off = [&](bool& field) {
        if (store) field = *store != 0;
        item.value = field ? 1 : 0;
    };
    // A volume: a bar of ten steps that stops at its ends.
    const auto volume = [&](int& percent) {
        if (store) percent = std::clamp(*store, 0, 10) * 10;
        item.value = std::clamp((percent + 5) / 10, 0, 10);
        item.wraps = false;
        item.slider = true;
    };
    const auto percents = [] {
        std::vector<std::string> out;
        for (int v = 0; v <= 100; v += 10) out.push_back(std::to_string(v) + "%");
        return out;
    };
    // What each of these changes, and so when it changes nothing:
    //  - Widescreen, Smooth motion and Frame rate limit act on the 3D view
    //    alone (make_product_viewport_layout; ProductPlatform's enhanced
    //    present and its frame pacing), which the Faithful mode does not draw.
    //  - Wide background fills the sides Widescreen adds to the 3D view.
    //  - The ghost is drawn in the 3D view and gives the timer its gap, so
    //    in the Faithful mode it needs the timer (which shows in both).
    //  - Muted, nothing sounds: the volumes, the device and stereo wait.
    const bool enhanced = s.presentation == ProductPresentationMode::EnhancedGeometry;
    const char* const view3d = enhanced ? "" : "Needs the Enhanced display mode";
    const char* const sound = s.muted ? "Muted" : "";
    switch (id) {
    case SettingId::Fullscreen:
        row("DISPLAY", "Window", "Alt+Enter or F11", {"Windowed", "Fullscreen"});
        item.help_names_keys = true;
        on_off(s.fullscreen);
        break;
    case SettingId::DisplayMode:
        row("DISPLAY", "Display mode", "Original 320x200 picture, or 3D at any size.",
            {"Faithful 320x200", "Enhanced 3D"});
        if (store) {
            s.presentation = *store ? ProductPresentationMode::EnhancedGeometry
                                    : ProductPresentationMode::FaithfulIndexed;
        }
        item.value = s.presentation == ProductPresentationMode::EnhancedGeometry ? 1 : 0;
        break;
    case SettingId::PixelShape:
        row("DISPLAY", "Pixel shape", "4:3 is the shape the game was made for.", {"VGA 4:3", "Square pixels"});
        if (store) s.pixel_aspect = *store ? ProductPixelAspect::Square : ProductPixelAspect::VgaCorrected4x3;
        item.value = s.pixel_aspect == ProductPixelAspect::Square ? 1 : 0;
        break;
    case SettingId::Widescreen:
        row("DISPLAY", "Widescreen", "Fills wide screens in the 3D view.", {"Off", "On"}, view3d);
        on_off(s.widescreen);
        break;
    case SettingId::WideBackground:
        row("DISPLAY", "Wide background", "How the background fills a wide screen.",
            {"Mirrored sides", "Zoom to fill", "Stretch", "Black bars"},
            !enhanced ? view3d : s.widescreen ? "" : "Needs Widescreen on");
        if (store) s.wide_background = static_cast<WideBackground>(std::clamp(*store, 0, 3));
        item.value = static_cast<int>(s.wide_background);
        break;
    case SettingId::SmoothMotion:
        row("DISPLAY", "Smooth motion", "", {"Off", "On"}, view3d);
        on_off(s.interpolation);
        break;
    case SettingId::FrameLimit:
        row("DISPLAY", "Frame rate limit", "How often the 3D view is redrawn.",
            {"Screen (" + std::to_string(std::max(1, int(std::lround(display_hz)))) + " Hz)",
             "60 Hz", "120 Hz", "144 Hz", "165 Hz", "240 Hz", "Unlimited"},
            view3d);
        if (store) s.frame_limit = static_cast<FrameLimit>(std::clamp(*store, 0, int(FrameLimit::Unlimited)));
        item.value = static_cast<int>(s.frame_limit);
        break;
    case SettingId::CrtEffect:
        row("DISPLAY", "CRT effect", "Scanlines like an old monitor.", {"Off", "Light", "Strong"});
        if (store) s.crt = std::clamp(*store, 0, 2);
        item.value = std::clamp(s.crt, 0, 2);
        break;
    case SettingId::ShowFrameRate:
        row("DISPLAY", "Show frame rate", "Shown in a corner while you drive.", {"Off", "On"});
        on_off(s.show_frame_rate);
        break;
    case SettingId::Ghost:
        row("RACING", "Ghost", "Your best time, see-through, in the 3D view.", {"Off", "Best time"},
            enhanced || s.run_timer ? "" : "Needs the Enhanced display mode or the Timer");
        on_off(s.ghost);
        break;
    case SettingId::RunTimer:
        row("RACING", "Timer", "Time so far and the gap to your ghost.", {"Off", "On"});
        on_off(s.run_timer);
        break;
    case SettingId::MusicVolume:
        row("AUDIO", "Music volume", "", percents(), sound);
        volume(s.music_volume);
        break;
    case SettingId::EffectsVolume:
        row("AUDIO", "Effects volume", "", percents(), sound);
        volume(s.sound_volume);
        break;
    case SettingId::EffectsDevice:
        row("AUDIO", "Effects device", "Sound Blaster samples or PC speaker tones.",
            {"Sound Blaster", "PC speaker"}, sound);
        if (store) s.sound_device = *store ? GameplaySoundDevice::PcSpeaker : GameplaySoundDevice::SoundBlaster;
        item.value = s.sound_device == GameplaySoundDevice::PcSpeaker ? 1 : 0;
        break;
    case SettingId::StereoEffects:
        row("AUDIO", "Stereo effects", "Effects follow the ship across the road.", {"Off", "On"}, sound);
        on_off(s.stereo);
        break;
    case SettingId::Mute:
        row("AUDIO", "Mute", "", {"Off", "On"});
        on_off(s.muted);
        break;
    }
    return item;
}

inline std::vector<SettingItem> make_setting_items(const Settings& s, double display_hz) {
    Settings shown = s;  // (setting_row writes only when it is given a value)
    std::vector<SettingItem> items;
    for (int i = 0; i < kSettingCount; ++i) {
        const SettingId id = static_cast<SettingId>(i);
#if defined(__ANDROID__)
        if (id == SettingId::Fullscreen) continue;  // no window to leave
#endif
        items.push_back(setting_row(id, shown, display_hz));
    }
    return items;
}

inline void apply_setting_item(const SettingItem& item, Settings& s) {
    (void)setting_row(item.id, s, 0.0, &item.value);
}

} // namespace skyroads
