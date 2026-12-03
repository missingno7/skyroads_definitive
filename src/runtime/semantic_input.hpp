// Platform-neutral semantic input aggregation.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>

#include "gameplay_core.hpp"
#include "menu_flow.hpp"

namespace skyroads {

enum class AppAction : uint8_t {
    Up,
    Down,
    Left,
    Right,
    Jump,
    Confirm,
    Back,
    Overlay,
    Menu,     // options for the selected item (launcher); gamepad north button
    Count,
};

enum class InputSource : uint8_t {
    Keyboard,
    Gamepad,
    Touch,
    Replay,
    ReplayMouse,
    Count,
};

class SemanticInput {
public:
    void set(
        InputSource source,
        AppAction action,
        bool down) {
        const std::size_t source_index =
            static_cast<std::size_t>(source);
        const std::size_t action_index =
            static_cast<std::size_t>(action);
        if (source_index >= sources_.size() ||
            action_index >= held_.size()) {
            throw std::out_of_range(
                "semantic input selector is out of range");
        }
        const bool before = held_[action_index];
        sources_[source_index][action_index] = down;
        bool after = false;
        for (const auto& source_state : sources_) {
            after = after || source_state[action_index];
        }
        held_[action_index] = after;
        if (!before && after) {
            pressed_[action_index] = true;
        }
    }

    bool held(AppAction action) const {
        return held_[index(action)];
    }

    // The original menu/intro code treats any pending mapped key as Esc
    // while a palette effect is in progress.  This inspection intentionally
    // does not consume the edge: the caller that owns the next screen still
    // needs to observe the same input.
    bool any_held_or_pressed() const {
        for (std::size_t action = 0;
             action < held_.size(); ++action) {
            if (held_[action] || pressed_[action]) return true;
        }
        return false;
    }

    bool consume_pressed(AppAction action) {
        const std::size_t item = index(action);
        const bool result = pressed_[item];
        pressed_[item] = false;
        return result;
    }

    InputActions gameplay_actions() const {
        InputActions result;
        result.throttle = static_cast<int16_t>(
            (held(AppAction::Up) ? 1 : 0) -
            (held(AppAction::Down) ? 1 : 0));
        result.steer = static_cast<int16_t>(
            (held(AppAction::Right) ? 1 : 0) -
            (held(AppAction::Left) ? 1 : 0));
        result.jump = held(AppAction::Jump);
        return result;
    }

    FlowTickInput consume_flow_input() {
        constexpr std::array<
            std::pair<AppAction, FlowInput>, 7> order{{
            {AppAction::Up, FlowInput::Up},
            {AppAction::Down, FlowInput::Down},
            {AppAction::Left, FlowInput::Left},
            {AppAction::Right, FlowInput::Right},
            {AppAction::Confirm, FlowInput::Confirm},
            {AppAction::Back, FlowInput::Back},
            {AppAction::Jump, FlowInput::Skip},
        }};
        for (const auto& item : order) {
            if (consume_pressed(item.first)) {
                return {item.second, true};
            }
        }
        return {};
    }

    void clear_edges() {
        pressed_.fill(false);
    }

    void release_source(InputSource source) {
        const std::size_t source_index =
            static_cast<std::size_t>(source);
        if (source_index >= sources_.size()) {
            throw std::out_of_range(
                "semantic input source is out of range");
        }
        sources_[source_index].fill(false);
        for (std::size_t action = 0;
             action < held_.size(); ++action) {
            bool down = false;
            for (const auto& source_state : sources_) {
                down = down || source_state[action];
            }
            held_[action] = down;
        }
    }

private:
    static std::size_t index(AppAction action) {
        const std::size_t result =
            static_cast<std::size_t>(action);
        if (result >=
            static_cast<std::size_t>(AppAction::Count)) {
            throw std::out_of_range(
                "semantic action is out of range");
        }
        return result;
    }

    static constexpr std::size_t kActionCount =
        static_cast<std::size_t>(AppAction::Count);
    static constexpr std::size_t kSourceCount =
        static_cast<std::size_t>(InputSource::Count);
    std::array<std::array<bool, kActionCount>, kSourceCount>
        sources_{};
    std::array<bool, kActionCount> held_{};
    std::array<bool, kActionCount> pressed_{};
};

} // namespace skyroads
