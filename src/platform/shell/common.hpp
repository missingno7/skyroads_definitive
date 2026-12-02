// Shared includes and declarations for the SDL product shell (src/platform/shell/*.hpp).
// The shell is one translation unit today (app_sdl.cpp); its parts are
// headers in dependency order, each including the one before it.
#pragma once

#include "app_product.hpp"
#include "road_run.hpp"
#include "ghost.hpp"
#include "android_touch_controls.hpp"

#include <SDL3/SDL.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "asset_provider.hpp"
#include "car_inside_tunnel.hpp"
#include "pack.hpp"
#include "png.hpp"
#include "world_picture.hpp"
#include "hash.hpp"
#include "edition.hpp"
#include "editor_document.hpp"
#include "editor_view.hpp"
#include "road_format.hpp"
#include "library.hpp"
#include "library_view.hpp"
#include "road_stats.hpp"
#include "run_library.hpp"
#include "menu_view.hpp"
#include "background_chooser.hpp"
#include "picture_grid.hpp"
#include "replay_bar.hpp"
#include "replay_playback.hpp"
#include "settings_view.hpp"
#include "ui_canvas.hpp"
#include "demo_controller.hpp"
#include "faithful_frame.hpp"
#include "gameplay_audio.hpp"
#include "gameplay_completion_raster.hpp"
#include "gameplay_picture.hpp"
#include "gameplay_scene.hpp"
#include "intro_animation.hpp"
#include "music_archive.hpp"
#include "picture_archive.hpp"
#include "product_flow.hpp"
#include "product_input.hpp"
#include "product_intro_pcm.hpp"
#include "product_music_mixer.hpp"
#include "product_platform_defaults.hpp"
#include "product_presentation.hpp"
#include "product_runtime_settings.hpp"
#include "product_scene_mesh.hpp"
#include "product_ui.hpp"
#include "sdl_gles3_api.hpp"
#include "sfx_archive.hpp"



namespace shell {

using skyroads::ProductAction;
using skyroads::ProductInputSource;

} // namespace shell
