#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "picture_archive.hpp"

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

uint64_t digest(const skyroads::PictureArchive& archive) {
    Fnv1a64 hash;
    hash.u64(archive.palette.size());
    for (const auto& color : archive.palette) {
        hash.byte(color.red);
        hash.byte(color.green);
        hash.byte(color.blue);
    }
    hash.u64(archive.ega_colors.size());
    for (uint16_t color : archive.ega_colors) hash.u16(color);
    hash.u64(archive.pictures.size());
    for (const auto& picture : archive.pictures) {
        hash.u16(picture.destination_offset);
        hash.u16(picture.lines);
        hash.u16(picture.line_length);
        hash.byte(picture.widths.match_length_bits);
        hash.byte(picture.widths.near_distance_bits);
        hash.byte(picture.widths.far_distance_bits);
        hash.u64(picture.pixels.size());
        for (uint8_t pixel : picture.pixels) hash.byte(pixel);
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
void expect_error(Callback callback, const std::string& label) {
    try {
        callback();
        check(false, label + " must fail");
    } catch (const skyroads::PictureArchiveError&) {
    }
}

void test_negative_cases() {
    expect_error(
        [] {
            skyroads::decode_picture_archive(
                skyroads::ByteView(nullptr, 1));
        },
        "null non-empty input");
    expect_error(
        [] {
            skyroads::decode_picture_archive(
                std::vector<uint8_t>{});
        },
        "empty input");
    expect_error(
        [] {
            skyroads::decode_picture_archive(
                std::vector<uint8_t>{'N', 'O', 'P', 'E'});
        },
        "unknown tag");
    expect_error(
        [] {
            skyroads::decode_picture_archive(
                std::vector<uint8_t>{
                    'C', 'M', 'A', 'P', 1, 0, 0});
        },
        "truncated palette");
    expect_error(
        [] {
            skyroads::decode_picture_archive(
                std::vector<uint8_t>{
                    'C', 'M', 'A', 'P', 1,
                    64, 0, 0, 0, 0});
        },
        "invalid VGA component");
    expect_error(
        [] {
            skyroads::decode_picture_archive(
                std::vector<uint8_t>{
                    'P', 'I', 'C', 'T',
                    0, 0, 1, 0, 1, 0, 2, 9, 12, 0});
        },
        "picture before palette");
    expect_error(
        [] {
            skyroads::decode_picture_archive(
                std::vector<uint8_t>{
                    'C', 'M', 'A', 'P', 1,
                    0, 0, 0, 0, 0,
                    'P', 'I', 'C', 'T',
                    0, 0, 0, 0, 1, 0, 2, 9, 12, 0});
        },
        "zero picture dimension");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: picture_archive_test <asset-directory>\n";
        return 2;
    }
    try {
        const std::string root = argv[1];
        const std::vector<std::string> names{
            "WORLD0.LZS", "WORLD1.LZS", "WORLD2.LZS",
            "WORLD3.LZS", "WORLD4.LZS", "WORLD5.LZS",
            "WORLD6.LZS", "WORLD7.LZS", "WORLD8.LZS",
            "WORLD9.LZS", "CARS.LZS", "DASHBRD.LZS",
        };
        const std::map<std::string, uint64_t> expected_digests{
            {"WORLD0.LZS", UINT64_C(0xf739c2a19855d32a)},
            {"WORLD1.LZS", UINT64_C(0x01c58ad065f4b804)},
            {"WORLD2.LZS", UINT64_C(0x167986daef7c1dbd)},
            {"WORLD3.LZS", UINT64_C(0x710606b8ba2d40c4)},
            {"WORLD4.LZS", UINT64_C(0x9fe926dbe6251e9f)},
            {"WORLD5.LZS", UINT64_C(0x603b1436db14f485)},
            {"WORLD6.LZS", UINT64_C(0xe3b3258f686c1d74)},
            {"WORLD7.LZS", UINT64_C(0x1af6bb51ac616c31)},
            {"WORLD8.LZS", UINT64_C(0x0647d2c30fd71142)},
            {"WORLD9.LZS", UINT64_C(0x8486d71e1b1f5346)},
            {"CARS.LZS", UINT64_C(0x3c61e023f5d8f907)},
            {"DASHBRD.LZS", UINT64_C(0x36920701aa677d31)},
        };

        Fnv1a64 combined;
        std::size_t picture_count = 0;
        std::size_t decoded_bytes = 0;
        for (const std::string& name : names) {
            const auto archive = skyroads::decode_picture_archive(
                read_file(root + "/" + name));
            check(!archive.palette.empty(), name + " has no palette");
            check(
                archive.palette.size() == archive.ega_colors.size(),
                name + " palette/EGA count differs");
            check(!archive.pictures.empty(), name + " has no picture");
            for (std::size_t picture_index = 0;
                 picture_index != archive.pictures.size();
                 ++picture_index) {
                const auto& picture = archive.pictures[picture_index];
                check(
                    picture.pixels.size() ==
                        static_cast<std::size_t>(picture.lines) *
                            picture.line_length,
                    name + " decoded dimensions differ");
                uint8_t maximum_pixel = 0;
                for (uint8_t pixel : picture.pixels) {
                    if (pixel > maximum_pixel) maximum_pixel = pixel;
                }
                if (name == "DASHBRD.LZS") {
                    // Record zero is the VGA dashboard.  Its deliberate local
                    // value 50 sits one beyond the 0..49 CMAP entries; when
                    // rebased at DASHBOARD_COLOR (92) it selects background
                    // palette slot 142.  Record one is the preserved EGA
                    // source and uses 0..15.
                    check(
                        maximum_pixel ==
                            (picture_index == 0 ? 50u : 15u),
                        name + " dashboard value domain differs");
                } else {
                    check(
                        maximum_pixel < archive.palette.size(),
                        name + " VGA picture exceeds local palette");
                }
                decoded_bytes += picture.pixels.size();
            }
            picture_count += archive.pictures.size();
            const uint64_t file_digest = digest(archive);
            check(
                file_digest == expected_digests.at(name),
                name + " decoded digest differs");
            combined.u64(file_digest);
            std::cout << "ASSET name=" << name
                      << " colors=" << archive.palette.size()
                      << " pictures=" << archive.pictures.size()
                      << " digest=" << hex64(file_digest) << '\n';
        }

        const auto cars = skyroads::decode_picture_archive(
            read_file(root + "/CARS.LZS"));
        check(cars.palette.size() == 20, "CARS palette count");
        check(cars.pictures.size() == 1, "CARS picture count");
        if (!cars.pictures.empty()) {
            check(cars.pictures[0].destination_offset == 0,
                  "CARS destination");
            check(cars.pictures[0].lines == 2310, "CARS lines");
            check(cars.pictures[0].line_length == 24, "CARS line length");
        }

        const auto dashboard = skyroads::decode_picture_archive(
            read_file(root + "/DASHBRD.LZS"));
        check(dashboard.palette.size() == 50, "dashboard palette count");
        check(dashboard.pictures.size() == 2, "dashboard picture count");
        if (dashboard.pictures.size() == 2) {
            check(
                dashboard.pictures[0].destination_offset ==
                    129u * 320u,
                "VGA dashboard destination");
            check(
                dashboard.pictures[0].lines == 71 &&
                    dashboard.pictures[0].line_length == 320,
                "VGA dashboard dimensions");
        }

        const auto world0 = skyroads::decode_picture_archive(
            read_file(root + "/WORLD0.LZS"));
        check(world0.palette.size() == 114, "WORLD0 palette count");
        check(world0.pictures.size() == 1, "WORLD0 picture count");
        if (!world0.pictures.empty()) {
            check(
                world0.pictures[0].destination_offset == 0 &&
                    world0.pictures[0].lines == 138 &&
                    world0.pictures[0].line_length == 320,
                "WORLD0 dimensions");
        }

        struct SequenceExpectation {
            const char* name;
            std::vector<std::size_t> pictures;
            std::vector<std::size_t> colors;
        };
        const std::vector<SequenceExpectation> sequences{
            {
                "INTRO.LZS",
                {1, 1, 1, 1, 1, 1, 1, 1, 1},
                {38, 80, 12, 5, 5, 9, 10, 9, 7},
            },
            {"MAINMENU.LZS", {3}, {3}},
            {"SETMENU.LZS", {1, 10}, {34, 3}},
            {"HELPMENU.LZS", {1, 1, 1}, {16, 31, 16}},
            {"GOMENU.LZS", {1, 1}, {212, 10}},
        };
        std::size_t menu_streams = 0;
        std::size_t menu_pictures = 0;
        for (const SequenceExpectation& expectation : sequences) {
            const auto decoded =
                skyroads::decode_picture_archive_sequence(
                    read_file(root + "/" + expectation.name));
            check(
                decoded.size() == expectation.pictures.size(),
                std::string(expectation.name) +
                    " stream count differs");
            if (decoded.size() != expectation.pictures.size()) {
                continue;
            }
            menu_streams += decoded.size();
            for (std::size_t index = 0;
                 index < decoded.size(); ++index) {
                check(
                    decoded[index].pictures.size() ==
                        expectation.pictures[index],
                    std::string(expectation.name) +
                        " picture count differs in stream " +
                        std::to_string(index));
                check(
                    decoded[index].palette.size() ==
                        expectation.colors[index],
                    std::string(expectation.name) +
                        " palette count differs in stream " +
                        std::to_string(index));
                menu_pictures += decoded[index].pictures.size();
            }
        }
        expect_error(
            [] {
                skyroads::decode_picture_archive_sequence(
                    std::vector<uint8_t>{});
            },
            "empty picture sequence");

        {
            std::vector<uint8_t> corrupt =
                read_file(root + "/CARS.LZS");
            corrupt.pop_back();
            expect_error(
                [&] { skyroads::decode_picture_archive(corrupt); },
                "truncated real compressed picture");
        }
        {
            std::vector<uint8_t> corrupt =
                read_file(root + "/CARS.LZS");
            const auto parsed =
                skyroads::decode_picture_archive(corrupt);
            check(
                !parsed.pictures.empty(),
                "CARS corruption fixture has no picture");
            if (!parsed.pictures.empty()) {
                const auto& picture = parsed.pictures[0];
                const std::size_t width_header =
                    picture.packed_offset - 3u;
                corrupt[width_header] = 0;
                expect_error(
                    [&] {
                        skyroads::decode_picture_archive(corrupt);
                    },
                    "zero LZS width in real picture");
            }
        }
        {
            std::vector<uint8_t> corrupt =
                read_file(root + "/CARS.LZS");
            corrupt.push_back(0);
            expect_error(
                [&] { skyroads::decode_picture_archive(corrupt); },
                "trailing non-record byte");
        }

        test_negative_cases();
        if (failures != 0) {
            std::cerr << failures
                      << " picture archive test(s) failed\n";
            return 1;
        }
        std::cout
            << "PASS picture-archive assets=" << names.size()
            << " pictures=" << picture_count
            << " decoded_bytes=" << decoded_bytes
            << " combined=" << hex64(combined.value())
            << " menu_streams=" << menu_streams
            << " menu_pictures=" << menu_pictures
            << " negative_cases=11 detached=yes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "picture_archive_test: " << error.what() << '\n';
        return 1;
    }
}
