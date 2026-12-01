#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "lzs_decoder.hpp"
#include "roads_archive.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

template <typename Exception, typename Action>
void check_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << message
                  << " (wrong exception: " << error.what() << ")\n";
        ++failures;
        return;
    }
    std::cerr << "FAIL: " << message << " (no exception)\n";
    ++failures;
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open " + path);
    }
    input.seekg(0, std::ios::end);
    const std::streamoff end = input.tellg();
    if (end < 0) {
        throw std::runtime_error("cannot size " + path);
    }
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(end));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) {
        throw std::runtime_error("cannot read " + path);
    }
    return bytes;
}

void write_file(
    const std::string& path, const std::vector<uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary);
    if (!output) {
        throw std::runtime_error("cannot create " + path);
    }
    if (!bytes.empty()) {
        output.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!output) {
        throw std::runtime_error("cannot write " + path);
    }
}

class BitWriter {
public:
    void put(uint32_t value, unsigned count) {
        for (unsigned index = 0; index < count; ++index) {
            const unsigned shift = count - index - 1;
            if (bits_ % 8 == 0) bytes_.push_back(0);
            bytes_.back() = static_cast<uint8_t>(
                bytes_.back() |
                (((value >> shift) & 1u) << (7u - bits_ % 8)));
            ++bits_;
        }
    }

    void literal(uint8_t value) {
        put(1, 1);
        put(1, 1);
        put(value, 8);
    }

    void near_match(
        std::size_t distance, std::size_t length,
        const skyroads::LzsWidths& widths) {
        put(0, 1);
        put(
            static_cast<uint32_t>(distance - 2),
            widths.near_distance_bits);
        put(
            static_cast<uint32_t>(length - 2),
            widths.match_length_bits);
    }

    void far_match(
        std::size_t distance, std::size_t length,
        const skyroads::LzsWidths& widths) {
        put(1, 1);
        put(0, 1);
        const std::size_t base =
            std::size_t{1} << widths.near_distance_bits;
        put(
            static_cast<uint32_t>(distance - base - 2),
            widths.far_distance_bits);
        put(
            static_cast<uint32_t>(length - 2),
            widths.match_length_bits);
    }

    const std::vector<uint8_t>& bytes() const { return bytes_; }
    std::size_t bits() const { return bits_; }

private:
    std::vector<uint8_t> bytes_;
    std::size_t bits_ = 0;
};

void append_u16(std::vector<uint8_t>& bytes, uint16_t value) {
    bytes.push_back(static_cast<uint8_t>(value));
    bytes.push_back(static_cast<uint8_t>(value >> 8));
}

std::vector<uint8_t> make_single_level_archive(
    const std::vector<uint8_t>& road,
    const skyroads::LzsWidths& widths,
    bool append_trailing_byte = false) {
    BitWriter writer;
    for (uint8_t byte : road) writer.literal(byte);

    std::vector<uint8_t> archive;
    append_u16(archive, 4);
    append_u16(
        archive, static_cast<uint16_t>(road.size()));
    append_u16(archive, 8);
    append_u16(archive, 200);
    append_u16(archive, 60);
    archive.resize(
        archive.size() + skyroads::kRoadsPaletteBytes, 0);
    archive.push_back(widths.match_length_bits);
    archive.push_back(widths.near_distance_bits);
    archive.push_back(widths.far_distance_bits);
    archive.insert(
        archive.end(), writer.bytes().begin(), writer.bytes().end());
    if (append_trailing_byte) archive.push_back(0);
    return archive;
}

std::vector<uint8_t> serialize_road(
    const skyroads::DecodedRoadLevel& level) {
    std::vector<uint8_t> bytes;
    bytes.reserve(level.decoded_byte_count());
    for (const skyroads::RoadRow& row : level.rows) {
        for (uint16_t word : row) {
            bytes.push_back(static_cast<uint8_t>(word));
            bytes.push_back(static_cast<uint8_t>(word >> 8));
        }
    }
    return bytes;
}

void test_lzs_literals_and_padding() {
    const skyroads::LzsWidths widths{3, 2, 3};
    BitWriter writer;
    writer.literal('A');
    writer.literal('B');
    writer.literal('C');
    const auto decoded = skyroads::decode_lzs_block(
        skyroads::ByteView(writer.bytes()), widths, 3);
    check(
        decoded.bytes ==
            std::vector<uint8_t>{'A', 'B', 'C'},
        "literal tokens must decode MSB-first");
    check(
        decoded.stats.consumed_bits == writer.bits(),
        "decoder must report its exact consumed bit count");
    check(
        decoded.stats.literal_tokens == 3 &&
            decoded.stats.match_tokens == 0,
        "literal statistics must be deterministic");
    check(
        skyroads::has_canonical_lzs_padding(
            skyroads::ByteView(writer.bytes()), writer.bits()),
        "zero low-bit padding must be canonical");

    std::vector<uint8_t> bad_padding = writer.bytes();
    bad_padding.back() |= 1;
    check(
        !skyroads::has_canonical_lzs_padding(
            skyroads::ByteView(bad_padding), writer.bits()),
        "non-zero low-bit padding must be rejected");
}

void test_lzs_overlapping_matches() {
    const skyroads::LzsWidths widths{3, 2, 3};
    BitWriter near;
    near.literal('A');
    near.literal('B');
    near.near_match(2, 6, widths);
    const auto repeated = skyroads::decode_lzs_block(
        skyroads::ByteView(near.bytes()), widths, 8);
    check(
        repeated.bytes ==
            std::vector<uint8_t>{
                'A', 'B', 'A', 'B', 'A', 'B', 'A', 'B'},
        "near match must support overlapping LZ copies");

    BitWriter far;
    for (uint8_t byte : std::array<uint8_t, 6>{
             'A', 'B', 'C', 'D', 'E', 'F'}) {
        far.literal(byte);
    }
    far.far_match(6, 6, widths);
    const auto distant = skyroads::decode_lzs_block(
        skyroads::ByteView(far.bytes()), widths, 12);
    check(
        distant.bytes ==
            std::vector<uint8_t>{
                'A', 'B', 'C', 'D', 'E', 'F',
                'A', 'B', 'C', 'D', 'E', 'F'},
        "far match must add the near-width distance base");
    check(
        distant.stats.literal_tokens == 6 &&
            distant.stats.match_tokens == 1,
        "mixed token statistics must be deterministic");
}

void test_lzs_failures() {
    const skyroads::LzsWidths widths{3, 2, 3};
    check_throws<skyroads::LzsError>(
        [&] {
            skyroads::decode_lzs_block(
                skyroads::ByteView(), widths, 1);
        },
        "truncated literal flag must fail");

    BitWriter back_before_start;
    back_before_start.near_match(2, 2, widths);
    check_throws<skyroads::LzsError>(
        [&] {
            skyroads::decode_lzs_block(
                skyroads::ByteView(back_before_start.bytes()),
                widths, 2);
        },
        "match before the decoded prefix must fail");

    BitWriter overrun;
    overrun.literal('A');
    overrun.literal('B');
    overrun.near_match(2, 6, widths);
    check_throws<skyroads::LzsError>(
        [&] {
            skyroads::decode_lzs_block(
                skyroads::ByteView(overrun.bytes()), widths, 7);
        },
        "match beyond the declared output must fail");

    check_throws<skyroads::LzsError>(
        [&] {
            skyroads::decode_lzs_block(
                skyroads::ByteView(), {0, 2, 3}, 0);
        },
        "zero width must fail even for an empty output");
    check_throws<skyroads::LzsError>(
        [&] {
            skyroads::decode_lzs_block(
                skyroads::ByteView(), {3, 32, 3}, 0);
        },
        "width greater than 31 must fail");

    const auto empty = skyroads::decode_lzs_block(
        skyroads::ByteView(), widths, 0);
    check(
        empty.bytes.empty() &&
            empty.stats.consumed_bits == 0,
        "valid zero-sized block must consume no bits");
}

void test_archive_failures(
    const std::vector<uint8_t>& real_archive) {
    check_throws<skyroads::RoadsArchiveError>(
        [] {
            skyroads::RoadsArchive::parse(
                std::vector<uint8_t>{});
        },
        "empty archive must fail");
    check_throws<skyroads::RoadsArchiveError>(
        [] {
            skyroads::RoadsArchive::parse(
                std::vector<uint8_t>{3, 0, 14, 0});
        },
        "unaligned first offset must fail");
    check_throws<skyroads::RoadsArchiveError>(
        [] {
            skyroads::RoadsArchive::parse(
                std::vector<uint8_t>{8, 0, 14, 0});
        },
        "directory beyond file must fail");

    std::vector<uint8_t> duplicate = real_archive;
    duplicate[4] = duplicate[0];
    duplicate[5] = duplicate[1];
    check_throws<skyroads::RoadsArchiveError>(
        [&] { skyroads::RoadsArchive::parse(duplicate); },
        "duplicate entry offsets must fail");

    std::vector<uint8_t> bad_length = real_archive;
    bad_length[2] = 13;
    bad_length[3] = 0;
    check_throws<skyroads::RoadsArchiveError>(
        [&] { skyroads::RoadsArchive::parse(bad_length); },
        "non-row-aligned road length must fail");

    const skyroads::LzsWidths widths{3, 2, 3};
    std::vector<uint8_t> one_row(14, 0);
    std::vector<uint8_t> bad_width =
        make_single_level_archive(one_row, widths);
    bad_width[
        4 + skyroads::kRoadsLevelHeaderBytes] = 0;
    check_throws<skyroads::RoadsArchiveError>(
        [&] { skyroads::RoadsArchive::parse(bad_width); },
        "invalid entry width must fail during directory parse");

    std::vector<uint8_t> bad_palette =
        make_single_level_archive(one_row, widths);
    bad_palette[
        4 + skyroads::kRoadsLevelConfigBytes] = 64;
    check_throws<skyroads::RoadsArchiveError>(
        [&] {
            skyroads::RoadsArchive::parse(bad_palette).decode(0);
        },
        "palette component above six bits must fail");

    std::vector<uint8_t> truncated =
        make_single_level_archive(one_row, widths);
    truncated.pop_back();
    check_throws<skyroads::RoadsArchiveError>(
        [&] {
            skyroads::RoadsArchive::parse(truncated).decode(0);
        },
        "truncated compressed road must fail");

    std::vector<uint8_t> trailing =
        make_single_level_archive(one_row, widths, true);
    check_throws<skyroads::RoadsArchiveError>(
        [&] {
            skyroads::RoadsArchive::parse(trailing).decode(0);
        },
        "unexplained trailing compressed byte must fail");

    std::vector<uint8_t> invalid_word(14, 0);
    invalid_word[1] = 8;
    std::vector<uint8_t> bad_road =
        make_single_level_archive(invalid_word, widths);
    check_throws<skyroads::RoadsArchiveError>(
        [&] {
            skyroads::RoadsArchive::parse(bad_road).decode(0);
        },
        "reserved road bits must fail");
}

std::vector<uint8_t> test_real_archive(
    const std::vector<uint8_t>& archive_bytes) {
    static constexpr std::array<uint16_t, 31> kDecodedSizes{
        2240, 770, 1610, 840, 1316, 1764, 672, 840,
        1484, 980, 1134, 2786, 2296, 1568, 3318, 2814,
        1918, 2142, 2282, 2058, 2604, 1820, 2240, 3136,
        1162, 2100, 2674, 2324, 3276, 1904, 2800,
    };
    static constexpr std::array<skyroads::LevelConfig, 31>
        kConfigs{{
            {8, 130, 60}, {8, 150, 180}, {8, 200, 42},
            {8, 200, 42}, {8, 100, 60}, {8, 200, 120},
            {8, 200, 60}, {7, 200, 60}, {8, 200, 60},
            {8, 50, 20}, {8, 200, 60}, {4, 200, 42},
            {8, 150, 60}, {8, 200, 60}, {8, 225, 111},
            {8, 200, 60}, {8, 200, 180}, {7, 175, 60},
            {8, 150, 60}, {4, 200, 60}, {20, 195, 120},
            {8, 200, 60}, {8, 130, 60}, {7, 145, 40},
            {8, 100, 60}, {8, 150, 30}, {12, 195, 45},
            {12, 200, 2}, {8, 225, 125}, {9, 120, 55},
            {8, 201, 100},
        }};

    check(
        archive_bytes.size() == 17095,
        "acceptance archive must be exactly 17,095 bytes");
    skyroads::RoadsArchive archive =
        skyroads::RoadsArchive::parse(archive_bytes);
    check(
        archive.level_count() == 31,
        "acceptance archive must expose all 31 entries");

    // Prove the archive owns its input rather than borrowing a caller buffer.
    std::vector<uint8_t> disposable = archive_bytes;
    skyroads::RoadsArchive owned =
        skyroads::RoadsArchive::parse(disposable);
    disposable.assign(disposable.size(), 0xFF);
    check(
        owned.decode(0).config == kConfigs[0],
        "archive must retain an owned byte copy");

    std::vector<uint8_t> canonical;
    for (std::size_t index = 0; index < 31; ++index) {
        const skyroads::RoadsArchiveEntry& metadata =
            archive.entry(index);
        check(
            metadata.decoded_bytes == kDecodedSizes[index],
            "entry " + std::to_string(index) +
                " decoded length must match the pinned directory");
        check(
            metadata.widths.match_length_bits == 5 &&
                metadata.widths.near_distance_bits == 8 &&
                metadata.widths.far_distance_bits ==
                    (index == 6 ? 9 : 10),
            "entry " + std::to_string(index) +
                " codec widths must match the shipped record");

        const skyroads::DecodedRoadLevel level =
            archive.decode(index);
        check(
            level.archive_index == index,
            "decoded level must preserve archive identity");
        check(
            level.config == kConfigs[index],
            "entry " + std::to_string(index) +
                " gameplay config must match");
        check(
            level.rows.size() * skyroads::kRoadRowBytes ==
                kDecodedSizes[index],
            "entry " + std::to_string(index) +
                " must decode to complete seven-lane rows");
        for (const skyroads::VgaColor& color : level.palette) {
            check(
                color.red <= 63 && color.green <= 63 &&
                    color.blue <= 63,
                "entry " + std::to_string(index) +
                    " palette must remain six-bit RGB");
        }
        for (const skyroads::RoadRow& row : level.rows) {
            for (uint16_t word : row) {
                check(
                    (word & 0xF800u) == 0 &&
                        (word & 0x0F00u) <= 0x0500u,
                    "entry " + std::to_string(index) +
                        " road word must use the shipped layout");
            }
        }

        const std::vector<uint8_t> road =
            serialize_road(level);
        canonical.insert(
            canonical.end(), road.begin(), road.end());
    }

    check(
        canonical.size() == 60872,
        "31 decoded roads must total 60,872 bytes");
    check(
        serialize_road(archive.decode(0)) ==
            serialize_road(archive.decode(22)),
        "duplicate attract/playable road entries must remain identical");
    check(
        skyroads::road_archive_index_for_playable(0) == 1 &&
            skyroads::road_archive_index_for_playable(29) == 30,
        "playable identities must map past attract entry zero");
    check_throws<std::out_of_range>(
        [] { skyroads::road_archive_index_for_playable(30); },
        "playable level selector 30 must be out of range");
    check_throws<std::out_of_range>(
        [&] { archive.entry(31); },
        "entry 31 must be out of range");
    check_throws<std::out_of_range>(
        [&] { archive.decode(0).cell(0, skyroads::kRoadLanes); },
        "lane seven must be out of range");
    return canonical;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) {
        std::cerr
            << "usage: roads_archive_test ROADS.LZS "
               "[decoded-output.bin]\n";
        return 2;
    }

    try {
        test_lzs_literals_and_padding();
        test_lzs_overlapping_matches();
        test_lzs_failures();
        const std::vector<uint8_t> archive = read_file(argv[1]);
        test_archive_failures(archive);
        const std::vector<uint8_t> canonical =
            test_real_archive(archive);
        if (argc == 3) write_file(argv[2], canonical);
    } catch (const std::exception& error) {
        std::cerr << "FAIL: unexpected exception: "
                  << error.what() << '\n';
        return 1;
    }

    if (failures != 0) {
        std::cerr << failures
                  << " roads/archive test(s) failed\n";
        return 1;
    }
    std::cout
        << "PASS roads-archive "
           "entries=31 rows=4348 decoded_bytes=60872 "
           "negative_cases=16 detached=yes\n";
    return 0;
}
