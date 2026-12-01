#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "trek_archive.hpp"
#include "tunnel_profile.hpp"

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
    if (!input) throw std::runtime_error("cannot open " + path);
    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    if (length < 0) throw std::runtime_error("cannot size " + path);
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(length));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!input) throw std::runtime_error("cannot read " + path);
    return bytes;
}

void write_file(
    const std::string& path, const std::vector<uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary);
    if (!output) throw std::runtime_error("cannot create " + path);
    if (!bytes.empty()) {
        output.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    if (!output) throw std::runtime_error("cannot write " + path);
}

void write_u16(
    std::vector<uint8_t>& bytes, std::size_t offset,
    uint16_t value) {
    bytes.at(offset) = static_cast<uint8_t>(value);
    bytes.at(offset + 1) = static_cast<uint8_t>(value >> 8);
}

void append_u16(std::vector<uint8_t>& bytes, uint16_t value) {
    bytes.push_back(static_cast<uint8_t>(value));
    bytes.push_back(static_cast<uint8_t>(value >> 8));
}

void test_constants_and_profile() {
    using skyroads::TrekElement;
    using skyroads::TrekShapeRole;
    check(
        skyroads::kTrekIndexBytes == 624 &&
            skyroads::kTrekIndexEntryCount == 312 &&
            skyroads::kTrekShapeCount == 1040,
        "TREK dimensions must reproduce target table sizes");
    check(
        skyroads::kTrekIndexedElements[
            static_cast<std::size_t>(TrekShapeRole::Slab)] ==
                TrekElement::PlateRoof &&
            skyroads::kTrekIndexedElements[
                static_cast<std::size_t>(TrekShapeRole::Tunnel)] ==
                TrekElement::TunnelRoof1 &&
            skyroads::kTrekIndexedElements[
                static_cast<std::size_t>(
                    TrekShapeRole::DoubleWall)] ==
                TrekElement::DoubleWallRoof,
        "typed index roles must retain target element ordinals");

    for (std::size_t index = 0;
         index < skyroads::kTunnelProfileSegments; ++index) {
        check(
            skyroads::kTargetTunnelProfile.maximum(index) <
                skyroads::kTargetTunnelProfile.minimum(index),
            "tunnel profile must retain a non-empty vertical band");
    }
    check_throws<std::out_of_range>(
        [] {
            static_cast<void>(
                skyroads::kTargetTunnelProfile.maximum(
                    skyroads::kTunnelProfileSegments));
        },
        "tunnel maximum reader must reject segment 38");
    check_throws<std::out_of_range>(
        [] {
            static_cast<void>(
                skyroads::kTargetTunnelProfile.minimum(
                    skyroads::kTunnelProfileSegments));
        },
        "tunnel minimum reader must reject segment 38");
}

void test_phase_accessors(const skyroads::TrekArchive& archive) {
    check_throws<std::out_of_range>(
        [&] {
            static_cast<void>(
                archive.phase(skyroads::kTrekPhaseCount));
        },
        "phase eight must be out of range");
    const skyroads::TrekPhase& phase = archive.phase(0);
    check_throws<std::out_of_range>(
        [&] {
            static_cast<void>(phase.shape(
                skyroads::kTrekVirtualRows, 0,
                skyroads::TrekElement::PlateRoof));
        },
        "virtual row thirteen must be out of range");
    check_throws<std::out_of_range>(
        [&] {
            static_cast<void>(phase.shape(
                0, skyroads::kTrekHalfColumns,
                skyroads::TrekElement::PlateRoof));
        },
        "half-column four must be out of range");
}

void test_archive_failures(
    const std::vector<uint8_t>& real,
    const skyroads::TrekArchive& parsed) {
    check_throws<skyroads::TrekArchiveError>(
        [] {
            skyroads::TrekArchive::parse(std::vector<uint8_t>{});
        },
        "empty TREK archive must fail");
    check_throws<skyroads::TrekArchiveError>(
        [] {
            skyroads::TrekArchive::parse(
                skyroads::ByteView(nullptr, 1));
        },
        "non-empty null TREK input must fail");

    std::vector<uint8_t> short_header{1, 2, 3, 4, 5, 6};
    check_throws<skyroads::TrekArchiveError>(
        [&] { skyroads::TrekArchive::parse(short_header); },
        "truncated phase header must fail");

    std::vector<uint8_t> invalid_lengths = real;
    const uint16_t compact = static_cast<uint16_t>(
        invalid_lengths[2] |
        (static_cast<uint16_t>(invalid_lengths[3]) << 8));
    write_u16(invalid_lengths, 0, compact);
    check_throws<skyroads::TrekArchiveError>(
        [&] { skyroads::TrekArchive::parse(invalid_lengths); },
        "equal expanded and compact lengths must fail");

    std::vector<uint8_t> invalid_codec = real;
    invalid_codec[4] = 3;
    check_throws<skyroads::TrekArchiveError>(
        [&] { skyroads::TrekArchive::parse(invalid_codec); },
        "non-target TREK codec widths must fail");

    std::vector<uint8_t> truncated = real;
    truncated.pop_back();
    check_throws<skyroads::TrekArchiveError>(
        [&] { skyroads::TrekArchive::parse(truncated); },
        "truncated final phase must fail");

    std::vector<uint8_t> trailing = real;
    trailing.push_back(0);
    check_throws<skyroads::TrekArchiveError>(
        [&] { skyroads::TrekArchive::parse(trailing); },
        "bytes after phase seven must fail");

    bool padding_case = false;
    for (const skyroads::TrekPhase& phase : parsed.phases()) {
        const skyroads::TrekPhaseRecord& record = phase.record();
        const std::size_t unused =
            record.payload_bytes * 8u - record.consumed_bits;
        if (unused == 0) continue;
        std::vector<uint8_t> bad_padding = real;
        bad_padding[
            record.payload_offset + record.payload_bytes - 1] |= 1;
        check_throws<skyroads::TrekArchiveError>(
            [&] { skyroads::TrekArchive::parse(bad_padding); },
            "non-zero phase padding must fail");
        padding_case = true;
        break;
    }
    check(
        padding_case,
        "acceptance asset must exercise sub-byte phase padding");
}

skyroads::TrekPhaseRecord compact_record(
    const skyroads::TrekPhaseRecord& original,
    std::size_t compact_size,
    std::size_t expanded_size) {
    skyroads::TrekPhaseRecord record = original;
    record.compact_bytes =
        static_cast<uint16_t>(compact_size);
    record.expanded_bytes =
        static_cast<uint16_t>(expanded_size);
    record.staging_offset = static_cast<uint16_t>(
        expanded_size - compact_size);
    return record;
}

void test_compact_failures(
    const skyroads::TrekPhase& real_phase) {
    const skyroads::TrekPhaseRecord record = real_phase.record();

    std::vector<uint8_t> wrong_size =
        real_phase.compact_bytes();
    wrong_size.pop_back();
    check_throws<skyroads::TrekArchiveError>(
        [&] { skyroads::decode_trek_phase(wrong_size, record); },
        "compact length mismatch must fail");

    skyroads::TrekPhaseRecord no_expansion = record;
    no_expansion.expanded_bytes = no_expansion.compact_bytes;
    no_expansion.staging_offset = 0;
    check_throws<skyroads::TrekArchiveError>(
        [&] {
            skyroads::decode_trek_phase(
                real_phase.compact_bytes(), no_expansion);
        },
        "non-expanding phase must fail");

    skyroads::TrekPhaseRecord wrong_staging = record;
    ++wrong_staging.staging_offset;
    check_throws<skyroads::TrekArchiveError>(
        [&] {
            skyroads::decode_trek_phase(
                real_phase.compact_bytes(), wrong_staging);
        },
        "wrong loader staging offset must fail");

    std::vector<uint8_t> short_index(
        skyroads::kTrekIndexBytes - 1, 0);
    skyroads::TrekPhaseRecord short_record =
        compact_record(
            record, short_index.size(),
            short_index.size() + 1);
    check_throws<skyroads::TrekArchiveError>(
        [&] {
            skyroads::decode_trek_phase(
                short_index, short_record);
        },
        "truncated compact index must fail");

    std::vector<uint8_t> bad_index =
        real_phase.compact_bytes();
    bad_index[0] ^= 1;
    check_throws<skyroads::TrekArchiveError>(
        [&] {
            skyroads::decode_trek_phase(bad_index, record);
        },
        "index pointer to the middle of a shape must fail");

    std::vector<uint8_t> bad_palette =
        real_phase.compact_bytes();
    bad_palette[skyroads::kTrekIndexBytes] = 74;
    check_throws<skyroads::TrekArchiveError>(
        [&] {
            skyroads::decode_trek_phase(bad_palette, record);
        },
        "palette index above 73 must fail");

    std::vector<uint8_t> bad_span =
        real_phase.compact_bytes();
    const skyroads::TrekShape* span_shape = nullptr;
    for (const skyroads::TrekShape& shape :
         real_phase.shapes()) {
        if (!shape.spans.empty()) {
            span_shape = &shape;
            break;
        }
    }
    check(span_shape != nullptr, "phase must contain a non-empty shape");
    if (span_shape != nullptr) {
        bad_span[span_shape->compact_offset + 1] = 0xFF;
        bad_span[span_shape->compact_offset + 2] = 0xFF;
        check_throws<skyroads::TrekArchiveError>(
            [&] {
                skyroads::decode_trek_phase(bad_span, record);
            },
            "shape outside the target buffer must fail");
    }

    std::vector<uint8_t> missing_terminator =
        real_phase.compact_bytes();
    missing_terminator.pop_back();
    skyroads::TrekPhaseRecord truncated_record =
        compact_record(
            record, missing_terminator.size(),
            record.expanded_bytes - 1);
    check_throws<skyroads::TrekArchiveError>(
        [&] {
            skyroads::decode_trek_phase(
                missing_terminator, truncated_record);
        },
        "truncated final shape must fail");

    std::vector<uint8_t> extra =
        real_phase.compact_bytes();
    extra.push_back(0);
    skyroads::TrekPhaseRecord extra_record =
        compact_record(
            record, extra.size(),
            record.expanded_bytes + 1);
    check_throws<skyroads::TrekArchiveError>(
        [&] {
            skyroads::decode_trek_phase(extra, extra_record);
        },
        "trailing compact shape data must fail");

    skyroads::TrekPhaseRecord wrong_expanded = record;
    ++wrong_expanded.expanded_bytes;
    ++wrong_expanded.staging_offset;
    check_throws<skyroads::TrekArchiveError>(
        [&] {
            skyroads::decode_trek_phase(
                real_phase.compact_bytes(), wrong_expanded);
        },
        "wrong initvid expansion length must fail");
}

void verify_real_phase(
    const skyroads::TrekPhase& phase, std::size_t phase_index) {
    const skyroads::TrekPhaseRecord& record = phase.record();
    check(
        record.widths.match_length_bits == 4 &&
            record.widths.near_distance_bits == 10 &&
            record.widths.far_distance_bits == 13,
        "phase " + std::to_string(phase_index) +
            " must use target codec widths");
    check(
        record.staging_offset ==
            record.expanded_bytes - record.compact_bytes,
        "phase " + std::to_string(phase_index) +
            " must retain loader staging delta");
    check(
        phase.compact_bytes().size() == record.compact_bytes &&
            phase.expanded_bytes().size() == record.expanded_bytes,
        "phase " + std::to_string(phase_index) +
            " byte representations must match record lengths");
    check(
        phase.shapes().size() == skyroads::kTrekShapeCount,
        "phase " + std::to_string(phase_index) +
            " must expose all 1,040 shapes");

    for (std::size_t row = 0;
         row < skyroads::kTrekVirtualRows; ++row) {
        for (std::size_t column = 0;
             column < skyroads::kTrekHalfColumns; ++column) {
            for (std::size_t role = 0;
                 role < skyroads::kTrekIndexedRoleCount; ++role) {
                const auto typed_role =
                    static_cast<skyroads::TrekShapeRole>(role);
                const skyroads::TrekShape& shape =
                    phase.indexed_shape(row, column, typed_role);
                check(
                    phase.index_offset(row, column, typed_role) ==
                        shape.expanded_offset &&
                        shape.element ==
                            skyroads::kTrekIndexedElements[role],
                    "phase " + std::to_string(phase_index) +
                        " typed index must resolve exactly");
            }
        }
    }

    for (const skyroads::TrekShape& shape : phase.shapes()) {
        const std::vector<uint8_t>& expanded =
            phase.expanded_bytes();
        std::size_t cursor =
            static_cast<std::size_t>(shape.expanded_offset) + 3;
        for (const skyroads::TrekSpan& span : shape.spans) {
            check(
                expanded.at(cursor) == span.outer_offset &&
                    expanded.at(cursor + 1) == span.length &&
                    expanded.at(cursor + 2) == 0,
                "phase " + std::to_string(phase_index) +
                    " expanded span must include target zero filler");
            cursor += 3;
        }
        check(
            expanded.at(cursor) == skyroads::kTrekSpanTerminator,
            "phase " + std::to_string(phase_index) +
                " expanded shape must end in FF");
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 5) {
        std::cerr
            << "usage: trek_archive_test TREKDAT.LZS "
               "[compact.bin expanded.bin tunnel-profile.bin]\n";
        return 2;
    }

    try {
        test_constants_and_profile();
        const std::vector<uint8_t> bytes = read_file(argv[1]);
        check(
            bytes.size() == 98148,
            "acceptance TREKDAT.LZS must be exactly 98,148 bytes");
        const skyroads::TrekArchive archive =
            skyroads::TrekArchive::parse(bytes);

        // Prove ownership rather than a borrowed view.
        std::vector<uint8_t> disposable = bytes;
        const skyroads::TrekArchive owned =
            skyroads::TrekArchive::parse(
                skyroads::ByteView(disposable));
        disposable.assign(disposable.size(), 0xFF);
        check(
            owned.phase(0).expanded_bytes() ==
                archive.phase(0).expanded_bytes(),
            "archive must own its packed input and decoded phases");

        test_phase_accessors(archive);
        test_archive_failures(bytes, archive);
        test_compact_failures(archive.phase(0));

        std::vector<uint8_t> compact;
        std::vector<uint8_t> expanded;
        std::size_t non_empty_shapes = 0;
        std::size_t span_count = 0;
        std::size_t maximum_spans = 0;
        for (std::size_t index = 0;
             index < skyroads::kTrekPhaseCount; ++index) {
            const skyroads::TrekPhase& phase = archive.phase(index);
            verify_real_phase(phase, index);
            for (const skyroads::TrekShape& shape :
                 phase.shapes()) {
                if (!shape.spans.empty()) ++non_empty_shapes;
                span_count += shape.spans.size();
                if (shape.spans.size() > maximum_spans) {
                    maximum_spans = shape.spans.size();
                }
            }
            compact.insert(
                compact.end(),
                phase.compact_bytes().begin(),
                phase.compact_bytes().end());
            expanded.insert(
                expanded.end(),
                phase.expanded_bytes().begin(),
                phase.expanded_bytes().end());
        }

        std::vector<uint8_t> profile;
        for (uint16_t value :
             skyroads::kTargetTunnelProfile.maximum_height) {
            append_u16(profile, value);
        }
        for (uint16_t value :
             skyroads::kTargetTunnelProfile.minimum_height) {
            append_u16(profile, value);
        }

        if (argc == 5) {
            write_file(argv[2], compact);
            write_file(argv[3], expanded);
            write_file(argv[4], profile);
        }

        std::cout << "TREK phase lengths:";
        for (const skyroads::TrekPhase& phase : archive.phases()) {
            std::cout << ' ' << phase.record().compact_bytes
                      << '/' << phase.record().expanded_bytes;
        }
        std::cout << "\nTREK packed payloads:";
        for (const skyroads::TrekPhase& phase : archive.phases()) {
            std::cout << ' ' << phase.record().payload_bytes
                      << '@' << phase.record().payload_offset;
        }
        std::cout
            << "\nTREK geometry: non_empty_shapes="
            << non_empty_shapes << " spans=" << span_count
            << " maximum_spans=" << maximum_spans << '\n';
    } catch (const std::exception& error) {
        std::cerr << "FAIL: unexpected exception: "
                  << error.what() << '\n';
        return 1;
    }

    if (failures != 0) {
        std::cerr << failures
                  << " TREK archive test(s) failed\n";
        return 1;
    }
    std::cout
        << "PASS trek-archive phases=8 shapes=8320 "
           "index_entries=2496 malformed_cases=18 "
           "bounds_cases=5 detached=yes\n";
    return 0;
}
