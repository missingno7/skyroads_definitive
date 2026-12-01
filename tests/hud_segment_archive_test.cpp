#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "hud_segment_archive.hpp"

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
    const std::streamoff end = input.tellg();
    if (end < 0) throw std::runtime_error("cannot size " + path);
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(end));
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
        byte(static_cast<uint8_t>(value >> 8));
    }
    void u64(uint64_t value) {
        for (unsigned shift = 0; shift != 64; shift += 8) {
            byte(static_cast<uint8_t>(value >> shift));
        }
    }
    uint64_t value() const { return value_; }
private:
    uint64_t value_ = UINT64_C(14695981039346656037);
};

uint64_t digest(const skyroads::HudSegmentArchive& archive) {
    Fnv1a64 hash;
    hash.u64(archive.segments.size());
    for (const auto& segment : archive.segments) {
        hash.u16(segment.destination_offset);
        hash.byte(segment.width);
        hash.byte(segment.height);
        hash.u64(segment.mask.size());
        for (uint8_t value : segment.mask) hash.byte(value);
    }
    return hash.value();
}

std::string hex64(uint64_t value) {
    std::ostringstream output;
    output << std::hex << std::setfill('0')
           << std::setw(16) << value;
    return output.str();
}

template <typename Callback>
void expect_error(Callback callback, const std::string& name) {
    try {
        callback();
        check(false, name + " must fail");
    } catch (const skyroads::HudSegmentArchiveError&) {
    }
}

void negative_cases(const std::vector<uint8_t>& speed) {
    expect_error(
        [] {
            skyroads::decode_hud_segment_archive(
                skyroads::ByteView(nullptr, 1), 1);
        },
        "null input");
    expect_error(
        [&] { skyroads::decode_hud_segment_archive(speed, 0); },
        "zero count");
    expect_error(
        [] {
            skyroads::decode_hud_segment_archive(
                std::vector<uint8_t>{0}, 1);
        },
        "truncated table");

    {
        auto corrupt = speed;
        corrupt[0] = 1;
        expect_error(
            [&] {
                skyroads::decode_hud_segment_archive(corrupt, 34);
            },
            "nonzero first offset");
    }
    {
        auto corrupt = speed;
        corrupt[2] = 0;
        corrupt[3] = 0;
        expect_error(
            [&] {
                skyroads::decode_hud_segment_archive(corrupt, 34);
            },
            "duplicate offset");
    }
    {
        auto corrupt = speed;
        corrupt[68 + 2] = 0;
        expect_error(
            [&] {
                skyroads::decode_hud_segment_archive(corrupt, 34);
            },
            "zero width");
    }
    {
        auto corrupt = speed;
        corrupt[68 + 4] = 3;
        expect_error(
            [&] {
                skyroads::decode_hud_segment_archive(corrupt, 34);
            },
            "invalid mask value");
    }
    {
        auto corrupt = speed;
        corrupt.pop_back();
        expect_error(
            [&] {
                skyroads::decode_hud_segment_archive(corrupt, 34);
            },
            "truncated final segment");
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: hud_segment_archive_test <asset-directory>\n";
        return 2;
    }
    try {
        const std::string root = argv[1];
        struct Fixture {
            const char* name;
            std::size_t count;
            uint64_t expected_digest;
        };
        const std::vector<Fixture> fixtures{
            {"SPEED.DAT", 34, UINT64_C(0x929925bc473d6309)},
            {"OXY_DISP.DAT", 10, UINT64_C(0xeb5f650d2eabf55a)},
            {"FUL_DISP.DAT", 10, UINT64_C(0x282290c4f71a2f0a)},
        };

        Fnv1a64 combined;
        std::size_t mask_bytes = 0;
        for (const Fixture& fixture : fixtures) {
            const auto archive =
                skyroads::decode_hud_segment_archive(
                    read_file(root + "/" + fixture.name),
                    fixture.count);
            check(
                archive.segments.size() == fixture.count,
                std::string(fixture.name) + " count differs");
            for (const auto& segment : archive.segments) {
                check(
                    segment.destination_offset < 320u * 200u,
                    std::string(fixture.name) +
                        " destination is off-screen");
                mask_bytes += segment.mask.size();
            }
            const uint64_t value = digest(archive);
            check(
                value == fixture.expected_digest,
                std::string(fixture.name) + " digest differs");
            combined.u64(value);
            std::cout
                << "ASSET name=" << fixture.name
                << " segments=" << archive.segments.size()
                << " digest=" << hex64(value) << '\n';
        }

        const auto speed_bytes = read_file(root + "/SPEED.DAT");
        negative_cases(speed_bytes);
        if (failures != 0) {
            std::cerr << failures
                      << " HUD segment archive test(s) failed\n";
            return 1;
        }
        std::cout
            << "PASS hud-segment-archive assets=3 segments=54"
            << " mask_bytes=" << mask_bytes
            << " combined=" << hex64(combined.value())
            << " negative_cases=8 detached=yes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "hud_segment_archive_test: "
                  << error.what() << '\n';
        return 1;
    }
}
