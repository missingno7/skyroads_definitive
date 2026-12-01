// PNG reader: every row filter, 4-bit palette with transparency, 16-bit
// grey, refusal of damaged files, and the cover resize.
//
//   png_test DATA_DIR   (fixtures from tests/data/make_png_fixtures.py)
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#include "png.hpp"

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

        // Cover: a 4x5 picture into 8x4 keeps proportions (crops height).
        const RgbaImage cover = resize_cover(rgba, 8, 4);
        check(cover.width == 8 && cover.height == 4 && cover.pixels.size() == 8 * 4 * 4, "cover size");
        const RgbaImage same = resize_cover(rgba, 4, 5);
        check(same.pixels == rgba.pixels, "same size is unchanged");
        std::cout << "PASS png\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL png: " << error.what() << '\n';
        return 1;
    }
}
