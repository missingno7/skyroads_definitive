// Modern settings screen shared by the launcher (full page) and the
// in-game overlay (centered panel). Pure model: the shell builds the item
// list from its settings, applies changed values and persists them.
#pragma once

#include <string>
#include <vector>

#include "library_view.hpp"
#include "ui_canvas.hpp"

namespace skyroads {

struct SettingItem {
    std::string key;      // stable identifier used by the shell
    std::string section;  // heading the item is grouped under
    std::string label;
    std::string help;     // one-line explanation shown for the cursor item
    std::vector<std::string> choices;
    int value = 0;
    bool enabled = true;
};

struct SettingsResult {
    int changed = -1;     // index of the item whose value changed
    bool close = false;
};

class SettingsView {
public:
    void set_items(std::vector<SettingItem> items);
    const std::vector<SettingItem>& items() const { return items_; }
    SettingItem* find(const std::string& key);

    // Reuses the launcher's input vocabulary (arrows, confirm, back,
    // pointer). Left/Right/Confirm/click change the cursor item.
    SettingsResult handle(const LauncherInput& input);

    // compact: panel layout for the in-game overlay.
    void draw(UiCanvas& canvas, UiRect area, double time_seconds, bool compact);
    void set_title(std::string title) { title_ = std::move(title); }
    void set_footer(std::string footer) { footer_ = std::move(footer); }

private:
    int item_at(float x, float y) const;
    SettingsResult step(int index, int delta);

    std::vector<SettingItem> items_;
    std::size_t cursor_ = 0;
    std::string title_ = "SETTINGS";
    std::string footer_ = "ARROWS change   ENTER cycle   ESC close";
    std::vector<UiRect> rows_;  // last drawn row rectangles
    int hover_ = -1;
};

} // namespace skyroads
