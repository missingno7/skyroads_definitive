// Narrow immutable asset-I/O boundary shared by desktop filesystems and
// packaged SDL platforms (including Android's asset manager).
#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace skyroads {

class ProductAssetReader {
public:
    virtual ~ProductAssetReader() = default;

    virtual std::vector<uint8_t> read_required(
        const std::string& logical_name) = 0;

    virtual bool read_optional(
        const std::string& logical_name,
        std::vector<uint8_t>& output) {
        try {
            output = read_required(logical_name);
            return true;
        } catch (const std::runtime_error&) {
            output.clear();
            return false;
        }
    }
};

class FilesystemProductAssetReader final
    : public ProductAssetReader {
public:
    explicit FilesystemProductAssetReader(
        std::filesystem::path directory)
        : directory_(std::move(directory)) {
        if (!std::filesystem::is_directory(directory_)) {
            throw std::runtime_error(
                "product asset directory is unavailable: " +
                directory_.string());
        }
    }

    std::vector<uint8_t> read_required(
        const std::string& logical_name) override {
        validate_name(logical_name);
        const std::filesystem::path path =
            directory_ / logical_name;
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            throw std::runtime_error(
                "required product asset is unavailable: " +
                path.string());
        }
        input.seekg(0, std::ios::end);
        const std::streamoff end = input.tellg();
        if (end < 0) {
            throw std::runtime_error(
                "cannot determine product asset size: " +
                path.string());
        }
        input.seekg(0, std::ios::beg);
        std::vector<uint8_t> bytes(
            static_cast<std::size_t>(end));
        if (!bytes.empty()) {
            input.read(
                reinterpret_cast<char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
        }
        if (!input) {
            throw std::runtime_error(
                "cannot read complete product asset: " +
                path.string());
        }
        return bytes;
    }

    bool read_optional(
        const std::string& logical_name,
        std::vector<uint8_t>& output) override {
        validate_name(logical_name);
        const std::filesystem::path path =
            directory_ / logical_name;
        if (!std::filesystem::is_regular_file(path)) {
            output.clear();
            return false;
        }
        output = read_required(logical_name);
        return true;
    }

    const std::filesystem::path& directory() const {
        return directory_;
    }

private:
    static void validate_name(const std::string& logical_name) {
        if (logical_name.empty() ||
            logical_name.find('/') != std::string::npos ||
            logical_name.find('\\') != std::string::npos ||
            logical_name == "." ||
            logical_name == "..") {
            throw std::invalid_argument(
                "product asset name is not a flat logical name");
        }
    }

    std::filesystem::path directory_;
};

} // namespace skyroads
