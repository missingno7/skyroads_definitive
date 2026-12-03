// Modern settings screen shared by the launcher (full page) and the
// in-game overlay (centered panel). Pure model: the shell builds the item
// list from its settings, applies changed values and persists them.
#pragma once

#include <string>
#include <vector>

#include "library_view.hpp"
#include "ui_canvas.hpp"

namespace skyroads {

// The settings a list can show, in the order it shows them. What each one is
// (its row, and the field of the Settings record behind it) is said once, in
// settings_menu.hpp.
enum class SettingId {
    Fullscreen, DisplayMode, PixelShape, Widescreen, WideBackground, SmoothMotion, FrameLimit, CrtEffect,
    ShowFrameRate, Ghost, RunTimer, MusicVolume, EffectsVolume, EffectsDevice, StereoEffects, Mute,
};
inline constexpr int kSettingCount = int(SettingId::Mute) + 1;

struct SettingItem {
    SettingId id = SettingId::Fullscreen;  // which setting the row is
    std::string section;  // heading the item is grouped under
    std::string label;
    std::string help;     // one line shown for the cursor item; for a row that is not enabled, why
    bool help_names_keys = false;  // the help is a key hint: not shown with touch
    std::vector<std::string> choices;
    int value = 0;
    bool enabled = true;  // false: changes nothing as things are set; dimmed, and it cannot be changed
    bool wraps = true;    // past the last choice comes the first (a volume stops at its ends)
    // A level (a volume): drawn as a bar of segments, one per step above
    // the first choice, lit up to the value; a click on the bar picks the
    // level under it.
    bool slider = false;
};

struct SettingsResult {
    int changed = -1;     // index of the item whose value changed
    bool close = false;
};

class SettingsView {
public:
    void set_items(std::vector<SettingItem> items);
    // Where a row was last drawn (empty when scrolled out of view).
    UiRect row_rect(int index) const {
        return index >= 0 && std::size_t(index) < rows_.size() ? rows_[std::size_t(index)] : UiRect{};
    }
    const std::vector<SettingItem>& items() const { return items_; }

    // Reuses the launcher's input vocabulary (arrows, confirm, back,
    // pointer). Left/Right/Confirm/click change the cursor item.
    SettingsResult handle(const LauncherInput& input);

    // compact: panel layout for the in-game overlay.
    void draw(UiCanvas& canvas, UiRect area, double time_seconds, bool compact);
    // Touch mode and the 48 dp touch target in canvas pixels.
    void set_touch(bool touch, int target) {
        touch_ = touch;
        touch_target_ = target;
    }

private:
    int item_at(float x, float y) const;
    SettingsResult step(int index, int delta);
    // A slider row set to the level under x on its bar.
    SettingsResult set_level(int index, float x);
    void scroll_by(int pixels);
    void keep_cursor_visible();

    std::vector<SettingItem> items_;
    std::size_t cursor_ = 0;
    std::string title_ = "SETTINGS";
    std::string footer_ = "Left/Right or click to change   Esc Back";
    std::vector<UiRect> rows_;  // last drawn row rectangles
    std::vector<UiRect> back_;  // their "<" ends
    std::vector<UiRect> bars_;  // the bars of slider rows
    UiRect list_{};             // the scrolled list's area
    UiRect close_{};
    int scroll_ = 0;            // pixels of the list scrolled off the top
    int content_h_ = 0;
    int wheel_step_ = 13;
    bool keep_visible_ = false;  // bring the cursor row into view when drawn
    bool touch_ = false;
    int touch_target_ = 0;
    int hover_ = -1;
    int dragging_ = -1;  // the slider row a press on its bar holds
};

} // namespace skyroads
