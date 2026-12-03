// The SDL audio device: music, effects and the intro sample.
#pragma once

#include <SDL3/SDL_audio.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "product_intro_pcm.hpp"
#include "product_music_mixer.hpp"

namespace skyroads {
struct Settings;
}

namespace shell {

class SdlAudioOutput {
public:
    // The archives and the sample are referred to, not copied: they must
    // outlive the output. When SDL's audio was not started (--no-audio,
    // SdlLifetime) there is no device and every call is accepted.
    SdlAudioOutput(
        const skyroads::SfxArchive& sfx,
        const skyroads::MusicArchive& music,
        const std::vector<uint8_t>& intro_sample);
    ~SdlAudioOutput();

    SdlAudioOutput(const SdlAudioOutput&) = delete;
    SdlAudioOutput& operator=(const SdlAudioOutput&) = delete;

    void start();

    void set_muted(bool muted);

    // Mute and the two volumes from the settings (the audio thread picks
    // them up at its next batch).
    void apply_settings(const skyroads::Settings& s);

    void play_intro_sample();
    void stop_intro_sample();

    skyroads::ProductMusicSubmitResult start_song(
        std::size_t song);

    skyroads::ProductAudioSubmitResult submit_sfx(
        const skyroads::GameplayAudioCommandTape& tape,
        const skyroads::ProductSfxPlaybackOptions& options);

    void begin_sfx_timeline();
    void advance_sfx_timeline(std::uint32_t logical_ticks);

    void set_suspended(bool suspended);

private:
    static void SDLCALL audio_requested(
        void* userdata,
        SDL_AudioStream* stream,
        int additional_amount,
        int total_amount);

    void render_requested(
        SDL_AudioStream* stream,
        int additional_amount);

    void mix_intro_sample(
        skyroads::ProductAudioFrame* output,
        std::size_t frame_count);

    skyroads::ProductAudibleMixer mixer_;
    skyroads::ProductSfxTimeline sfx_timeline_;
    skyroads::ProductIntroPcmPlayer intro_player_;
    bool enabled_ = false;
    SDL_AudioStream* stream_ = nullptr;
    std::atomic<bool> muted_{false};
    std::atomic<std::int32_t> music_gain_q15_{32768};
    std::atomic<std::int32_t> sound_gain_q15_{32768};
    std::atomic<bool> intro_desired_{false};
    std::atomic<std::uint64_t> intro_command_{0};
    std::atomic<bool> suspended_{false};
    std::uint64_t intro_seen_command_ = 0;
    // Accessed only by the application's control thread.  The callback owns
    // mixer_ consumption and is excluded during a score transition
    // (start_song).
    int requested_song_ = -1;
};

} // namespace shell
