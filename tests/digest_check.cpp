// Output-file digest checker used by run_test.cmake.
//
// Replaces the hashlib post-checks of the Forged scripts/test_*.py
// wrappers (whole-file and per-segment SHA-256 of decoded streams).
//
// usage: digest_check SPEC OUTPUT-DIRECTORY
//
// SPEC is line based; '#' starts a comment.
//   file <name>               select OUTPUT-DIRECTORY/<name>
//   size <bytes>              required total size
//   sha256 <hex>              required whole-file SHA-256
//   segment <bytes> <hex>     next consecutive slice and its SHA-256;
//                             a file's segments must cover it exactly
#include "hash.hpp"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void fail(const std::string& message) {
    std::cerr << "FAIL digest-check: " << message << '\n';
    ++failures;
}

bool read_file(const std::string& path, std::vector<std::uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), {});
    return true;
}

struct FileCheck {
    std::string name;
    std::vector<std::uint8_t> bytes;
    bool loaded = false;
    std::size_t cursor = 0;
    bool segmented = false;
};

void finish(FileCheck& file, std::size_t& files) {
    if (!file.loaded) return;
    if (file.segmented && file.cursor != file.bytes.size()) {
        fail(file.name + " segments cover " + std::to_string(file.cursor) +
             " of " + std::to_string(file.bytes.size()) + " bytes");
    }
    ++files;
    file = FileCheck{};
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: digest_check SPEC OUTPUT-DIRECTORY\n";
        return 2;
    }
    std::ifstream spec(argv[1]);
    if (!spec) {
        std::cerr << "cannot open spec " << argv[1] << '\n';
        return 2;
    }
    const std::string root = argv[2];
    FileCheck file;
    std::size_t files = 0;
    std::size_t segments = 0;
    std::string line;
    while (std::getline(spec, line)) {
        const auto hash_at = line.find('#');
        if (hash_at != std::string::npos) line.erase(hash_at);
        std::istringstream fields(line);
        std::string key;
        if (!(fields >> key)) continue;
        if (key == "file") {
            finish(file, files);
            fields >> file.name;
            if (!read_file(root + "/" + file.name, file.bytes)) {
                fail("cannot read output " + file.name);
                return 1;
            }
            file.loaded = true;
        } else if (!file.loaded) {
            fail("spec line before any 'file': " + line);
            return 1;
        } else if (key == "size") {
            std::size_t size = 0;
            fields >> size;
            if (file.bytes.size() != size) {
                fail(file.name + " has " + std::to_string(file.bytes.size()) +
                     " bytes, expected " + std::to_string(size));
            }
        } else if (key == "sha256") {
            std::string expected;
            fields >> expected;
            const std::string actual = skyroads::sha256_hex(file.bytes);
            if (actual != expected) {
                fail(file.name + " SHA-256 " + actual + " != " + expected);
            }
        } else if (key == "segment") {
            std::size_t size = 0;
            std::string expected;
            fields >> size >> expected;
            file.segmented = true;
            if (file.cursor + size > file.bytes.size()) {
                fail(file.name + " segment " + std::to_string(segments) +
                     " overruns the file");
                return 1;
            }
            skyroads::Sha256 hasher;
            hasher.update(file.bytes.data() + file.cursor, size);
            const std::string actual = hasher.finish_hex();
            if (actual != expected) {
                fail(file.name + " segment at " + std::to_string(file.cursor) +
                     " SHA-256 " + actual + " != " + expected);
            }
            file.cursor += size;
            ++segments;
        } else {
            fail("unknown spec key: " + key);
            return 1;
        }
    }
    finish(file, files);
    if (failures != 0) return 1;
    std::cout << "PASS digest-check files=" << files
              << " segments=" << segments << '\n';
    return 0;
}
