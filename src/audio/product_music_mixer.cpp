#include "product_music_mixer.hpp"

#include <limits>
#include <stdexcept>

namespace skyroads {
namespace {

static_assert(
    std::atomic<uint64_t>::is_always_lock_free,
    "product music command cursors must be lock-free");

constexpr uint64_t kFnv1a64Prime =
    UINT64_C(1099511628211);

void hash_register_byte(uint64_t& digest, uint8_t value) {
    digest ^= value;
    digest *= kFnv1a64Prime;
}

int16_t centered_opl_sample(const int16_t samples[2]) {
    const int32_t sum =
        static_cast<int32_t>(samples[0]) +
        static_cast<int32_t>(samples[1]);
    // Nuked's OPL2 compatibility mode routes identical values to A/B.
    // Averaging explicitly defines centered mono even if a future core
    // exposes an asymmetric stereo extension.
    return static_cast<int16_t>(sum / 2);
}

} // namespace

ProductMusicMixer::ProductMusicMixer(
    const MusicArchive& archive) {
    if (archive.song_count() != kDemoMusicSongCount &&
        archive.song_count() != kFullMusicSongCount &&
        archive.song_count() != kBetaMusicSongCount) {
        throw std::invalid_argument(
            "product music requires the eight-track beta, ten-track "
            "demo or fourteen-track full archive");
    }
    sequencers_.reserve(archive.song_count());
    for (std::size_t index = 0;
         index != archive.song_count(); ++index) {
        sequencers_.emplace_back(archive.decode(index));
    }
    OPL3_Reset(&chip_, kProductAudioSampleRateHz);
}

void ProductMusicMixer::enqueue(ProductMusicCommand command) {
    const uint64_t write =
        write_cursor_.load(std::memory_order_relaxed);
    commands_[
        static_cast<std::size_t>(
            write % kProductMusicCommandCapacity)] =
        command;
    write_cursor_.store(write + 1u, std::memory_order_release);
}

ProductMusicSubmitResult ProductMusicMixer::start_song(
    std::size_t song_index) {
    if (song_index >= sequencers_.size() ||
        song_index >
            static_cast<std::size_t>(
                std::numeric_limits<uint8_t>::max())) {
        return ProductMusicSubmitResult::InvalidSong;
    }
    // intro.c:play_song only stops and reloads MUZAX when Playing_Song
    // differs.  Keep the producer-side requested identity so duplicate menu
    // routing cannot reset the pending or active song between transitions.
    if (requested_song_ == static_cast<int>(song_index)) {
        return ProductMusicSubmitResult::Accepted;
    }
    const uint64_t write =
        write_cursor_.load(std::memory_order_relaxed);
    const uint64_t read =
        read_cursor_.load(std::memory_order_acquire);
    if (write - read >= kProductMusicCommandCapacity) {
        return ProductMusicSubmitResult::QueueFull;
    }
    enqueue({
        ProductMusicCommandKind::StartSong,
        static_cast<uint8_t>(song_index),
    });
    requested_song_ = static_cast<int>(song_index);
    return ProductMusicSubmitResult::Accepted;
}

ProductMusicSubmitResult ProductMusicMixer::stop() {
    const uint64_t write =
        write_cursor_.load(std::memory_order_relaxed);
    const uint64_t read =
        read_cursor_.load(std::memory_order_acquire);
    if (write - read >= kProductMusicCommandCapacity) {
        return ProductMusicSubmitResult::QueueFull;
    }
    enqueue({ProductMusicCommandKind::Stop, 0});
    requested_song_ = -1;
    return ProductMusicSubmitResult::Accepted;
}

std::size_t ProductMusicMixer::pending_commands() const {
    const uint64_t write =
        write_cursor_.load(std::memory_order_acquire);
    const uint64_t read =
        read_cursor_.load(std::memory_order_acquire);
    const uint64_t pending = write - read;
    return static_cast<std::size_t>(
        pending > kProductMusicCommandCapacity
            ? kProductMusicCommandCapacity
            : pending);
}

void ProductMusicMixer::reset_playback(
    std::size_t song_index) {
    active_song_ = song_index;
    sequencers_[song_index].reset();
    OPL3_Reset(&chip_, kProductAudioSampleRateHz);
    active_ = true;
    faulted_ = false;
    cadence_phase_ = kProductAudioSampleRateHz;
    playback_frames_ = 0;
    sequencer_ticks_ = 0;
    register_write_count_ = 0;
    register_write_digest_ =
        UINT64_C(14695981039346656037);
}

void ProductMusicMixer::apply(
    ProductMusicCommand command) {
    switch (command.kind) {
    case ProductMusicCommandKind::StartSong:
        reset_playback(command.song_index);
        return;
    case ProductMusicCommandKind::Stop:
        active_ = false;
        faulted_ = false;
        cadence_phase_ = 0;
        OPL3_Reset(&chip_, kProductAudioSampleRateHz);
        return;
    }
}

void ProductMusicMixer::drain_commands() {
    uint64_t read =
        read_cursor_.load(std::memory_order_relaxed);
    const uint64_t write =
        write_cursor_.load(std::memory_order_acquire);
    while (read != write) {
        apply(commands_[
            static_cast<std::size_t>(
                read % kProductMusicCommandCapacity)]);
        ++read;
    }
    read_cursor_.store(read, std::memory_order_release);
}

void ProductMusicMixer::write_register(
    uint8_t address, uint8_t value) {
    OPL3_WriteRegBuffered(&chip_, address, value);
    hash_register_byte(register_write_digest_, address);
    hash_register_byte(register_write_digest_, value);
    ++register_write_count_;
}

void ProductMusicMixer::tick_sequencer() {
    try {
        (void)sequencers_[active_song_].tick_to(
            [this](uint8_t address, uint8_t value) {
                write_register(address, value);
            },
            kProductMusicImmediateCommandBudget);
        ++sequencer_ticks_;
    } catch (const MusicSequencerError&) {
        // Product assets are fully validated before release.  This branch is
        // a bounded fail-silent guard for an invariant violation; valid
        // callback rendering never enters exception machinery.
        active_ = false;
        faulted_ = true;
        cadence_phase_ = 0;
        OPL3_Reset(&chip_, kProductAudioSampleRateHz);
    }
}

std::size_t ProductMusicMixer::render(
    ProductAudioFrame* output,
    std::size_t frame_count) {
    if (output == nullptr && frame_count != 0) {
        throw std::invalid_argument(
            "product music output is null");
    }

    drain_commands();
    std::size_t active_frames = 0;
    for (std::size_t frame = 0;
         frame != frame_count; ++frame) {
        ProductAudioFrame value{};
        if (active_) {
            if (cadence_phase_ >=
                kProductAudioSampleRateHz) {
                cadence_phase_ -=
                    kProductAudioSampleRateHz;
                tick_sequencer();
            }
            if (active_) {
                int16_t samples[2]{};
                OPL3_GenerateResampled(&chip_, samples);
                const int16_t mono =
                    centered_opl_sample(samples);
                value = {mono, mono};
                cadence_phase_ += kProductMusicTickRateHz;
                ++playback_frames_;
                ++active_frames;
            }
        }
        output[frame] = value;
    }
    return active_frames;
}

ProductAudibleMixer::ProductAudibleMixer(
    const SfxArchive& sfx_archive,
    const MusicArchive& music_archive)
    : sfx_(sfx_archive),
      music_(music_archive) {}

ProductAudibleRenderResult ProductAudibleMixer::render(
    ProductAudioFrame* output,
    std::size_t frame_count) {
    if (output == nullptr && frame_count != 0) {
        throw std::invalid_argument(
            "product audible output is null");
    }

    ProductAudibleRenderResult result;
    std::size_t cursor = 0;
    while (cursor != frame_count) {
        const std::size_t remaining = frame_count - cursor;
        const std::size_t count =
            remaining < music_scratch_.size()
                ? remaining
                : music_scratch_.size();
        result.sfx_frames +=
            sfx_.render(output + cursor, count);
        result.music_frames +=
            music_.render(music_scratch_.data(), count);
        for (std::size_t index = 0;
             index != count; ++index) {
            ProductAudioFrame& destination =
                output[cursor + index];
            const ProductAudioFrame& music =
                music_scratch_[index];
            destination.left = product_saturating_add_s16(
                destination.left, music.left);
            destination.right = product_saturating_add_s16(
                destination.right, music.right);
        }
        cursor += count;
    }
    return result;
}

} // namespace skyroads
