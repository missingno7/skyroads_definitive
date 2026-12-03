// The modal panels: a menu (paused, results, unsaved changes) and the
// settings list, each run until it is answered, over a road, an original
// menu screen or a plain backdrop. They draw into a UiCanvas and present it
// through the platform; the platform knows nothing of menus or settings.
#pragma once

namespace skyroads {
class MenuView;
class SettingsView;
struct LauncherInput;
struct ProductUiSurface;
struct Settings;
}

namespace shell {

class ProductPlatform;

// Shows a menu panel until an action is chosen (its index) or Back (-1).
// Over gameplay the road's last picture stays underneath; otherwise the
// panel sits on the launcher backdrop. Settings can be opened from it via
// `settings_action`. Frame pacing restarts afterwards.
int run_menu(ProductPlatform& platform, skyroads::Settings& settings, skyroads::MenuView& view,
             bool over_gameplay, int settings_action = -1);

// The settings list in a panel until Esc: over the running road (its
// last picture stays underneath) or over an original menu screen
// (`menu`). Without a menu screen and before a road's first picture there
// is nothing to show it over, and nothing happens. Frame pacing restarts
// afterwards.
void open_settings(ProductPlatform& platform, skyroads::Settings& settings,
                   const skyroads::ProductUiSurface* menu = nullptr);

// A settings list (the panel above, the launcher's settings page): its rows
// from the record, and one input to it. A changed item goes into the record
// and the platform applies it (settings_changed). settings_input returns
// whether the list asked to be closed.
void show_setting_items(const ProductPlatform& platform, const skyroads::Settings& settings,
                        skyroads::SettingsView& view);
bool settings_input(ProductPlatform& platform, skyroads::Settings& settings, skyroads::SettingsView& view,
                    const skyroads::LauncherInput& input);

} // namespace shell
