// One game session: a game (or a pack on its base game) running in the
// window until the player leaves it. It is one of three things, on one set
// of gameplay adapters, one sound output and one ProductFlow:
//   - the original game's own flow: intro, menus, road select, attract
//     mode (game_session_original.cpp);
//   - roads or a pack's maps played from the launcher, with the pause
//     menu, the results card, statistics and replays (game_session_roads.cpp);
//   - the replay player (game_session_replay.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app_product.hpp"
#include "audio_output.hpp"
#include "edition.hpp"
#include "game_content.hpp"
#include "gameplay_adapters.hpp"
#include "music_layout.hpp"
#include "picture_archive.hpp"
#include "product_flow.hpp"

namespace skyroads {
class AssetProvider;
class GameplayVisualAssets;
class GhostRun;
class Pack;
struct DecodedRoadLevel;
struct ProductUiSurface;
struct RoadDocument;
struct RunRecord;
struct Settings;
}

namespace shell {

class ProductPlatform;

// A game to run a session on: its files, where its progress and records
// are kept, and what it is.
struct LaunchTarget {
    std::shared_ptr<const skyroads::AssetProvider> provider;
    std::filesystem::path data_dir;
    std::string title;
    const skyroads::EditionProfile* profile = nullptr;
    std::string content_id;
};

// What one game session plays. As it stands: the original game from its
// intro.
struct SessionRequest {
    // The road of the game or the map of the pack to start at (1-based),
    // played with the pause menu and the results card. 0: the original game
    // from its intro (a pack: its first map).
    std::size_t start_road = 0;
    // A recorded run to watch instead of playing, and the moment to open it
    // paused at (seconds; negative: it plays from its start).
    std::shared_ptr<const skyroads::RunRecord> replay;
    double replay_at = -1.0;
    // A run to race against as the ghost on its road (otherwise your best).
    std::shared_ptr<const skyroads::RunRecord> ghost;
    // A pack: its maps are played instead of the game's roads. With it, its
    // backgrounds that aren't the base game's own worlds, by map id.
    std::shared_ptr<const skyroads::Pack> pack;
    std::map<std::string, skyroads::PictureArchive> pack_pictures;
    // An editor playtest: no statistics or replays are kept, and the finish
    // ends the session.
    bool playtest = false;
};

// One distribution by its place: a folder, a ZIP (its first folder that
// holds a distribution) or "archive.zip!/folder/in/it". `spec` is UTF-8
// text (the command line).
std::shared_ptr<const skyroads::AssetProvider> open_distribution(
    const std::string& spec);

// Runs one game session on `target` until it ends. What it plays is the
// request; `audio` false runs it without sound (--no-audio).
int run_game_session(
    SessionRequest request,
    bool audio,
    ProductPlatform& platform,
    skyroads::Settings& settings,
    const LaunchTarget& target);

// A pack map is drawn with the art of one of the base game's worlds; the
// scene is tagged with that world's first road (0..29).
std::size_t pack_scene_tag(int world);

// The road of a pack map as the game plays it and the previews show it.
// `position`: the map's place in its pack (0-based).
skyroads::DecodedRoadLevel pack_map_level(const skyroads::RoadDocument& road, std::size_t position);

// A run's outcome in a few words: its time when it finished, else
// "Crashed" or "Stopped" with how long it lasted.
std::string run_outcome(const skyroads::RunRecord& run);

class GameSession {
public:
    // `audio`: false runs the session without sound (--no-audio).
    GameSession(
        SessionRequest request,
        bool audio,
        ProductPersistence& persistence,
        ProductContent content,
        skyroads::ProductConfig config,
        skyroads::MusicLayout music,
        skyroads::Settings& settings,
        ProductPlatform& platform);
    ~GameSession();

    GameSession(const GameSession&) = delete;
    GameSession& operator=(const GameSession&) = delete;

    // Edition content id, written into recorded runs.
    void set_content_id(std::string id) { content_id_ = std::move(id); }

    // A demo edition: which roads it plays in full or as a preview, and
    // the order screen it shows for the others.
    void set_demo_gating(skyroads::DemoGating gating,
                         std::vector<uint8_t> order_screen);

    // Plays what the request says until it ends. Returns the process's
    // exit status.
    int run();

private:
    enum class RoadEnd { Completed, Crashed, Restart, Quit };

    // What is being played: one of the game's 30 roads, or a pack map
    // (its own road, drawn with the art of one of the base game's worlds).
    struct RoadSource {
        std::uint32_t number = 1;       // 1-based: road 1..30, or position in the pack
        std::size_t scene_tag = 0;      // 0..29: the road (game) or the world's first road (pack)
        std::shared_ptr<const skyroads::DecodedRoadLevel> level;  // pack map; null = game road
        std::size_t world = 0;
        bool final_road = false;
        std::string map;                // pack map id; empty = game road
        std::string title;              // "Road 7" or the map's name
        // The map's own background (its world replaced); null = the game's art.
        std::shared_ptr<const skyroads::GameplayVisualAssets> visuals;

        bool pack() const { return level != nullptr; }
        // Stats key: "7" for a game road, the map id for a pack map.
        std::string stats_key() const { return pack() ? map : std::to_string(number); }
    };

    // What the finish changed in this installation's records.
    struct FinishRecords {
        std::uint32_t previous_best = 0;  // ticks; 0 = first finish
        bool new_best = false;
    };

    enum class ResultsChoice { Retry, Next, Back };

    // ---- game_session.cpp: what the three share

    void apply_effects(
        const skyroads::ProductFlowEffects& effects);
    static skyroads::ProductGameResult product_game_result(
        const skyroads::ProductRunResult& result);
    skyroads::GameplayControlDevice
    gameplay_control_device() const;
    void settings_changed();
    // Starts road music the way the original level select does.
    void start_road_music();
    // sky2.c rnd(): one timer-noise byte per road-music pick.
    uint16_t next_random() { return timer_noise_.next(); }
    static std::uint64_t timer_noise_seed();

    // ---- game_session_original.cpp: the original game's own flow

    // From the intro on, until its Exit (or the window closes).
    int play_original_game();
    void show_level_select_game_return();
    void show_level_select_exit();
    void show_level_select_entry();
    void show_main_menu_exit();
    void show_main_menu_entry();
    bool wait_intro_ticks(
        const skyroads::ProductUiSurface& surface,
        uint16_t ticks);
    bool leave_intro(
        const skyroads::ProductUiSurface& surface,
        bool skipped);
    bool show_intro();
    skyroads::ProductUiSurface surface_for_screen(
        skyroads::ProductFlowScreen screen) const;
    void show_order_screen();
    // One road of the original menus (attract demo, level select)
    // through the native RoadRun. Esc ends the road at once, as in the
    // original; there is no pause menu here. A player road is recorded
    // into `record` when it is given.
    skyroads::ProductRunResult run_road(
        bool attract, std::size_t playable_level, std::uint64_t maximum_frames,
        bool show_level_only = false, std::optional<skyroads::RunRecord>* record = nullptr);

    // ---- game_session_roads.cpp: roads and pack maps from the launcher

    RoadSource game_road(std::size_t playable) const;
    RoadSource pack_map(std::size_t index) const;
    skyroads::DecodedRoadLevel level_of(const RoadSource& source) const;
    // The ghost for a road: the run picked in the launcher for this road,
    // else your best run on this version of it.
    std::optional<skyroads::GhostRun> ghost_for(const RoadSource& source,
                                                const skyroads::DecodedRoadLevel& level);
    // One road through the native RoadRun, frame by frame. Between frames
    // Esc opens the pause menu (the original aborted immediately).
    RoadEnd drive_road(const RoadSource& source, bool show_level_only,
                       skyroads::ProductRunResult& result,
                       std::optional<skyroads::RunRecord>& record);
    // The launcher's road loop for a game: crash restarts the road, the
    // finish shows the results, Esc pauses. Runs are recorded; the fastest
    // finish of each road is kept automatically.
    int play_roads(std::size_t road);
    // A pack, map after map from `first` (0-based): crash restarts the
    // map, the finish shows the results with Next map.
    int play_pack(std::size_t first);
    // Stats and replays for one finished or crashed run.
    FinishRecords keep_run(const RoadSource& source, bool completed,
                           const skyroads::ProductRunResult& result,
                           const std::optional<skyroads::RunRecord>& record);
    ResultsChoice show_results(const RoadSource& source, const skyroads::ProductRunResult& result,
                               const FinishRecords& records,
                               const std::optional<skyroads::RunRecord>& record);

    // ---- game_session_replay.cpp

    // The replay player: the recorded run in the full gameplay view
    // (faithful or enhanced, as set), with pause, 0.25x-4x, seeking and
    // single steps. Esc leaves.
    void watch_replay(const skyroads::RunRecord& run, const RoadSource& source);

    SessionRequest request_;
    ProductPersistence* persistence_;
    ProductContent content_;
    skyroads::Settings& settings_;
    ProductPlatform& platform_;
    skyroads::DemoGating demo_;
    std::vector<uint8_t> order_screen_bytes_;
    std::string content_id_;
    GameplayBridgeState bridge_;
    SdlGameplayInput input_;
    SdlGameplayVideo video_;
    SdlAudioOutput audio_;
    SdlGameplayAudio gameplay_audio_;
    skyroads::ProductFlow flow_;
    skyroads::ProductTimerNoise timer_noise_{timer_noise_seed()};
    bool main_menu_entry_pending_ = false;
    bool level_select_entry_pending_ = false;
    bool level_select_game_return_pending_ = false;
};

} // namespace shell
