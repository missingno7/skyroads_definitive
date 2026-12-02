// Detached decoder for the gameplay SFX.SND resource.
//
// The file starts with a little-endian table of absolute offsets.  Its first
// entry is also the table byte count, so N+1 offsets describe N samples.  Each
// sample record contains one Sound Blaster DSP time-constant byte followed by
// unsigned 8-bit mono PCM bytes.  The final offset is the file length.
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "lzs_decoder.hpp"
#include "sfx_event.hpp"

namespace skyroads {

inline constexpr std::size_t kGameplaySfxCount = 5;
inline constexpr uint32_t kSoundBlasterTimeBase = 1'000'000;

struct SfxSample {
    uint16_t file_offset = 0;
    uint16_t end_offset = 0;
    uint8_t time_constant = 0;
    std::vector<uint8_t> unsigned_pcm;

    constexpr uint16_t rate_divisor() const {
        return static_cast<uint16_t>(256u - time_constant);
    }

    constexpr uint32_t sample_rate_hz() const {
        return kSoundBlasterTimeBase / rate_divisor();
    }
};

struct SfxArchive {
    std::vector<uint16_t> offsets;
    std::vector<SfxSample> samples;

    const SfxSample& sample(SfxEvent event) const {
        const std::size_t index =
            static_cast<std::size_t>(sfx_selector(event));
        if (index >= samples.size()) {
            throw std::out_of_range(
                "SFX selector " + std::to_string(index) +
                " is not present in the archive");
        }
        return samples[index];
    }
};

class SfxArchiveError : public std::runtime_error {
public:
    explicit SfxArchiveError(const std::string& message)
        : std::runtime_error(message) {}
};

namespace sfx_archive_detail {

inline uint16_t read_u16(ByteView bytes, std::size_t offset) {
    if (offset > bytes.size || bytes.size - offset < 2u) {
        throw SfxArchiveError(
            "truncated SFX offset word at byte " +
            std::to_string(offset));
    }
    return static_cast<uint16_t>(
        static_cast<uint16_t>(bytes.data[offset]) |
        (static_cast<uint16_t>(bytes.data[offset + 1u]) << 8));
}

} // namespace sfx_archive_detail

inline SfxArchive decode_sfx_archive(ByteView bytes) {
    if (bytes.size != 0 && bytes.data == nullptr) {
        throw SfxArchiveError(
            "non-empty SFX archive has a null data pointer");
    }
    if (bytes.size < 4u) {
        throw SfxArchiveError(
            "SFX archive is too short for an offset table");
    }
    if (bytes.size >
        static_cast<std::size_t>(
            std::numeric_limits<uint16_t>::max())) {
        throw SfxArchiveError(
            "SFX archive cannot be addressed by 16-bit offsets");
    }

    const uint16_t table_bytes =
        sfx_archive_detail::read_u16(bytes, 0);
    if (table_bytes < 4u || (table_bytes & 1u) != 0u) {
        throw SfxArchiveError(
            "SFX offset table byte count is invalid");
    }
    if (static_cast<std::size_t>(table_bytes) > bytes.size) {
        throw SfxArchiveError(
            "SFX offset table is truncated");
    }

    const std::size_t offset_count =
        static_cast<std::size_t>(table_bytes) / 2u;
    SfxArchive archive;
    archive.offsets.reserve(offset_count);
    archive.samples.reserve(offset_count - 1u);
    for (std::size_t index = 0; index != offset_count; ++index) {
        const uint16_t offset =
            sfx_archive_detail::read_u16(bytes, index * 2u);
        if (!archive.offsets.empty() &&
            offset <= archive.offsets.back()) {
            throw SfxArchiveError(
                "SFX offsets are not strictly increasing");
        }
        if (static_cast<std::size_t>(offset) > bytes.size) {
            throw SfxArchiveError(
                "SFX offset " + std::to_string(index) +
                " is outside the file");
        }
        archive.offsets.push_back(offset);
    }
    if (archive.offsets.front() != table_bytes) {
        throw SfxArchiveError(
            "SFX sample data does not begin after the offset table");
    }
    if (static_cast<std::size_t>(archive.offsets.back()) != bytes.size) {
        throw SfxArchiveError(
            "SFX final offset does not equal the file length");
    }

    for (std::size_t index = 0;
         index + 1u != archive.offsets.size(); ++index) {
        const std::size_t start = archive.offsets[index];
        const std::size_t end = archive.offsets[index + 1u];
        if (end - start < 2u) {
            throw SfxArchiveError(
                "SFX sample " + std::to_string(index) +
                " has no PCM payload");
        }
        SfxSample sample;
        sample.file_offset =
            static_cast<uint16_t>(start);
        sample.end_offset =
            static_cast<uint16_t>(end);
        sample.time_constant = bytes.data[start];
        sample.unsigned_pcm.assign(
            bytes.data + start + 1u,
            bytes.data + end);
        archive.samples.push_back(std::move(sample));
    }
    return archive;
}

inline SfxArchive decode_sfx_archive(
    const std::vector<uint8_t>& bytes) {
    return decode_sfx_archive(ByteView(bytes));
}

// Stand-in for distributions that ship no SFX.SND (the 1992 Cosmonaut 2
// beta played its effects on the PC speaker): five one-sample records of
// unsigned-PCM silence. Gameplay timing never depends on sample length
// (kSoundEffectLength is fixed), so only the audible output changes.
inline SfxArchive silent_sfx_archive() {
    constexpr uint8_t kTimeConstant = 0xA6;  // ~11 kHz, like the originals
    constexpr uint8_t kSilence = 0x80;
    const std::size_t table = (kGameplaySfxCount + 1u) * 2u;
    std::vector<uint8_t> bytes(table);
    for (std::size_t i = 0; i <= kGameplaySfxCount; ++i) {
        const auto offset = static_cast<uint16_t>(table + i * 2u);
        bytes[i * 2u] = static_cast<uint8_t>(offset & 0xFFu);
        bytes[i * 2u + 1u] = static_cast<uint8_t>(offset >> 8);
    }
    for (std::size_t i = 0; i < kGameplaySfxCount; ++i) {
        bytes.push_back(kTimeConstant);
        bytes.push_back(kSilence);
    }
    return decode_sfx_archive(bytes);
}

} // namespace skyroads
