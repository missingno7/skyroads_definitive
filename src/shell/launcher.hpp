// The game library launcher: browsing the library, starting game sessions
// and the editor, managing packs and replays, with the selected game's menu
// music and live road previews.
//   launcher.cpp          the loop, input, launching, the cards, drawing
//   launcher_packs.cpp    pack cards and pack management
//   launcher_replays.cpp  the replays of a road or map
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "library_view.hpp"
#include "pack_pictures.hpp"
#include "product_platform.hpp"
#include "road_preview.hpp"
#include "roads_archive.hpp"
#include "settings_view.hpp"
#include "ui_canvas.hpp"

namespace skyroads {
class GameLibrary;
class ProductResources;
class UserDataStore;
struct LibraryEntry;
struct PackMap;
struct RunRecord;
struct Settings;
}

namespace shell {

class Launcher {
public:
    // `audio`: false keeps the menu music, the game sessions and the
    // editor's playtests silent (--no-audio).
    Launcher(ProductPlatform& platform,
             skyroads::Settings& settings,
             skyroads::UserDataStore& store,
             skyroads::GameLibrary& library,
             bool audio);
    ~Launcher();

    // Runs until the player quits. Returns the process's exit status.
    int run();

private:
    // A road (1-based) or pack map as it is now: its run slot, title and
    // decoded road.
    struct CurrentRoad {
        std::string slot;
        std::string title;
        skyroads::DecodedRoadLevel level;
    };

    // What a file asked for in a native dialog is for.
    struct FileRequest {
        enum class Purpose { TitleImage, MapPicture, ExportZip, ExportDos } purpose;
        std::string pack;  // the pack's library id
        std::string map;   // MapPicture: the map's id
    };

    // The selected game's menu song while its road select or a pack's map
    // list is open, as in the original level select (a pack plays its base
    // game's). It stops on the library grid and while a game runs.
    struct MenuMusic;

    // ---- launcher.cpp

    skyroads::LauncherInput translate(const UiEvent& e) const;
    // Returns false when the launcher should exit.
    bool dispatch(const skyroads::LauncherInput& input);

    void launch(const std::string& id, std::size_t road = 0,
                std::shared_ptr<const skyroads::RunRecord> replay = nullptr,
                std::shared_ptr<const skyroads::RunRecord> ghost = nullptr);
    bool edit_map(const std::string& id, std::size_t map);

    // Shared art of a playable entry (a pack uses its base game's).
    skyroads::ProductResources* resources_for(const skyroads::LibraryEntry& entry);
    std::optional<CurrentRoad> current_road(const std::string& id, std::size_t road);

    void refresh();
    // Identification details are for developers and bug reports, not for
    // the launcher: they go to the log.
    void log_library() const;
    void refresh_completion();
    std::size_t completion_for(const skyroads::LibraryEntry& entry);
    std::vector<skyroads::LauncherRoad> roads_for(const skyroads::LibraryEntry& entry);
    const std::vector<std::uint8_t>& road_select_art_for(const skyroads::LibraryEntry& entry);
    const std::vector<std::vector<std::uint8_t>>& world_art_for(const skyroads::LibraryEntry& entry);
    const std::vector<std::uint8_t>& thumbnail_for(const skyroads::LibraryEntry& entry);

    void update_menu_music();
    void start_menu_music(const std::string& id);
    // A game session or the editor opens its own audio device.
    void stop_menu_music();

    void draw(double t);
    bool update_road_preview(std::size_t road, double t);

    // ---- launcher_packs.cpp

    const skyroads::LibraryEntry* own_pack(const std::string& id) const;
    // A pack's card picture: its title image, else its first map's world.
    std::vector<std::uint8_t> pack_thumbnail(const skyroads::LibraryEntry& entry);
    skyroads::LauncherCard pack_card(const skyroads::LibraryEntry& e);
    // Reloads the library after a change and shows the pack on `map`.
    void reopen(const std::string& id, std::size_t map);
    // Makes a new pack of yours playing on `base` (a game entry).
    std::string create_pack(const std::string& name, const skyroads::LibraryEntry* base);
    // The roads of a game or the maps of a pack, ready to go into a pack.
    std::vector<skyroads::PackMap> maps_from(const skyroads::LibraryEntry& source,
                                             const std::vector<std::size_t>& roads);
    void copy_maps(const skyroads::LauncherCommand& command);
    void pack_action(const skyroads::LauncherCommand& command);
    // Whether a pack's own folder or ZIP holds only it, so deleting that
    // deletes the pack and nothing else: one of your packs, or a pack added
    // to the library as its own folder or ZIP (not one inside a game's
    // folder or a ZIP with other things in it).
    bool pack_deletable(const skyroads::LibraryEntry& e) const;
    // A file chosen in a native dialog (title image, background, exports).
    void file_chosen(const ProductPlatform::FileChoice& choice);

    // ---- launcher_replays.cpp

    // Slots (game roads "ROAD07", pack maps "M0003") with a recorded run.
    std::set<std::string> slots_with_runs(const skyroads::LibraryEntry& entry);
    // The run Watch plays for a road (1-based) or pack map: its best, else
    // the newest that still plays on it.
    std::optional<skyroads::RunRecord> run_to_watch(const std::string& id, std::size_t road);
    // The replay browser of a road or map; `cursor` reselects a row.
    void show_runs(const std::string& id, std::size_t road, std::size_t cursor = 0);
    // Watch, keep, rename or delete one stored run, then back to the list.
    void run_action(const skyroads::LauncherCommand& command);

    ProductPlatform& platform_;
    skyroads::Settings& settings_;
    skyroads::UserDataStore& store_;
    skyroads::GameLibrary& library_;
    bool audio_ = true;
    skyroads::LibraryView view_;
    skyroads::SettingsView settings_view_;
    bool preview_shown_ = false;  // a live 3D preview was on the last frame
    bool settings_open_ = false;
    skyroads::UiCanvas canvas_;
    std::unordered_map<std::string, std::vector<std::uint8_t>> thumbnails_;
    std::unordered_map<std::string, std::vector<std::uint8_t>> road_select_art_;
    std::unordered_map<std::string, std::vector<std::vector<std::uint8_t>>> world_art_;
    std::unordered_map<std::string, std::unique_ptr<skyroads::ProductResources>> resources_;
    RoadPreview preview_;
    LookResolver looks_{library_};
    BackgroundPictures pictures_{library_};
    std::string preview_key_;
    // Native dialogs that have not answered yet, by the platform's request
    // number.
    std::map<int, FileRequest> file_requests_;
    std::unique_ptr<MenuMusic> menu_music_;
    std::string menu_music_key_;  // entry whose menu song plays
    double preview_started_ = 0.0;
    float density_ = 1.0f;
    skyroads::UiRect text_area_{};  // the text field last given to the keyboard
    float canvas_scale_ = 1.0f;
};

} // namespace shell
