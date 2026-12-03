// SDL for the life of the program, and how its failures are reported.
#pragma once

#include <string>

namespace shell {

// Throws std::runtime_error: "<operation> failed: <SDL's error text>".
[[noreturn]] void fail_sdl(const std::string& operation);

// SDL_Init to SDL_Quit: video and gamepads, and audio when asked for.
class SdlLifetime {
public:
    explicit SdlLifetime(bool audio);
    ~SdlLifetime();

private:
#if defined(_WIN32)
    void* d3d11_process_pin_ = nullptr;
#endif
};

} // namespace shell
