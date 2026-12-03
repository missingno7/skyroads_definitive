// The SDL audio device: music, effects and the intro sample.
#pragma once

#include "product_content.hpp"

namespace shell {

class SdlAudioOutput {
public:
    SdlAudioOutput(
        const skyroads::SfxArchive& sfx,
        const skyroads::MusicArchive& music,
        const std::vector<uint8_t>& intro_sample,
        bool enabled)
        : mixer_(sfx, music),
          sfx_timeline_(sfx),
          intro_player_(intro_sample),
          enabled_(enabled) {
        if (!enabled_) return;
        trace("audio-open-begin");
        const SDL_AudioSpec spec{
            SDL_AUDIO_S16,
            static_cast<int>(
                skyroads::kProductAudioChannelCount),
            static_cast<int>(
                skyroads::kProductAudioSampleRateHz),
        };
        stream_ = SDL_OpenAudioDeviceStream(
            SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
            &spec, nullptr, nullptr);
        if (stream_ == nullptr) {
            fail_sdl("SDL_OpenAudioDeviceStream");
        }
        trace("audio-opened");
    }

    ~SdlAudioOutput() {
        if (stream_ != nullptr) {
            // Setting a null callback takes the stream lock and waits for an
            // in-progress callback.  No callback can touch this object after
            // this synchronization point.
            (void)SDL_SetAudioStreamGetCallback(
                stream_, nullptr, nullptr);
            (void)SDL_PauseAudioStreamDevice(stream_);
            SDL_DestroyAudioStream(stream_);
        }
    }

    SdlAudioOutput(const SdlAudioOutput&) = delete;
    SdlAudioOutput& operator=(const SdlAudioOutput&) = delete;

    void start() {
        if (!enabled_) return;
        if (!SDL_SetAudioStreamGetCallback(
                stream_, &SdlAudioOutput::audio_requested, this)) {
            fail_sdl("SDL_SetAudioStreamGetCallback");
        }
        if (!SDL_ResumeAudioStreamDevice(stream_)) {
            (void)SDL_SetAudioStreamGetCallback(
                stream_, nullptr, nullptr);
            fail_sdl("SDL_ResumeAudioStreamDevice");
        }
        trace("audio-resumed");
    }

    void set_muted(bool muted) {
        muted_.store(muted, std::memory_order_release);
    }

    // Mute and the two volumes from the settings (the audio thread picks
    // them up at its next batch).
    void apply_settings(const skyroads::Settings& s) {
        set_muted(s.muted);
        music_gain_q15_.store(volume_gain_q15(s.music_volume), std::memory_order_release);
        sound_gain_q15_.store(volume_gain_q15(s.sound_volume), std::memory_order_release);
    }

    // A volume in percent as a Q15 gain on a loudness curve (the square:
    // half way is a quarter of the amplitude, about 12 dB down).
    static std::int32_t volume_gain_q15(int percent) {
        const double v = double(std::clamp(percent, 0, 100)) / 100.0;
        return std::int32_t(std::lround(v * v * 32768.0));
    }

    bool muted() const {
        return muted_.load(std::memory_order_acquire);
    }

    void play_intro_sample() {
        intro_desired_.store(true, std::memory_order_release);
        intro_command_.fetch_add(1, std::memory_order_release);
    }

    void stop_intro_sample() {
        intro_desired_.store(false, std::memory_order_release);
        intro_command_.fetch_add(1, std::memory_order_release);
    }

    skyroads::ProductMusicSubmitResult start_song(
        std::size_t song) {
        if (!enabled_) {
            return skyroads::ProductMusicSubmitResult::Accepted;
        }
        // The original play_song() stops the OPL output before loading a
        // different score.  SDL may already hold rendered frames from the
        // previous score in its stream, so merely queueing the new sequencer
        // command can leave intro music audible after the main menu opens.
        // Serialize against the callback, submit the new command, then drop
        // only the stale queued PCM.  Repeated play_song(n) calls retain the
        // original no-restart behaviour.
        if (requested_song_ == static_cast<int>(song)) {
            trace_song("duplicate", song);
            return skyroads::ProductMusicSubmitResult::Accepted;
        }
        if (!SDL_LockAudioStream(stream_)) {
            fail_sdl("SDL_LockAudioStream");
        }
        const auto result = mixer_.start_song(song);
        if (result == skyroads::ProductMusicSubmitResult::Accepted) {
            if (!SDL_ClearAudioStream(stream_)) {
                (void)SDL_UnlockAudioStream(stream_);
                fail_sdl("SDL_ClearAudioStream");
            }
            requested_song_ = static_cast<int>(song);
            trace_song("queued", song);
        }
        if (!SDL_UnlockAudioStream(stream_)) {
            fail_sdl("SDL_UnlockAudioStream");
        }
        return result;
    }

    skyroads::ProductAudioSubmitResult submit_sfx(
        const skyroads::GameplayAudioCommandTape& tape,
        const skyroads::ProductSfxPlaybackOptions& options) {
        if (!enabled_) {
            return skyroads::ProductAudioSubmitResult::Accepted;
        }
        return sfx_timeline_.submit(tape, options);
    }

    void begin_sfx_timeline() {
        if (enabled_) sfx_timeline_.begin_level();
    }

    void advance_sfx_timeline(std::uint32_t logical_ticks) {
        if (enabled_) sfx_timeline_.advance_by(logical_ticks);
    }

    bool enabled() const { return enabled_; }

    std::uint64_t render_batches() const {
        return render_batches_.load(std::memory_order_acquire);
    }

    bool callback_failed() const {
        return callback_failed_.load(std::memory_order_acquire);
    }

    void set_suspended(bool suspended) {
        const bool previous =
            suspended_.exchange(
                suspended, std::memory_order_acq_rel);
        if (previous == suspended) return;
        suspension_transitions_.fetch_add(
            1, std::memory_order_release);
        if (!enabled_) return;
        const bool succeeded =
            suspended
            ? SDL_PauseAudioStreamDevice(stream_)
            : SDL_ResumeAudioStreamDevice(stream_);
        if (!succeeded) {
            fail_sdl(
                suspended
                ? "SDL_PauseAudioStreamDevice"
                : "SDL_ResumeAudioStreamDevice");
        }
    }

    bool suspended() const {
        return suspended_.load(std::memory_order_acquire);
    }

    std::uint64_t suspension_transitions() const {
        return suspension_transitions_.load(
            std::memory_order_acquire);
    }

    std::uint64_t intro_frames_rendered() const {
        return intro_frames_rendered_.load(
            std::memory_order_acquire);
    }

private:
    static void SDLCALL audio_requested(
        void* userdata,
        SDL_AudioStream* stream,
        int additional_amount,
        int total_amount) {
        (void)total_amount;
        static_cast<SdlAudioOutput*>(userdata)->render_requested(
            stream, additional_amount);
    }

    void render_requested(
        SDL_AudioStream* stream,
        int additional_amount) {
        if (additional_amount <= 0) return;
        constexpr std::size_t kFrames =
            skyroads::kProductMixScratchFrames;
        std::array<skyroads::ProductAudioFrame, kFrames> samples{};
        std::array<skyroads::ProductAudioFrame, kFrames> sfx{};
        std::array<skyroads::ProductAudioFrame, kFrames> intro{};
        const std::int32_t music_gain = music_gain_q15_.load(std::memory_order_acquire);
        const std::int32_t sound_gain = sound_gain_q15_.load(std::memory_order_acquire);
        const auto scaled = [](skyroads::ProductAudioFrame f, std::int32_t gain) {
            if (gain >= 32768) return f;
            return skyroads::ProductAudioFrame{skyroads::product_scale_s16_q15(f.left, gain),
                                               skyroads::product_scale_s16_q15(f.right, gain)};
        };
        std::size_t frames_remaining =
            (static_cast<std::size_t>(additional_amount) +
             sizeof(skyroads::ProductAudioFrame) - 1u) /
            sizeof(skyroads::ProductAudioFrame);
        while (frames_remaining != 0) {
            const std::size_t requested_frames =
                std::min<std::size_t>(
                    kFrames, frames_remaining);
            mixer_.render(samples.data(), requested_frames);
            (void)sfx_timeline_.drain(sfx.data(), requested_frames);
            // The intro's sample counts with the effects.
            std::fill(intro.begin(), intro.begin() + std::ptrdiff_t(requested_frames),
                      skyroads::ProductAudioFrame{});
            mix_intro_sample(intro.data(), requested_frames);
            for (std::size_t index = 0;
                 index != requested_frames; ++index) {
                const skyroads::ProductAudioFrame music = scaled(samples[index], music_gain);
                skyroads::ProductAudioFrame effects = sfx[index];
                effects.left = skyroads::product_saturating_add_s16(effects.left, intro[index].left);
                effects.right = skyroads::product_saturating_add_s16(effects.right, intro[index].right);
                effects = scaled(effects, sound_gain);
                samples[index].left =
                    skyroads::product_saturating_add_s16(
                        music.left, effects.left);
                samples[index].right =
                    skyroads::product_saturating_add_s16(
                        music.right, effects.right);
            }
            if (muted_.load(std::memory_order_acquire)) {
                for (std::size_t index = 0;
                     index < requested_frames; ++index) {
                    samples[index] = {};
                }
            }
            const std::size_t produced_bytes =
                requested_frames *
                sizeof(skyroads::ProductAudioFrame);
            if (!SDL_PutAudioStreamData(
                    stream, samples.data(),
                    static_cast<int>(produced_bytes))) {
                callback_failed_.store(
                    true, std::memory_order_release);
                return;
            }
            frames_remaining -= requested_frames;
            render_batches_.fetch_add(
                1, std::memory_order_release);
        }
    }

    void mix_intro_sample(
        skyroads::ProductAudioFrame* output,
        std::size_t frame_count) {
        const std::uint64_t command =
            intro_command_.load(std::memory_order_acquire);
        if (command != intro_seen_command_) {
            intro_seen_command_ = command;
            if (intro_desired_.load(
                    std::memory_order_acquire)) {
                intro_player_.restart();
            } else {
                intro_player_.stop();
            }
        }
        const std::size_t mixed =
            intro_player_.mix(output, frame_count);
        intro_frames_rendered_.fetch_add(
            mixed, std::memory_order_release);
    }

    skyroads::ProductAudibleMixer mixer_;
    skyroads::ProductSfxTimeline sfx_timeline_;
    skyroads::ProductIntroPcmPlayer intro_player_;
    bool enabled_ = false;
    SDL_AudioStream* stream_ = nullptr;
    std::atomic<bool> muted_{false};
    std::atomic<std::int32_t> music_gain_q15_{32768};
    std::atomic<std::int32_t> sound_gain_q15_{32768};
    std::atomic<bool> callback_failed_{false};
    std::atomic<std::uint64_t> render_batches_{0};
    std::atomic<bool> intro_desired_{false};
    std::atomic<std::uint64_t> intro_command_{0};
    std::atomic<std::uint64_t> intro_frames_rendered_{0};
    std::atomic<bool> suspended_{false};
    std::atomic<std::uint64_t> suspension_transitions_{0};
    std::uint64_t intro_seen_command_ = 0;
    // Accessed only by the application's control thread.  The callback owns
    // mixer_ consumption and is excluded during a score transition above.
    int requested_song_ = -1;
};

} // namespace shell
