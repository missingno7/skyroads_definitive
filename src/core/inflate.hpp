// Raw DEFLATE (RFC 1951) decoder for reading ZIP-packaged game
// distributions. Independently authored; no third-party code.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace skyroads {

// Decodes a raw deflate stream. `expected_size` is a capacity hint.
// Throws std::runtime_error on malformed input.
std::vector<std::uint8_t> inflate_raw(const std::uint8_t* data,
                                      std::size_t size,
                                      std::size_t expected_size = 0);

} // namespace skyroads
