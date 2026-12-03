// The one settings record (settings.json): defaults, a round trip of every
// field, files written by older versions, and values it does not know.
#include <iostream>
#include <stdexcept>

#include "settings.hpp"
#include "settings_menu.hpp"
#include "settings_view.hpp"

using namespace skyroads;

namespace {

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

} // namespace

int main() {
    try {
        const Settings desktop = default_settings();
        check(desktop.presentation == ProductPresentationMode::EnhancedGeometry && desktop.widescreen &&
                  desktop.wide_background == WideBackground::Fill && desktop.stereo && desktop.interpolation &&
                  desktop.ghost && desktop.run_timer && !desktop.show_frame_rate && desktop.crt == 0 &&
                  !desktop.fullscreen && desktop.frame_limit == FrameLimit::Display,
              "defaults: the 3D view filling a wide screen, stereo effects");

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
        check(settings_from_json(settings_to_json(s)) == s, "round trip");
        check(desktop.music_volume == 100 && desktop.sound_volume == 100, "full volume by default");
        for (int f = 0; f <= int(FrameLimit::Unlimited); ++f) {
            Settings t;
            t.frame_limit = FrameLimit(f);
            check(settings_from_json(settings_to_json(t)).frame_limit == t.frame_limit,
                  "every frame limit round trips");
        }

        // A file from before the settings were one record: what it has is
        // kept, the rest is the default.
        const Settings older = settings_from_json(
            R"({"format":"skyroads-definitive-settings/1","crt":0,"fullscreen":true,"wide_background":"fill"})");
        Settings expected = desktop;
        expected.fullscreen = true;
        expected.wide_background = WideBackground::Fill;
        check(older == expected, "an older file keeps its values");
        check(settings_from_json("{}") == desktop, "an empty file is the defaults");

        // Damaged or unknown values fall back field by field.
        const Settings odd = settings_from_json(
            R"({"display":"hologram","frame_limit":"999","crt":7,"ghost":"yes","stereo":true})");
        check(odd.presentation == desktop.presentation, "unknown display mode");
        check(odd.frame_limit == FrameLimit::Display, "unknown frame limit");
        check(odd.crt == 2, "CRT level clamped");
        check(odd.ghost, "a wrong type keeps the default");
        check(odd.stereo, "known values still read");
        const Settings loud = settings_from_json(R"({"music_volume":250,"sound_volume":-5})");
        check(loud.music_volume == 100 && loud.sound_volume == 0, "volumes clamped to 0..100");
        check(settings_from_json("not json") == desktop, "unreadable text is the defaults");

        // The volume rows are bars: a click on one picks the level under
        // it, the arrows step and stop at the ends.
        {
            Settings v = desktop;
            v.music_volume = 50;
            SettingsView view;
            view.set_items(make_setting_items(v, 60.0));
            UiCanvas cv;
            cv.resize(720, 600);
            view.draw(cv, {0, 0, 720, 600}, 0.0, false);
            int music = -1;
            for (std::size_t i = 0; i < view.items().size(); ++i) {
                if (view.items()[i].id == SettingId::MusicVolume) music = int(i);
            }
            check(music >= 0 && view.items()[std::size_t(music)].slider, "music volume is a bar");
            const UiRect row = view.row_rect(music);
            check(row.w > 0, "the music row is drawn");
            // Clicks along the row's right half: the bar's far end is full.
            using K = LauncherInput::Kind;
            int last = -1;
            for (int x = row.x + row.w / 2; x < row.x + row.w; ++x) {
                const SettingsResult r = view.handle(LauncherInput(K::Click, float(x), float(row.y + row.h / 2)));
                if (r.changed == music) last = view.items()[std::size_t(music)].value;
            }
            check(last == 10, "a click at the bar's right end is full volume");
            Settings applied = v;
            apply_setting_item(view.items()[std::size_t(music)], applied);
            check(applied.music_volume == 100, "the bar's level is the volume");
            // The cursor is on the row the click landed on.
            for (int k = 0; k < 20; ++k) view.handle(LauncherInput(K::Left));
            check(view.items()[std::size_t(music)].value == 0, "left stops at 0%, it does not wrap");

            // Held on the bar: the level follows the pointer, also above or
            // below the row, until the button is let go.
            const int mid_y = row.y + row.h / 2;
            view.handle(LauncherInput(K::Click, float(row.x + row.w - row.w / 8), float(mid_y)));
            const int held = view.items()[std::size_t(music)].value;
            view.handle(LauncherInput(K::Drag, float(row.x), float(mid_y + 200)));
            check(held > 5 && view.items()[std::size_t(music)].value == 0,
                  "dragging to the left end, off the row, is 0%");
            view.handle(LauncherInput(K::Release, float(row.x), float(mid_y + 200)));
            view.handle(LauncherInput(K::Drag, float(row.x + row.w), float(mid_y)));
            check(view.items()[std::size_t(music)].value == 0, "after the release a drag changes nothing");
        }

        // A row that changes nothing as things are set is not enabled (it is
        // dimmed, says what it needs, and stays as it is).
        {
            const auto waiting = [](const Settings& s) {
                std::vector<SettingId> ids;
                for (const SettingItem& item : make_setting_items(s, 60.0)) {
                    if (!item.enabled) ids.push_back(item.id);
                }
                return ids;
            };
            using Ids = std::vector<SettingId>;
            using Id = SettingId;
            check(waiting(desktop).empty(), "by default every row is enabled");
            Settings s = desktop;
            s.widescreen = false;
            check(waiting(s) == Ids{Id::WideBackground}, "the wide background needs Widescreen");
            s.presentation = ProductPresentationMode::FaithfulIndexed;
            check(waiting(s) == Ids{Id::Widescreen, Id::WideBackground, Id::SmoothMotion, Id::FrameLimit},
                  "the Faithful mode has no 3D view; its timer still shows the ghost's gap");
            s.run_timer = false;
            s.muted = true;
            check(waiting(s) == Ids{Id::Widescreen, Id::WideBackground, Id::SmoothMotion, Id::FrameLimit, Id::Ghost,
                                    Id::MusicVolume, Id::EffectsVolume, Id::EffectsDevice, Id::StereoEffects},
                  "without the timer the ghost shows nowhere; muted, nothing sounds");
            SettingsView view;
            view.set_items(make_setting_items(s, 60.0));
            int ghost = -1;
            for (std::size_t i = 0; i < view.items().size(); ++i) {
                if (view.items()[i].id == SettingId::Ghost) ghost = int(i);
            }
            for (int i = 0; i < ghost; ++i) view.handle(LauncherInput(LauncherInput::Kind::Down));
            const int before = view.items()[std::size_t(ghost)].value;
            check(view.handle(LauncherInput(LauncherInput::Kind::Right)).changed < 0 &&
                      view.items()[std::size_t(ghost)].value == before && !view.items()[std::size_t(ghost)].help.empty(),
                  "a row that waits is not changed, and says why");
        }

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
