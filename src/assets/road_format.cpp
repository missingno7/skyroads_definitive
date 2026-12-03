#include "road_format.hpp"

#include <stdexcept>

namespace skyroads {

bool RoadDocument::operator==(const RoadDocument& o) const {
    if (present != o.present) return false;
    if (!present) return true;
    if (!(config == o.config) || rows != o.rows) return false;
    for (std::size_t i = 0; i < palette.size(); ++i) {
        if (palette[i].red != o.palette[i].red || palette[i].green != o.palette[i].green ||
            palette[i].blue != o.palette[i].blue) {
            return false;
        }
    }
    return true;
}

namespace {
constexpr std::size_t kHeader = kRoadsLevelConfigBytes + kRoadsPaletteBytes;

std::uint16_t rd16(const std::vector<std::uint8_t>& b, std::size_t o) {
    return std::uint16_t(b[o] | (b[o + 1] << 8));
}
void wr16(std::vector<std::uint8_t>& b, std::uint16_t v) {
    b.push_back(std::uint8_t(v));
    b.push_back(std::uint8_t(v >> 8));
}

void write_header(std::vector<std::uint8_t>& out, const RoadDocument& road) {
    wr16(out, road.config.gravity);
    wr16(out, road.config.fuel_distance);
    wr16(out, road.config.oxygen_time);
    for (const auto& c : road.palette) {
        out.push_back(c.red);
        out.push_back(c.green);
        out.push_back(c.blue);
    }
}

std::vector<std::uint8_t> cell_bytes(const RoadDocument& road) {
    std::vector<std::uint8_t> out;
    out.reserve(road.rows.size() * kRoadRowBytes);
    for (const auto& row : road.rows) {
        for (const auto cell : row) wr16(out, cell);
    }
    return out;
}

struct BitWriter {
    std::vector<std::uint8_t> out;
    int used = 0;  // bits used in last byte
    void put(std::uint32_t value, unsigned count) {
        for (unsigned i = count; i-- > 0;) {
            if (used == 0) out.push_back(0);
            if ((value >> i) & 1u) out.back() |= std::uint8_t(0x80u >> used);
            used = (used + 1) & 7;
        }
    }
};
} // namespace

RoadDocument parse_ro(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < kHeader) throw std::runtime_error(".RO file is shorter than its header");
    RoadDocument road;
    road.config = {rd16(bytes, 0), rd16(bytes, 2), rd16(bytes, 4)};
    std::size_t p = kRoadsLevelConfigBytes;
    for (auto& c : road.palette) {
        c = {bytes[p], bytes[p + 1], bytes[p + 2]};
        p += 3;
    }
    const std::size_t body = bytes.size() - kHeader;
    if (body % kRoadRowBytes != 0) {
        throw std::runtime_error(".RO road data is not a whole number of rows");
    }
    road.rows.resize(body / kRoadRowBytes);
    for (auto& row : road.rows) {
        for (auto& cell : row) {
            cell = rd16(bytes, p);
            p += 2;
        }
    }
    return road;
}

std::vector<std::uint8_t> write_ro(const RoadDocument& road) {
    std::vector<std::uint8_t> out;
    write_header(out, road);
    const auto cells = cell_bytes(road);
    out.insert(out.end(), cells.begin(), cells.end());
    return out;
}

RoadDocument road_from_decoded(const DecodedRoadLevel& level) {
    RoadDocument r;
    r.config = level.config;
    r.palette = level.palette;
    r.rows = level.rows;
    return r;
}

void normalize_road_cells(RoadDocument& road) {
    for (auto& row : road.rows) {
        for (auto& cell : row) {
            if ((cell & 0xF00u) == 0x100u) cell &= 0xF0Fu;
            if ((cell & 0xF00u) >= 0x600u) cell &= 0xFFu;
        }
    }
}

std::vector<RoadIssue> validate_road(const RoadDocument& road) {
    std::vector<RoadIssue> issues;
    using S = RoadIssue::Severity;
    // The messages are shown to the player (the editor's status line, a
    // pack's export): plain words, about a map.
    if (road.rows.empty()) issues.push_back({S::Error, "The map is empty", 0, 0});
    if (road.rows.size() * kRoadRowBytes > 0xFFFFu) {
        issues.push_back({S::Error, "The map is too long", 0, 0});  // its cells need more than 16 bits of length
    }
    if (road.rows.size() > kOriginalMaxRoadRows) {
        // The original DOS road converter cannot pack it.
        issues.push_back({S::Warning, "Over " + std::to_string(kOriginalMaxRoadRows) +
                                          " rows - too long for the original game", 0, 0});
    }
    for (std::size_t i = 0; i < road.palette.size(); ++i) {
        const auto& c = road.palette[i];
        if (c.red > 63 || c.green > 63 || c.blue > 63) {
            issues.push_back({S::Error, "Colour " + std::to_string(i) + " is out of range", 0, 0});  // VGA: 0..63
        }
    }
    for (std::size_t r = 0; r < road.rows.size(); ++r) {
        for (std::size_t l = 0; l < kRoadLanes; ++l) {
            const std::uint16_t cell = road.rows[r][l];
            if ((cell & 0xF800u) != 0 || (cell & 0x0F00u) > 0x0500u) {
                issues.push_back({S::Error, "A cell is not valid", r, l});
            }
        }
    }
    return issues;
}

std::vector<std::uint8_t> encode_lzs(const std::vector<std::uint8_t>& in, LzsWidths w) {
    const std::size_t near_max = (std::size_t{1} << w.near_distance_bits) + 1;
    const std::size_t far_base = (std::size_t{1} << w.near_distance_bits) + 2;
    const std::size_t far_max = far_base + (std::size_t{1} << w.far_distance_bits) - 1;
    const std::size_t len_max = (std::size_t{1} << w.match_length_bits) + 1;
    const unsigned near_cost = 1u + w.near_distance_bits + w.match_length_bits;
    const unsigned far_cost = 2u + w.far_distance_bits + w.match_length_bits;

    BitWriter bw;
    std::size_t pos = 0;
    while (pos < in.size()) {
        std::size_t best_len = 0, best_dist = 0;
        const std::size_t max_len = std::min(len_max, in.size() - pos);
        const std::size_t max_dist = std::min(far_max, pos);
        for (std::size_t dist = 2; dist <= max_dist && best_len < max_len; ++dist) {
            std::size_t len = 0;
            while (len < max_len && in[pos + len] == in[pos + len - dist]) ++len;
            const bool is_near = dist <= near_max;
            // Prefer near encodings on ties: they are shorter.
            if (len > best_len || (len == best_len && len >= 2 && is_near && best_dist > near_max)) {
                best_len = len;
                best_dist = dist;
            }
        }
        if (best_len >= 2) {
            const unsigned cost = best_dist <= near_max ? near_cost : far_cost;
            if (cost < 9u * best_len + best_len) {
                if (best_dist <= near_max) {
                    bw.put(0, 1);
                    bw.put(std::uint32_t(best_dist - 2), w.near_distance_bits);
                } else {
                    bw.put(0b10, 2);
                    bw.put(std::uint32_t(best_dist - far_base), w.far_distance_bits);
                }
                bw.put(std::uint32_t(best_len - 2), w.match_length_bits);
                pos += best_len;
                continue;
            }
        }
        bw.put(0b11, 2);
        bw.put(in[pos], 8);
        ++pos;
    }
    return bw.out;
}

// ROADS.LZS holds 64 KiB at most. Shown to the player when a pack's maps
// do not fit one (Export for the original game).
constexpr const char* kArchiveTooBig = "Too big together for the original game";

std::vector<std::uint8_t> build_roads_archive(const std::vector<RoadDocument>& roads) {
    if (roads.empty()) throw std::runtime_error("archive needs at least one road");
    std::vector<std::vector<std::uint8_t>> records;
    std::vector<std::uint16_t> decoded;
    if (!roads.front().present) throw std::runtime_error("the attract road must be present");
    for (const auto& road : roads) {
        if (!road.present) {
            records.emplace_back();
            decoded.push_back(0);
            continue;
        }
        for (const auto& issue : validate_road(road)) {
            if (issue.severity == RoadIssue::Severity::Error) {
                throw std::runtime_error("cannot pack road: " + issue.message);
            }
        }
        std::vector<std::uint8_t> rec;
        write_header(rec, road);
        rec.push_back(kRoadPackWidths.match_length_bits);
        rec.push_back(kRoadPackWidths.near_distance_bits);
        rec.push_back(kRoadPackWidths.far_distance_bits);
        const auto cells = cell_bytes(road);
        const auto packed = encode_lzs(cells, kRoadPackWidths);
        rec.insert(rec.end(), packed.begin(), packed.end());
        records.push_back(std::move(rec));
        decoded.push_back(std::uint16_t(cells.size()));
    }
    std::vector<std::uint8_t> out;
    std::size_t offset = roads.size() * kRoadsDirectoryEntryBytes;
    for (std::size_t i = 0; i < records.size(); ++i) {
        if (offset > 0xFFFFu) throw std::runtime_error(kArchiveTooBig);
        if (!roads[i].present) {
            wr16(out, 0);
            wr16(out, 0);
            continue;
        }
        wr16(out, std::uint16_t(offset));
        wr16(out, decoded[i]);
        offset += records[i].size();
    }
    if (offset > 0xFFFFu) throw std::runtime_error(kArchiveTooBig);
    for (const auto& r : records) out.insert(out.end(), r.begin(), r.end());
    return out;
}

std::vector<RoadDocument> decode_roads_archive(const std::vector<std::uint8_t>& bytes) {
    const RoadsArchive archive = RoadsArchive::parse(bytes);
    std::vector<RoadDocument> roads;
    for (std::size_t i = 0; i < archive.level_count(); ++i) {
        if (!archive.present(i)) {
            RoadDocument absent;
            absent.present = false;
            roads.push_back(std::move(absent));
            continue;
        }
        roads.push_back(road_from_decoded(archive.decode(i)));
    }
    return roads;
}

std::vector<std::uint8_t> build_roads_archive_from(const std::vector<std::uint8_t>& base_archive,
                                                   const std::vector<RoadDocument>& playable) {
    std::vector<RoadDocument> roads = decode_roads_archive(base_archive);
    if (playable.size() + 1 > roads.size()) roads.resize(playable.size() + 1);
    for (std::size_t i = 0; i < playable.size(); ++i) roads[i + 1] = playable[i];
    return build_roads_archive(roads);
}

} // namespace skyroads
