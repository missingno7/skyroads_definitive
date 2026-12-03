// PNG reader: every row filter, 4-bit palette with transparency, 16-bit
// grey, refusal of damaged files, and the cover resize. Also map
// backgrounds: a picture becomes an original-style 320x138 world.
//
//   png_test DATA_DIR   (fixtures from tests/data/make_png_fixtures.py)
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#include "hash.hpp"
#include "png.hpp"
#include "world_picture.hpp"

using namespace skyroads;

namespace {

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

std::vector<std::uint8_t> read(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("missing fixture " + p.filename().string());
    return {std::istreambuf_iterator<char>(in), {}};
}

const std::uint8_t* at(const RgbaImage& img, int x, int y) {
    return &img.pixels[(std::size_t(y) * img.width + x) * 4];
}

bool refused(const std::vector<std::uint8_t>& bytes) {
    try {
        (void)decode_png(bytes);
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const std::filesystem::path dir = argc > 1 ? argv[1] : "tests/data";
        const RgbaImage rgba = decode_png(read(dir / "png_rgba_filters.png"));
        check(rgba.width == 4 && rgba.height == 5, "rgba size");
        for (int y = 0; y < 5; ++y) {
            for (int x = 0; x < 4; ++x) {
                const std::uint8_t* p = at(rgba, x, y);
                check(p[0] == ((x * 60 + y * 7) & 255) && p[1] == ((y * 50 + 3) & 255) &&
                          p[2] == ((x * y * 13) & 255) && p[3] == ((255 - x * 10) & 255),
                      "rgba pixel (every row filter)");
            }
        }
        const RgbaImage pal = decode_png(read(dir / "png_palette4.png"));
        check(pal.width == 5 && pal.height == 2, "palette size");
        check(at(pal, 0, 0)[0] == 10 && at(pal, 0, 0)[3] == 255, "palette entry 0");
        check(at(pal, 1, 0)[0] == 200 && at(pal, 1, 0)[3] == 0, "palette transparency");
        check(at(pal, 2, 0)[1] == 255 && at(pal, 4, 1)[0] == 200, "palette entries");
        const RgbaImage grey = decode_png(read(dir / "png_grey16.png"));
        check(grey.width == 2 && at(grey, 0, 0)[0] == 0x12 && at(grey, 1, 0)[2] == 0xFF, "16-bit grey");

        auto bytes = read(dir / "png_rgba_filters.png");
        check(refused({bytes.begin(), bytes.begin() + 20}), "cut short refused");
        bytes[bytes.size() / 2] ^= 0x40;
        check(refused(bytes), "damaged refused");
        check(refused({1, 2, 3, 4, 5, 6, 7, 8, 9}), "not a PNG refused");
        // The picture data's own checksum (the last four bytes of the IDAT
        // chunk, before its CRC) is checked: one bit changed there, with
        // the chunk CRC put right again, is still refused.
        {
            auto sound = read(dir / "png_grey16.png");
            const std::uint8_t idat[4] = {'I', 'D', 'A', 'T'};
            const auto at_idat = std::search(sound.begin(), sound.end(), idat, idat + 4);
            const std::size_t type = std::size_t(at_idat - sound.begin());
            const std::size_t length = (std::size_t(sound[type - 4]) << 24) | (std::size_t(sound[type - 3]) << 16) |
                                       (std::size_t(sound[type - 2]) << 8) | sound[type - 1];
            sound[type + 4 + length - 1] ^= 0x01;
            const std::uint32_t crc = skyroads::crc32(sound.data() + type, 4 + length);
            for (int i = 0; i < 4; ++i) sound[type + 4 + length + std::size_t(i)] = std::uint8_t(crc >> (24 - 8 * i));
            check(refused(sound), "picture data with a wrong checksum refused");
        }
        // A header claiming a picture too large to be one, with next to no
        // data, is refused by its size alone.
        {
            auto header = read(dir / "png_grey16.png");
            const std::uint8_t wide[4] = {0x00, 0x00, 0x20, 0x00};  // 8192
            std::copy(wide, wide + 4, header.begin() + 16);
            std::copy(wide, wide + 4, header.begin() + 20);
            const std::uint32_t crc = skyroads::crc32(header.data() + 12, 17);
            for (int i = 0; i < 4; ++i) header[29 + std::size_t(i)] = std::uint8_t(crc >> (24 - 8 * i));
            std::string why;
            try {
                (void)decode_png(header);
            } catch (const std::exception& error) {
                why = error.what();
            }
            check(why.find("too large") != std::string::npos, ("an 8192x8192 picture is too large: " + why).c_str());
        }
        check(resize_cover(rgba, -3, 5).pixels.empty() && resize_cover(rgba, 4, 0).pixels.empty(),
              "no size, no picture");

        // Cover: a 4x5 picture into 8x4 keeps proportions (crops height).
        const RgbaImage cover = resize_cover(rgba, 8, 4);
        check(cover.width == 8 && cover.height == 4 && cover.pixels.size() == 8 * 4 * 4, "cover size");
        const RgbaImage same = resize_cover(rgba, 4, 5);
        check(same.pixels == rgba.pixels, "same size is unchanged");
        // A picture as a map background: a smooth 640x480 gradient with a
        // transparent corner.
        RgbaImage photo;
        photo.width = 640;
        photo.height = 480;
        photo.pixels.resize(640 * 480 * 4);
        for (int y = 0; y < 480; ++y) {
            for (int x = 0; x < 640; ++x) {
                std::uint8_t* p = &photo.pixels[(std::size_t(y) * 640 + std::size_t(x)) * 4];
                p[0] = std::uint8_t(x * 255 / 639);
                p[1] = std::uint8_t(y * 255 / 479);
                p[2] = std::uint8_t(128 + (x - y) / 8);
                p[3] = (x < 40 && y > 200 && y < 280) ? 0 : 255;  // survives the cover crop
            }
        }
        const PictureArchive world = world_from_image(photo);
        check(world.palette.size() == kWorldPaletteSize && world.ega_colors.size() == kWorldPaletteSize,
              "world palette band");
        check(world.pictures.size() == 1, "one world picture");
        const IndexedPicture& pic = world.pictures.front();
        check(pic.lines == 138 && pic.line_length == 320 && pic.pixels.size() == 320 * 138 &&
                  pic.destination_offset == 0,
              "world geometry");
        bool in_band = true;
        for (const auto v : pic.pixels) in_band = in_band && v >= 1 && v < kWorldPaletteSize;
        check(in_band, "local colours 1..113 (0 is road colour 0)");
        bool six_bit = true;
        for (const auto& c : world.palette) six_bit = six_bit && c.red < 64 && c.green < 64 && c.blue < 64;
        check(six_bit, "VGA 6-bit palette");
        // The reduced picture stays close to the original, on average.
        const RgbaImage square = resize_exact(resize_cover(photo, 320, 166), 320, 138);
        double error = 0;
        for (std::size_t i = 0; i < pic.pixels.size(); ++i) {
            const auto& c = world.palette[pic.pixels[i]];
            const std::uint8_t* want = &square.pixels[i * 4];
            if (want[3] < 255) continue;
            error += std::fabs(c.red * 255.0 / 63 - want[0]) + std::fabs(c.green * 255.0 / 63 - want[1]) +
                     std::fabs(c.blue * 255.0 / 63 - want[2]);
        }
        error /= double(pic.pixels.size()) * 3.0;
        check(error < 8.0, "reduced colours stay close");
        const auto& corner = world.palette[pic.pixels[69 * 320 + 2]];
        check(corner.red < 4 && corner.green < 4 && corner.blue < 4, "transparent becomes black");
        std::cout << "PASS png world_error=" << error << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL png: " << error.what() << '\n';
        return 1;
    }
}
