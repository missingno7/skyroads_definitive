#include "asset_provider.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <set>
#include <stdexcept>

#include "hash.hpp"
#include "inflate.hpp"

namespace skyroads {

std::string normalize_asset_name(const std::string& name) {
    if (name.empty() || name == "." || name == ".." ||
        name.find('/') != std::string::npos ||
        name.find('\\') != std::string::npos) {
        throw std::invalid_argument("asset name is not a flat logical name: " + name);
    }
    std::string out = name;
    for (char& c : out) {
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    }
    return out;
}

bool AssetProvider::exists(const std::string& name) const {
    const std::string key = normalize_asset_name(name);
    for (const auto& e : list()) {
        if (e.name == key) return true;
    }
    return false;
}

std::vector<std::uint8_t> AssetProvider::read_required(const std::string& name) const {
    std::vector<std::uint8_t> out;
    if (!read(name, out)) {
        throw std::runtime_error("required asset is unavailable: " + name + " in " + describe());
    }
    return out;
}

namespace {

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    in.seekg(0, std::ios::end);
    const std::streamoff end = in.tellg();
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(end < 0 ? 0 : end));
    if (!bytes.empty()) in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!in) throw std::runtime_error("cannot read " + path.string());
    return bytes;
}

class DirectoryProvider final : public AssetProvider {
public:
    explicit DirectoryProvider(std::filesystem::path dir) : dir_(std::move(dir)) {
        if (!std::filesystem::is_directory(dir_)) {
            throw std::runtime_error("asset directory is unavailable: " + dir_.string());
        }
        for (const auto& entry : std::filesystem::directory_iterator(dir_)) {
            if (!entry.is_regular_file()) continue;
            const std::string raw = entry.path().filename().string();
            std::string key;
            try {
                key = normalize_asset_name(raw);
            } catch (const std::invalid_argument&) {
                continue;
            }
            // First match wins deterministically (sorted by on-disk name).
            auto it = files_.find(key);
            if (it == files_.end() || raw < it->second.filename().string()) {
                files_[key] = entry.path();
            }
        }
    }
    std::vector<AssetEntry> list() const override {
        std::vector<AssetEntry> out;
        for (const auto& [k, p] : files_) {
            out.push_back({k, std::uint64_t(std::filesystem::file_size(p))});
        }
        return out;
    }
    bool exists(const std::string& name) const override {
        return files_.count(normalize_asset_name(name)) != 0;
    }
    bool read(const std::string& name, std::vector<std::uint8_t>& out) const override {
        const auto it = files_.find(normalize_asset_name(name));
        if (it == files_.end()) {
            out.clear();
            return false;
        }
        out = read_file(it->second);
        return true;
    }
    std::string describe() const override { return "dir:" + dir_.string(); }
    std::filesystem::path location() const override { return dir_; }

private:
    std::filesystem::path dir_;
    std::map<std::string, std::filesystem::path> files_;
};

std::uint16_t u16(const std::uint8_t* p) { return std::uint16_t(p[0] | (p[1] << 8)); }
std::uint32_t u32(const std::uint8_t* p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) |
           (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}

struct ZipEntry {
    std::string path;   // as stored, '/' separated
    std::uint16_t method = 0;
    std::uint32_t crc = 0;
    std::uint32_t compressed = 0;
    std::uint32_t uncompressed = 0;
    std::uint32_t local_offset = 0;
};

struct ZipIndex {
    std::vector<std::uint8_t> bytes;
    std::vector<ZipEntry> entries;
};

ZipIndex load_zip(const std::filesystem::path& archive) {
    ZipIndex z;
    z.bytes = read_file(archive);
    const auto& b = z.bytes;
    if (b.size() < 22) throw std::runtime_error("not a ZIP archive: " + archive.string());
    std::size_t eocd = std::string::npos;
    const std::size_t lowest = b.size() > 22 + 65535 ? b.size() - 22 - 65535 : 0;
    for (std::size_t i = b.size() - 22 + 1; i-- > lowest;) {
        if (u32(&b[i]) == 0x06054b50u) {
            eocd = i;
            break;
        }
    }
    if (eocd == std::string::npos) throw std::runtime_error("ZIP end record not found: " + archive.string());
    const std::uint16_t count = u16(&b[eocd + 10]);
    std::size_t p = u32(&b[eocd + 16]);
    for (std::uint16_t i = 0; i < count; ++i) {
        if (p + 46 > b.size() || u32(&b[p]) != 0x02014b50u) {
            throw std::runtime_error("corrupt ZIP central directory: " + archive.string());
        }
        ZipEntry e;
        const std::uint16_t flags = u16(&b[p + 8]);
        e.method = u16(&b[p + 10]);
        e.crc = u32(&b[p + 16]);
        e.compressed = u32(&b[p + 20]);
        e.uncompressed = u32(&b[p + 24]);
        const std::uint16_t name_len = u16(&b[p + 28]);
        const std::uint16_t extra_len = u16(&b[p + 30]);
        const std::uint16_t comment_len = u16(&b[p + 32]);
        e.local_offset = u32(&b[p + 42]);
        if (p + 46 + name_len > b.size()) throw std::runtime_error("corrupt ZIP name");
        e.path.assign(reinterpret_cast<const char*>(&b[p + 46]), name_len);
        std::replace(e.path.begin(), e.path.end(), '\\', '/');
        p += 46u + name_len + extra_len + comment_len;
        if (flags & 1u) continue;  // encrypted entries are ignored
        if (!e.path.empty() && e.path.back() == '/') continue;
        z.entries.push_back(std::move(e));
    }
    return z;
}

std::string upper(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    }
    return s;
}

class ZipProvider final : public AssetProvider {
public:
    ZipProvider(std::filesystem::path archive, std::string prefix)
        : archive_(std::move(archive)), prefix_(std::move(prefix)),
          index_(load_zip(archive_)) {
        const std::string up = upper(prefix_);
        for (std::size_t i = 0; i < index_.entries.size(); ++i) {
            const std::string path = upper(index_.entries[i].path);
            if (path.size() <= up.size() || path.compare(0, up.size(), up) != 0) continue;
            const std::string rest = path.substr(up.size());
            if (rest.find('/') != std::string::npos) continue;
            files_.emplace(rest, i);
        }
    }
    std::vector<AssetEntry> list() const override {
        std::vector<AssetEntry> out;
        for (const auto& [k, i] : files_) out.push_back({k, index_.entries[i].uncompressed});
        return out;
    }
    bool exists(const std::string& name) const override {
        return files_.count(normalize_asset_name(name)) != 0;
    }
    bool read(const std::string& name, std::vector<std::uint8_t>& out) const override {
        const auto it = files_.find(normalize_asset_name(name));
        if (it == files_.end()) {
            out.clear();
            return false;
        }
        const ZipEntry& e = index_.entries[it->second];
        const auto& b = index_.bytes;
        if (std::size_t(e.local_offset) + 30 > b.size() || u32(&b[e.local_offset]) != 0x04034b50u) {
            throw std::runtime_error("corrupt ZIP local header for " + e.path);
        }
        const std::size_t data = std::size_t(e.local_offset) + 30 +
                                 u16(&b[e.local_offset + 26]) + u16(&b[e.local_offset + 28]);
        if (data + e.compressed > b.size()) throw std::runtime_error("truncated ZIP entry " + e.path);
        if (e.method == 0) {
            out.assign(b.begin() + std::ptrdiff_t(data), b.begin() + std::ptrdiff_t(data + e.compressed));
        } else if (e.method == 8) {
            out = inflate_raw(&b[data], e.compressed, e.uncompressed);
        } else {
            throw std::runtime_error("unsupported ZIP compression method for " + e.path);
        }
        if (out.size() != e.uncompressed || crc32(out) != e.crc) {
            throw std::runtime_error("ZIP entry failed CRC check: " + e.path);
        }
        return true;
    }
    std::string describe() const override { return "zip:" + archive_.string() + "!/" + prefix_; }
    std::filesystem::path location() const override { return archive_; }

private:
    std::filesystem::path archive_;
    std::string prefix_;
    ZipIndex index_;
    std::map<std::string, std::size_t> files_;
};

} // namespace

std::unique_ptr<AssetProvider> open_directory_provider(const std::filesystem::path& directory) {
    return std::make_unique<DirectoryProvider>(directory);
}

std::unique_ptr<AssetProvider> open_zip_provider(const std::filesystem::path& archive,
                                                 const std::string& prefix) {
    return std::make_unique<ZipProvider>(archive, prefix);
}

std::vector<std::string> zip_directory_prefixes(const std::filesystem::path& archive) {
    const ZipIndex z = load_zip(archive);
    std::set<std::string> prefixes;
    for (const auto& e : z.entries) {
        const auto slash = e.path.rfind('/');
        prefixes.insert(slash == std::string::npos ? std::string() : e.path.substr(0, slash + 1));
    }
    return {prefixes.begin(), prefixes.end()};
}

OverlayAssetProvider::OverlayAssetProvider(std::shared_ptr<const AssetProvider> base,
                                           std::shared_ptr<const AssetProvider> overlay)
    : base_(std::move(base)), overlay_(std::move(overlay)) {}

std::vector<AssetEntry> OverlayAssetProvider::list() const {
    std::map<std::string, AssetEntry> merged;
    for (const auto& e : base_->list()) merged[e.name] = e;
    for (const auto& e : overlay_->list()) merged[e.name] = e;
    std::vector<AssetEntry> out;
    for (auto& [k, e] : merged) out.push_back(e);
    return out;
}

bool OverlayAssetProvider::read(const std::string& name, std::vector<std::uint8_t>& out) const {
    if (overlay_->read(name, out)) return true;
    return base_->read(name, out);
}

std::string OverlayAssetProvider::describe() const {
    return overlay_->describe() + " over " + base_->describe();
}

std::filesystem::path OverlayAssetProvider::location() const { return overlay_->location(); }

MemoryAssetProvider::MemoryAssetProvider(std::string label) : label_(std::move(label)) {}

void MemoryAssetProvider::put(const std::string& name, std::vector<std::uint8_t> bytes) {
    files_[normalize_asset_name(name)] = std::move(bytes);
}

std::vector<AssetEntry> MemoryAssetProvider::list() const {
    std::vector<AssetEntry> out;
    for (const auto& [k, v] : files_) out.push_back({k, v.size()});
    return out;
}

bool MemoryAssetProvider::read(const std::string& name, std::vector<std::uint8_t>& out) const {
    const auto it = files_.find(normalize_asset_name(name));
    if (it == files_.end()) {
        out.clear();
        return false;
    }
    out = it->second;
    return true;
}

void write_zip_stored(
    const std::filesystem::path& archive,
    const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& files) {
    std::vector<std::uint8_t> out, central;
    auto put16 = [](std::vector<std::uint8_t>& v, unsigned x) {
        v.push_back(std::uint8_t(x));
        v.push_back(std::uint8_t(x >> 8));
    };
    auto put32 = [](std::vector<std::uint8_t>& v, std::uint32_t x) {
        for (int i = 0; i < 4; ++i) v.push_back(std::uint8_t(x >> (8 * i)));
    };
    for (const auto& [name, data] : files) {
        const std::uint32_t offset = std::uint32_t(out.size());
        const std::uint32_t crc = crc32(data);
        // DOS date 1993-01-01 00:00 keeps exports deterministic.
        const unsigned dos_time = 0, dos_date = ((1993 - 1980) << 9) | (1 << 5) | 1;
        put32(out, 0x04034b50u); put16(out, 20); put16(out, 0); put16(out, 0);
        put16(out, dos_time); put16(out, dos_date);
        put32(out, crc); put32(out, std::uint32_t(data.size())); put32(out, std::uint32_t(data.size()));
        put16(out, unsigned(name.size())); put16(out, 0);
        out.insert(out.end(), name.begin(), name.end());
        out.insert(out.end(), data.begin(), data.end());
        put32(central, 0x02014b50u); put16(central, 20); put16(central, 20); put16(central, 0);
        put16(central, 0); put16(central, dos_time); put16(central, dos_date);
        put32(central, crc); put32(central, std::uint32_t(data.size())); put32(central, std::uint32_t(data.size()));
        put16(central, unsigned(name.size())); put16(central, 0); put16(central, 0);
        put16(central, 0); put16(central, 0); put32(central, 0); put32(central, offset);
        central.insert(central.end(), name.begin(), name.end());
    }
    const std::uint32_t cd_offset = std::uint32_t(out.size());
    out.insert(out.end(), central.begin(), central.end());
    put32(out, 0x06054b50u); put16(out, 0); put16(out, 0);
    put16(out, unsigned(files.size())); put16(out, unsigned(files.size()));
    put32(out, std::uint32_t(central.size())); put32(out, cd_offset); put16(out, 0);
    const auto tmp = archive.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) throw std::runtime_error("cannot write " + tmp);
        f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
        if (!f) throw std::runtime_error("cannot write " + tmp);
    }
    std::filesystem::rename(tmp, archive);
}

} // namespace skyroads
