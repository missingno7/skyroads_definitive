// The one settings record (settings.json): defaults, a round trip of every
// field, files written by older versions, and values it does not know.
#include <iostream>
#include <stdexcept>
#include <string>

#include "settings.hpp"

using namespace skyroads;

namespace {

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

} // namespace

int main() {
    try {
        const Settings desktop = default_settings(false);
        check(desktop.presentation == ProductPresentationMode::FaithfulIndexed && !desktop.widescreen &&
                  desktop.interpolation && desktop.ghost && desktop.run_timer && !desktop.show_frame_rate,
              "desktop defaults: the original picture");
        const Settings phone = default_settings(true);
        check(phone.presentation == ProductPresentationMode::EnhancedGeometry && phone.widescreen,
              "phone defaults: the 3D view filling the screen");

        // Every field survives a round trip.
        Settings s;
        s.fullscreen = true;
        s.presentation = ProductPresentationMode::EnhancedGeometry;
        s.pixel_aspect = ProductPixelAspect::Square;
        s.widescreen = true;
        s.wide_background = WideBackground::Stretch;
        s.interpolation = false;
        s.frame_limit = FrameLimit::Hz144;
        s.crt = 1;
        s.show_frame_rate = true;
        s.ghost = false;
        s.run_timer = false;
        s.stereo = true;
        s.muted = true;
        s.sound_device = GameplaySoundDevice::PcSpeaker;
        s.music_volume = 40;
        s.sound_volume = 70;
        check(settings_from_json(settings_to_json(s), false) == s, "round trip");
        check(desktop.music_volume == 100 && desktop.sound_volume == 100, "full volume by default");
        for (int f = 0; f <= int(FrameLimit::Unlimited); ++f) {
            Settings t;
            t.frame_limit = FrameLimit(f);
            check(settings_from_json(settings_to_json(t), false).frame_limit == t.frame_limit,
                  "every frame limit round trips");
        }

        // A file from before the settings were one record: what it has is
        // kept, the rest is the default.
        const Settings older = settings_from_json(
            R"({"format":"skyroads-definitive-settings/1","crt":0,"fullscreen":true,"wide_background":"fill"})",
            false);
        Settings expected = desktop;
        expected.fullscreen = true;
        expected.wide_background = WideBackground::Fill;
        check(older == expected, "an older file keeps its values");
        check(settings_from_json("{}", true) == phone, "an empty file is the platform's defaults");

        // Damaged or unknown values fall back field by field.
        const Settings odd = settings_from_json(
            R"({"display":"hologram","frame_limit":"999","crt":7,"ghost":"yes","stereo":true})", false);
        check(odd.presentation == desktop.presentation, "unknown display mode");
        check(odd.frame_limit == FrameLimit::Display, "unknown frame limit");
        check(odd.crt == 2, "CRT level clamped");
        check(odd.ghost, "a wrong type keeps the default");
        check(odd.stereo, "known values still read");
        const Settings loud = settings_from_json(R"({"music_volume":250,"sound_volume":-5})", false);
        check(loud.music_volume == 100 && loud.sound_volume == 0, "volumes clamped to 0..100");
        check(settings_from_json("not json", false) == desktop, "unreadable text is the defaults");

        check(frame_limit_hz(FrameLimit::Display, 165.0) == 165.0 &&
                  frame_limit_hz(FrameLimit::Display, 0.0) == 60.0 &&
                  frame_limit_hz(FrameLimit::Hz240, 60.0) == 240.0 &&
                  frame_limit_hz(FrameLimit::Unlimited, 60.0) == 0.0,
              "frame limits");
        std::cout << "PASS settings\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL settings: " << error.what() << '\n';
        return 1;
    }
}
