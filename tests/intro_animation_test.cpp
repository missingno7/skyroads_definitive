#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "intro_animation.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path);
    input.seekg(0, std::ios::end);
    const std::streamoff size = input.tellg();
    if (size < 0) throw std::runtime_error("cannot size " + path);
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(size));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) throw std::runtime_error("cannot read " + path);
    return bytes;
}

class Fnv1a64 {
public:
    void byte(uint8_t value) {
        value_ ^= value;
        value_ *= UINT64_C(1099511628211);
    }
    void u16(uint16_t value) {
        byte(static_cast<uint8_t>(value));
        byte(static_cast<uint8_t>(value >> 8u));
    }
    void u64(uint64_t value) {
        for (unsigned shift = 0; shift != 64u; shift += 8u) {
            byte(static_cast<uint8_t>(value >> shift));
        }
    }
    uint64_t value() const { return value_; }
private:
    uint64_t value_ = UINT64_C(14695981039346656037);
};

std::string hex64(uint64_t value) {
    std::ostringstream output;
    output << std::hex << std::setfill('0')
           << std::setw(16) << value;
    return output.str();
}

template <typename Callback>
void expect_error(Callback callback, const std::string& label) {
    try {
        callback();
        check(false, label + " must fail");
    } catch (const skyroads::IntroAnimationError&) {
    }
}

uint64_t structural_digest(
    const skyroads::IntroAnimation& animation) {
    Fnv1a64 hash;
    hash.u64(animation.palette.size());
    for (const auto& color : animation.palette) {
        hash.byte(color.red);
        hash.byte(color.green);
        hash.byte(color.blue);
    }
    hash.u64(animation.ega_colors.size());
    for (uint16_t color : animation.ega_colors) hash.u16(color);
    hash.u64(animation.frames.size());
    for (const auto& frame : animation.frames) {
        hash.u64(frame.patches.size());
        for (const auto& patch : frame.patches) {
            hash.u16(patch.destination_offset);
            hash.u16(patch.lines);
            hash.u16(patch.line_length);
            hash.byte(patch.widths.match_length_bits);
            hash.byte(patch.widths.near_distance_bits);
            hash.byte(patch.widths.far_distance_bits);
            hash.u64(patch.pixels.size());
            for (uint8_t pixel : patch.pixels) hash.byte(pixel);
        }
    }
    return hash.value();
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: intro_animation_test ANIM.LZS\n";
        return 2;
    }
    try {
        const std::vector<uint8_t> bytes = read_file(argv[1]);
        const std::vector<uint8_t> original = bytes;
        const skyroads::IntroAnimation animation =
            skyroads::decode_intro_animation(bytes);
        check(bytes == original, "decoder mutated its input");
        check(animation.palette.size() == 102u, "palette count");
        check(
            animation.ega_colors.size() == animation.palette.size(),
            "EGA palette count");
        check(animation.frames.size() == 100u, "frame count");
        check(animation.patch_count() == 221u, "patch count");

        std::size_t decoded_pixels = 0u;
        std::size_t empty_frames = 0u;
        std::size_t maximum_patches = 0u;
        std::vector<uint8_t> canvas(
            skyroads::kIntroAnimationPixels, 0u);
        Fnv1a64 frame_hash;
        for (const auto& frame : animation.frames) {
            if (frame.patches.empty()) ++empty_frames;
            maximum_patches =
                std::max(maximum_patches, frame.patches.size());
            for (const auto& patch : frame.patches) {
                decoded_pixels += patch.pixels.size();
                check(
                    patch.pixels.size() ==
                        static_cast<std::size_t>(patch.lines) *
                            patch.line_length,
                    "patch dimensions");
            }
            skyroads::paint_intro_animation_frame(
                canvas.data(), canvas.size(), frame);
            for (uint8_t pixel : canvas) frame_hash.byte(pixel);
        }
        check(empty_frames < animation.frames.size(),
              "every animation frame is empty");
        check(maximum_patches > 1u, "patch grouping was lost");
        const uint64_t structure =
            structural_digest(animation);
        const uint64_t painted = frame_hash.value();
        check(decoded_pixels == 79'620u, "decoded pixel count");
        check(empty_frames == 17u, "empty-frame count");
        check(maximum_patches == 27u, "maximum patches per frame");
        check(
            structure == UINT64_C(0xf112509a41f2cb65),
            "structural digest");
        check(
            painted == UINT64_C(0x75815760cdc26185),
            "painted-frame digest");

        std::vector<uint8_t> corrupt = bytes;
        corrupt[0] = 'X';
        expect_error(
            [&] { skyroads::decode_intro_animation(corrupt); },
            "bad magic");
        corrupt = bytes;
        corrupt[4] = 0;
        corrupt[5] = 0;
        expect_error(
            [&] { skyroads::decode_intro_animation(corrupt); },
            "zero frames");
        corrupt = bytes;
        corrupt.resize(20u);
        expect_error(
            [&] { skyroads::decode_intro_animation(corrupt); },
            "truncated archive");
        corrupt = bytes;
        corrupt.push_back(0u);
        expect_error(
            [&] { skyroads::decode_intro_animation(corrupt); },
            "trailing byte");
        expect_error(
            [&] {
                skyroads::paint_intro_animation_frame(
                    nullptr, skyroads::kIntroAnimationPixels,
                    animation.frames.front());
            },
            "null canvas");

        if (failures != 0) {
            std::cerr << failures
                      << " intro animation test(s) failed\n";
            return 1;
        }
        std::cout
            << "PASS intro-animation"
            << " frames=" << animation.frames.size()
            << " patches=" << animation.patch_count()
            << " colors=" << animation.palette.size()
            << " decoded_pixels=" << decoded_pixels
            << " empty_frames=" << empty_frames
            << " maximum_patches=" << maximum_patches
            << " structure=" << hex64(structure)
            << " painted_frames=" << hex64(painted)
            << " negative_cases=5 detached=yes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr
            << "intro_animation_test: " << error.what() << '\n';
        return 1;
    }
}
