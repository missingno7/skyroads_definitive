#include "sdl_runtime.hpp"

#include <SDL3/SDL.h>

#include <stdexcept>

namespace shell {

[[noreturn]] void fail_sdl(const std::string& operation) {
    throw std::runtime_error(
        operation + " failed: " + SDL_GetError());
}

SdlLifetime::SdlLifetime(bool audio) {
#if defined(_WIN32)
    SDL_SetHint(SDL_HINT_OPENGL_ES_DRIVER, "1");
    SDL_SetHint(SDL_HINT_VIDEO_FORCE_EGL, "1");
#endif
    // Touches are recognised by the platform (touch_gestures.hpp for the
    // pointer screens, AndroidTouchControls for driving and the original's
    // menus); SDL's mouse events made from them would act a second time.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_InitFlags flags =
        SDL_INIT_VIDEO | SDL_INIT_GAMEPAD;
    if (audio) flags |= SDL_INIT_AUDIO;
    if (!SDL_Init(flags)) {
        fail_sdl("SDL_Init");
    }
#if defined(_WIN32)
    // ANGLE loads D3D11 dynamically.  Keep the backend module resident
    // for the process lifetime so late driver-worker completion cannot
    // jump into an unloaded d3d11.dll while SDL releases EGL.
    d3d11_process_pin_ = SDL_LoadObject("d3d11.dll");
    if (d3d11_process_pin_ == nullptr) {
        fail_sdl("SDL_LoadObject (d3d11.dll)");
    }
#endif
}

SdlLifetime::~SdlLifetime() {
    SDL_Quit();
    // d3d11_process_pin_ is intentionally not unloaded.  Windows releases
    // the process-lifetime reference after every SDL/ANGLE worker is gone.
}

} // namespace shell
