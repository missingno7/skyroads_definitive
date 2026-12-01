// Deterministic command/register model for SkyRoads music.
//
// This is not an OPL synthesizer.  It produces the ordered OPL2 register
// writes made by the target sequencer and exposes timing/event state to an
// audio adapter or test oracle.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "music_archive.hpp"

namespace skyroads {

struct OplRegisterWrite {
    uint8_t address = 0;
    uint8_t value = 0;

    bool operator==(const OplRegisterWrite& other) const {
        return address == other.address && value == other.value;
    }
};

struct MusicTickResult {
    std::vector<OplRegisterWrite> writes;
    std::size_t commands_executed = 0;
    std::size_t command_cursor = 0;
    std::size_t loop_cursor = 0;
    uint8_t delay = 0;
    uint8_t event = 0;
    bool event_changed = false;
};

// Allocation-free tick metadata for real-time consumers.  tick_to() emits
// each register write directly into a caller-provided sink while preserving
// the exact command semantics used by tick().
struct MusicTickState {
    std::size_t commands_executed = 0;
    std::size_t command_cursor = 0;
    std::size_t loop_cursor = 0;
    uint8_t delay = 0;
    uint8_t event = 0;
    bool event_changed = false;
};

class MusicSequencerError : public std::runtime_error {
public:
    explicit MusicSequencerError(const std::string& message)
        : std::runtime_error(message) {}
};

class MusicSequencer {
public:
    explicit MusicSequencer(DecodedMusicSong song)
        : song_(std::move(song)) {
        if (song_.commands.empty()) {
            throw MusicSequencerError(
                "music sequencer requires a command stream");
        }
    }

    // Executes one 180 Hz sequencer tick and invokes sink(address, value)
    // for every OPL write.  No storage is allocated by this path.  The
    // immediate-command budget bounds work even for a malformed zero-time
    // loop; target assets stay far below the default.
    template <typename WriteSink>
    MusicTickState tick_to(
        WriteSink&& sink,
        std::size_t immediate_command_budget = 65536u) {
        MusicTickState result;
        while (true) {
            if (delay_ != 0) {
                --delay_;
                finish_result(result);
                return result;
            }
            if (result.commands_executed >=
                immediate_command_budget) {
                throw MusicSequencerError(
                    "music command stream does not reach a delay");
            }
            if (cursor_ >= song_.commands.size()) {
                throw MusicSequencerError(
                    "music command cursor escaped the stream");
            }

            const MusicCommand& command =
                song_.commands[cursor_++];
            ++result.commands_executed;
            switch (command.opcode) {
            case MusicOpcode::Delay:
                delay_ = command.argument;
                break;
            case MusicOpcode::ChangeProgram:
                change_program(
                    command.channel, command.argument, sink);
                break;
            case MusicOpcode::NoteOn:
                note_on(
                    command.channel, command.argument, sink);
                break;
            case MusicOpcode::NoteOff:
                note_off(command.channel, sink);
                break;
            case MusicOpcode::Volume:
                change_volume(
                    command.channel, command.argument, sink);
                break;
            case MusicOpcode::SongEnd:
                cursor_ = loop_cursor_;
                break;
            case MusicOpcode::LoopBegin:
                loop_cursor_ = cursor_;
                break;
            case MusicOpcode::Event:
                event_ = command.argument;
                result.event_changed = true;
                break;
            }
        }
    }

    MusicTickResult tick(
        std::size_t immediate_command_budget = 65536u) {
        MusicTickResult result;
        const MusicTickState state = tick_to(
            [&result](uint8_t address, uint8_t value) {
                result.writes.push_back({address, value});
            },
            immediate_command_budget);
        result.commands_executed = state.commands_executed;
        result.command_cursor = state.command_cursor;
        result.loop_cursor = state.loop_cursor;
        result.delay = state.delay;
        result.event = state.event;
        result.event_changed = state.event_changed;
        return result;
    }

    void reset() noexcept {
        cursor_ = 0;
        loop_cursor_ = 0;
        delay_ = 0;
        percussion_key_ = 0xE0;
        event_ = 0;
        channel_instruments_.fill(0);
    }

    const DecodedMusicSong& song() const { return song_; }
    std::size_t command_cursor() const { return cursor_; }
    std::size_t loop_cursor() const { return loop_cursor_; }
    uint8_t delay() const { return delay_; }
    uint8_t event() const { return event_; }
    uint8_t percussion_key_mask() const {
        return percussion_key_;
    }
    const std::array<uint8_t, kMusicChannelCount>&
    channel_instruments() const {
        return channel_instruments_;
    }

private:
    static constexpr std::array<uint8_t, 11>
        kBaseRegisters{{
            0x20, 0x40, 0x60, 0x80, 0xE0,
            0x20, 0x40, 0x60, 0x80, 0xE0,
            0xC0,
        }};
    static constexpr std::array<uint8_t, 22>
        kChannelOperators{{
            0x00, 0x01, 0x02, 0x08, 0x09, 0x0A,
            0x10, 0x14, 0x12, 0x15, 0x11,
            0x03, 0x04, 0x05, 0x0B, 0x0C, 0x0D,
            0x13, 0xFF, 0xFF, 0xFF, 0xFF,
        }};
    static constexpr std::array<uint8_t, 11>
        kChannelRegisters{{
            0, 1, 2, 3, 4, 5, 6, 7, 0xFF, 8, 0xFF,
        }};
    static constexpr std::array<uint8_t, 31>
        kVolumeAttenuation{{
            63, 20, 16, 14, 12, 10, 9, 8, 7, 6,
            6, 5, 5, 4, 4, 4, 4, 4, 3, 3,
            3, 3, 2, 2, 2, 1, 1, 1, 1, 0,
            0,
        }};
    static constexpr std::array<uint8_t, 12>
        kLowFrequency{{
            0xAC, 0xB6, 0xC1, 0xCD, 0xD9, 0xE6,
            0xF3, 0x02, 0x11, 0x22, 0x33, 0x45,
        }};
    static constexpr std::array<uint8_t, 12>
        kHighFrequency{{
            0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1,
        }};

    static uint8_t rotate_right(uint8_t value, unsigned count) {
        count &= 7u;
        if (count == 0) return value;
        return static_cast<uint8_t>(
            static_cast<uint8_t>(value >> count) |
            static_cast<uint8_t>(value << (8u - count)));
    }

    template <typename WriteSink>
    static void write(
        WriteSink& output,
        uint8_t address, uint8_t value) {
        output(address, value);
    }

    template <typename WriteSink>
    void note_off(
        uint8_t channel,
        WriteSink& output) {
        if (channel < 6u) {
            write(
                output,
                static_cast<uint8_t>(0xB0u + channel),
                0);
            return;
        }
        const unsigned rotation =
            static_cast<unsigned>(channel - 6u);
        percussion_key_ = static_cast<uint8_t>(
            percussion_key_ &
            rotate_right(0xEFu, rotation));
        write(output, 0xBD, percussion_key_);
    }

    template <typename WriteSink>
    void change_program(
        uint8_t channel, uint8_t instrument_number,
        WriteSink& output) {
        note_off(channel, output);
        channel_instruments_[channel] = instrument_number;
        const auto& instrument =
            song_.instruments[instrument_number].bytes;

        for (std::size_t index = 0; index < 5u; ++index) {
            write(
                output,
                static_cast<uint8_t>(
                    kChannelOperators[channel] +
                    kBaseRegisters[index]),
                instrument[index]);
        }
        for (std::size_t index = 5u; index < 10u; ++index) {
            const unsigned address =
                static_cast<unsigned>(
                    kChannelOperators[channel + 11u]) +
                kBaseRegisters[index];
            if (address <= 0xFFu) {
                write(
                    output,
                    static_cast<uint8_t>(address),
                    instrument[index]);
            }
        }
        if (kChannelRegisters[channel] != 0xFFu) {
            write(
                output,
                static_cast<uint8_t>(
                    kChannelRegisters[channel] +
                    kBaseRegisters[10]),
                instrument[10]);
        }
    }

    template <typename WriteSink>
    void note_on(
        uint8_t channel, uint8_t note,
        WriteSink& output) {
        note_off(channel, output);
        if (channel < 7u) {
            const uint8_t opl_channel =
                kChannelRegisters[channel];
            const uint8_t semitone =
                static_cast<uint8_t>(note % 12u);
            const uint8_t block = static_cast<uint8_t>(
                static_cast<uint8_t>(note / 12u) + 2u);
            write(
                output,
                static_cast<uint8_t>(0xA0u + opl_channel),
                kLowFrequency[semitone]);
            uint8_t high = static_cast<uint8_t>(
                kHighFrequency[semitone] |
                static_cast<uint8_t>(block << 2));
            if (opl_channel < 6u) {
                high = static_cast<uint8_t>(high | 0x20u);
            }
            write(
                output,
                static_cast<uint8_t>(0xB0u + opl_channel),
                high);
            if (channel < 6u) return;
        }

        const unsigned shift =
            static_cast<unsigned>(channel - 6u);
        const uint8_t bit = static_cast<uint8_t>(
            0x10u >> shift);
        percussion_key_ =
            static_cast<uint8_t>(percussion_key_ | bit);
        write(output, 0xBD, percussion_key_);
    }

    template <typename WriteSink>
    void change_operator_volume(
        uint8_t channel_operator,
        const MusicInstrument& instrument,
        std::size_t instrument_offset,
        uint8_t volume,
        WriteSink& output) {
        const uint8_t original =
            instrument.bytes[instrument_offset + 1u];
        unsigned attenuation =
            static_cast<unsigned>(original & 0x3Fu) +
            kVolumeAttenuation[volume];
        if (attenuation > 0x3Fu) attenuation = 0x3Fu;
        const uint8_t value = static_cast<uint8_t>(
            (original & 0xC0u) | attenuation);
        write(
            output,
            static_cast<uint8_t>(channel_operator + 0x40u),
            value);
    }

    template <typename WriteSink>
    void change_volume(
        uint8_t channel, uint8_t volume,
        WriteSink& output) {
        const MusicInstrument& instrument =
            song_.instruments[channel_instruments_[channel]];
        const uint8_t second_operator =
            kChannelOperators[channel + 11u];
        if (second_operator == 0xFFu) {
            change_operator_volume(
                kChannelOperators[channel],
                instrument, 0, volume, output);
            return;
        }

        change_operator_volume(
            second_operator,
            instrument, 5, volume, output);
        if ((instrument.bytes[10] & 1u) != 0) {
            change_operator_volume(
                kChannelOperators[channel],
                instrument, 0, volume, output);
        }
    }

    template <typename TickResult>
    void finish_result(TickResult& result) const {
        result.command_cursor = cursor_;
        result.loop_cursor = loop_cursor_;
        result.delay = delay_;
        result.event = event_;
    }

    DecodedMusicSong song_;
    std::size_t cursor_ = 0;
    std::size_t loop_cursor_ = 0;
    uint8_t delay_ = 0;
    uint8_t percussion_key_ = 0xE0;
    uint8_t event_ = 0;
    std::array<uint8_t, kMusicChannelCount>
        channel_instruments_{};
};

} // namespace skyroads
