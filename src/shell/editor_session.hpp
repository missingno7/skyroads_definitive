// The track editor on one of your packs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>

#include "background_chooser.hpp"
#include "editor_document.hpp"
#include "pack.hpp"
#include "pack_pictures.hpp"
#include "product_platform.hpp"
#include "road_format.hpp"
#include "road_preview.hpp"
#include "ui_canvas.hpp"

namespace skyroads {
class AssetProvider;
class EditorView;
class GameLibrary;
class ProductResources;
class UserDataStore;
struct EditorCommand;
struct LibraryEntry;
struct Settings;
}

namespace shell {

// The track editor on one of your packs: it edits one map at a time
// (Alt+PgUp/PgDn moves to the previous/next map), in the top-down grid or in
// 3D (F7), and Save writes the map back into the pack. Original games are
// never edited; their roads are copied into a pack first.
class EditorSession {
public:
    // Opens `entry` (one of your packs) on its map `map_index` (0-based).
    // `audio`: false plays its playtests without sound (--no-audio).
    EditorSession(ProductPlatform& platform,
                  skyroads::Settings& settings,
                  skyroads::UserDataStore& store,
                  skyroads::GameLibrary& library,
                  const skyroads::LibraryEntry& entry,
                  std::size_t map_index,
                  bool audio);
    ~EditorSession();

    // The map shown when the editor closed (0-based).
    std::size_t current_map() const { return index_; }

    // Returns false if the application should quit.
    bool run();

private:
    void open_map(std::size_t index);
    void show_title();
    // Keeps the open map's unsaved edits (and undo history) while another
    // map is shown.
    void stash_current();
    bool dirty() const;

    void open_background_chooser();
    // Applies a background choice to the open map and stores it in the
    // pack at once (only the pack's settings: unsaved road edits stay
    // unsaved).
    void background_chosen(const skyroads::BackgroundChoice& choice);
    void picture_chosen(const ProductPlatform::FileChoice& choice);
    void store_background();

    // Writes the open map (and any other edited map) into the pack.
    void save_all();

    float to_canvas(float points) const { return points * density_ / canvas_scale_; }
    bool dispatch(const UiEvent& e);
    bool perform(const skyroads::EditorCommand& command);

    // Plays the map as it is now (saved or not), from a row.
    void playtest(std::size_t from_row);

    void update_preview(bool needed = false);
    void draw(double t);

    struct Edited {
        skyroads::RoadDocument road;
        skyroads::EditorDocument document;
    };

    ProductPlatform& platform_;
    skyroads::Settings& settings_;
    skyroads::UserDataStore& store_;
    skyroads::GameLibrary& library_;
    bool audio_ = true;
    std::filesystem::path folder_;
    skyroads::Pack pack_;
    std::shared_ptr<const skyroads::AssetProvider> base_provider_;
    std::unique_ptr<skyroads::ProductResources> resources_;
    std::map<std::size_t, Edited> edited_;
    LookResolver looks_{library_};
    BackgroundPictures pictures_{library_};
    skyroads::BackgroundChooser chooser_;
    skyroads::UiCanvas overlay_;
    std::unique_ptr<skyroads::EditorView> view_;
    std::size_t index_ = 0;
    // Own-picture dialogs that have not answered yet: the platform's request
    // number, and the id of the map the picture is for.
    std::map<int, std::string> picture_requests_;
    bool text_input_ = false;
    skyroads::UiRect text_area_{};
    skyroads::UiCanvas canvas_;
    float density_ = 1.0f;
    float canvas_scale_ = 1.0f;
    float last_pointer_x_ = 0;
    float last_pointer_y_ = 0;
    float scroll_rest_x_ = 0, scroll_rest_y_ = 0;  // two-finger scroll not yet a whole row
    float zoom_rest_ = 0;                          // pinch not yet a whole zoom step
    std::uint64_t mesh_revision_ = ~std::uint64_t(0);
    RoadPreview preview_;
};

} // namespace shell
