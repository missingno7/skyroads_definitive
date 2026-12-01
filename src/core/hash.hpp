// Small, dependency-free content hashing used for asset fingerprints and
// stable content-derived library identities.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace skyroads {

std::uint32_t crc32(const std::uint8_t* data, std::size_t size,
                    std::uint32_t seed = 0);
inline std::uint32_t crc32(const std::vector<std::uint8_t>& bytes) {
    return crc32(bytes.data(), bytes.size());
}

class Sha256 {
public:
    Sha256();
    void update(const std::uint8_t* data, std::size_t size);
    void update(const std::vector<std::uint8_t>& bytes) {
        update(bytes.data(), bytes.size());
    }
    void update(const std::string& text) {
        update(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    }
    std::array<std::uint8_t, 32> finish();
    std::string finish_hex();

private:
    void block(const std::uint8_t* chunk);
    std::array<std::uint32_t, 8> state_;
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffered_ = 0;
    std::uint64_t length_ = 0;
};

std::string sha256_hex(const std::vector<std::uint8_t>& bytes);

// 64-bit FNV-1a, used for fast deterministic state hashing.
constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ull;
inline std::uint64_t fnv1a(const void* data, std::size_t size,
                           std::uint64_t hash = kFnvOffset) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 0x100000001b3ull;
    }
    return hash;
}

} // namespace skyroads
