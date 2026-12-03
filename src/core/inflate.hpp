// Raw DEFLATE (RFC 1951) decoder for reading ZIP-packaged game
// distributions. Independently authored; no third-party code.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace skyroads {

// Decodes a raw deflate stream of at most `max_output` bytes: the size the
// container declares (a ZIP entry's, a PNG's rows). A stream that would
// give more is refused, so a small file cannot unpack into gigabytes.
// Throws std::runtime_error on malformed input.
std::vector<std::uint8_t> inflate_raw(const std::uint8_t* data,
                                      std::size_t size,
                                      std::size_t max_output);

} // namespace skyroads
