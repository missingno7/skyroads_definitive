// Settings beyond the original product settings.
#pragma once

#include "audio_output.hpp"

namespace shell {

// Settings added by SkyRoads Definitive (stored in settings.json beside
// the Forged runtime-settings record, which keeps its binary format).
struct ExtendedSettings {
    int crt = 0;  // 0 off, 1 light, 2 strong
    skyroads::WideBackground wide_background = skyroads::WideBackground::Mirror;
    bool fullscreen = false;  // borderless fullscreen on the window's display
    bool ghost = true;        // race your best run (3D view)
    bool run_timer = true;    // time and gap to the ghost at the top
};

inline float crt_strength(int level) {
    return level <= 0 ? 0.0f : level == 1 ? 0.45f : 0.8f;
}

std::vector<skyroads::SettingItem> make_setting_items(
    const skyroads::ProductRuntimeSettings& s,
    const ExtendedSettings& e,
    double display_hz) {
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
        {"Windowed", "Fullscreen"}, e.fullscreen ? 1 : 0);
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
        static_cast<int>(e.wide_background));
    add("interpolation", "PRESENTATION", "Smooth motion",
        "Smoother movement on high refresh rate displays.",
        {"Off", "On"}, s.interpolation ? 1 : 0);
    int cap = 0;
    for (std::size_t i = 0; i < std::size(skyroads::kProductFrameLimitOrder); ++i) {
        if (skyroads::kProductFrameLimitOrder[i] == s.frame_limit) cap = int(i);
    }
    add("frame_cap", "PRESENTATION", "Frame rate limit", "How often the picture is redrawn.",
        {"Display (" + std::to_string(std::max(1, int(std::lround(display_hz)))) + " Hz)",
         "60 Hz", "120 Hz", "144 Hz", "165 Hz", "240 Hz", "Unlimited"}, cap);
    add("crt", "PRESENTATION", "CRT effect", "Scanlines like an old monitor.",
        {"Off", "Light", "Strong"}, std::clamp(e.crt, 0, 2));
    add("perf", "PRESENTATION", "Show frame rate", "Displays frames per second.",
        {"Off", "On"}, s.performance_overlay ? 1 : 0);
    add("ghost", "RACING", "Ghost", "Your best run of the road, see-through, in the 3D view.",
        {"Off", "Best run"}, e.ghost ? 1 : 0);
    add("run_timer", "RACING", "Run timer", "Time so far and the gap to your ghost.",
        {"Off", "On"}, e.run_timer ? 1 : 0);
    add("stereo", "AUDIO", "Sound effects", "Stereo follows the ship across the road.",
        {"Centered", "Stereo"}, s.stereo ? 1 : 0);
    add("mute", "AUDIO", "Mute", "Turns off music and sound effects.", {"Off", "On"}, s.muted ? 1 : 0);
    return items;
}

void apply_setting_item(const skyroads::SettingItem& item,
                        skyroads::ProductRuntimeSettings& s,
                        ExtendedSettings& e) {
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
        s.frame_limit = skyroads::kProductFrameLimitOrder[std::size_t(v)];
    } else if (item.key == "ghost") {
        e.ghost = v != 0;
    } else if (item.key == "run_timer") {
        e.run_timer = v != 0;
    } else if (item.key == "fullscreen") {
        e.fullscreen = v != 0;
    } else if (item.key == "crt") {
        e.crt = v;
    } else if (item.key == "wide_background") {
        e.wide_background = static_cast<skyroads::WideBackground>(std::clamp(v, 0, 3));
    } else if (item.key == "perf") {
        s.performance_overlay = v != 0;
    } else if (item.key == "stereo") {
        s.stereo = v != 0;
    } else if (item.key == "mute") {
        s.muted = v != 0;
    }
}

ExtendedSettings load_extended_settings(const std::filesystem::path& file) {
    ExtendedSettings e;
    std::ifstream in(file, std::ios::binary);
    if (!in) return e;
    std::stringstream text;
    text << in.rdbuf();
    try {
        const skyroads::Json j = skyroads::Json::parse(text.str());
        e.crt = int(std::clamp<std::int64_t>(j["crt"].as_int(0), 0, 2));
        e.fullscreen = j["fullscreen"].as_bool(false);
        e.ghost = j["ghost"].as_bool(true);
        e.run_timer = j["run_timer"].as_bool(true);
        const std::string wide = j["wide_background"].as_string("mirror");
        e.wide_background = wide == "fill" ? skyroads::WideBackground::Fill
            : wide == "stretch" ? skyroads::WideBackground::Stretch
            : wide == "black" ? skyroads::WideBackground::Black
            : skyroads::WideBackground::Mirror;
    } catch (const std::exception&) {
    }
    return e;
}

void save_extended_settings(const std::filesystem::path& file, const ExtendedSettings& e) {
    skyroads::Json j = skyroads::Json::object();
    j["format"] = "skyroads-definitive-settings/1";
    j["crt"] = e.crt;
    j["fullscreen"] = e.fullscreen;
    j["ghost"] = e.ghost;
    j["run_timer"] = e.run_timer;
    static const char* const kWide[] = {"mirror", "fill", "stretch", "black"};
    j["wide_background"] = kWide[static_cast<int>(e.wide_background)];
    std::ofstream(file, std::ios::binary | std::ios::trunc) << j.dump() << '\n';
}

} // namespace shell
