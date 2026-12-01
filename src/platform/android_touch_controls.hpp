// Android-only SDL touch gesture policy.  It emits existing semantic actions
// and intentionally owns no gameplay state or Android framework objects.
#pragma once

#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "product_input.hpp"

namespace skyroads {

struct AndroidTouchActionChange {
    ProductAction action = ProductAction::Confirm;
    bool down = false;
};

class AndroidTouchControls {
public:
    // 48 dp on the API-36 emulator is about 7.5% of its usable landscape
    // height.  Keeping this normalized makes it stable across render scales.
    static constexpr float kVerticalActivation = 0.075f;
    static constexpr float kHorizontalCancel = 0.075f;
    static constexpr uint64_t kTapTimeoutMs = 260;
    static constexpr float kSideBoundary = 0.15f;
    static constexpr float kOverlayLeft = 0.85f;
    static constexpr float kOverlayRight = 1.0f;
    static constexpr float kOverlayBottom = 0.24f;

    std::vector<AndroidTouchActionChange> down(
        int64_t pointer, float x, float y, uint64_t now_ms,
        bool gameplay) {
        Contact contact{x, y, now_ms, gameplay ? State::Pending : State::Menu};
        if (gameplay && x >= overlay_left_ && x <= overlay_right_ &&
            y <= overlay_bottom_) {
            contact.state = State::Overlay;
            contacts_[pointer] = contact;
            return pulse(ProductAction::Overlay);
        }
        if (gameplay && x < kSideBoundary) {
            contact.state = State::Left;
            contacts_[pointer] = contact;
            return begin_steering(ProductAction::Left);
        }
        if (gameplay && x > 1.0f - kSideBoundary) {
            contact.state = State::Right;
            contacts_[pointer] = contact;
            return begin_steering(ProductAction::Right);
        }
        if (gameplay && steering_active()) {
            // With a steering finger already held there is no gesture
            // ambiguity: a second finger in the centre means jump. Emit it
            // on touch-down so steering+jump never waits for touch release.
            contact.state = State::Jump;
            contacts_[pointer] = contact;
            return pulse(ProductAction::Jump);
        }
        contacts_[pointer] = contact;
        return {};
    }

    std::vector<AndroidTouchActionChange> move(
        int64_t pointer, float x, float y, uint64_t) {
        const auto found = contacts_.find(pointer);
        if (found == contacts_.end()) return {};
        Contact& contact = found->second;
        if (contact.state != State::Pending) return {};
        const float dx = x - contact.start_x;
        const float dy = y - contact.start_y;
        const float horizontal = std::abs(dx);
        const float vertical = std::abs(dy);
        if (horizontal >= kHorizontalCancel && horizontal >= vertical) {
            // A centre drag is deliberately inert: it cannot migrate into a
            // side role and it must not turn into a jump on release.
            contact.state = State::Cancelled;
            return {};
        }
        if (vertical < kVerticalActivation || vertical < horizontal * 1.5f) {
            return {};
        }
        contact.state = dy < 0.0f ? State::Up : State::Down;
        return hold(
            contact.state == State::Up
                ? ProductAction::Up : ProductAction::Down,
            true);
    }

    std::vector<AndroidTouchActionChange> up(
        int64_t pointer, float x, float y, uint64_t now_ms) {
        const auto found = contacts_.find(pointer);
        if (found == contacts_.end()) return {};
        const Contact contact = found->second;
        contacts_.erase(found);
        switch (contact.state) {
        case State::Left: return hold(ProductAction::Left, false);
        case State::Right: return hold(ProductAction::Right, false);
        case State::Up: return hold(ProductAction::Up, false);
        case State::Down: return hold(ProductAction::Down, false);
        case State::Pending: {
            const float dx = x - contact.start_x;
            const float dy = y - contact.start_y;
            if (now_ms - contact.started_ms <= kTapTimeoutMs &&
                std::abs(dx) < kVerticalActivation &&
                std::abs(dy) < kVerticalActivation) {
                return pulse(ProductAction::Jump);
            }
            return {};
        }
        case State::Menu: {
            const float dx = x - contact.start_x;
            const float dy = y - contact.start_y;
            if (std::max(std::abs(dx), std::abs(dy)) < kVerticalActivation) {
                return pulse(ProductAction::Confirm);
            }
            if (std::abs(dx) >= std::abs(dy)) {
                return pulse(dx < 0.0f ? ProductAction::Left : ProductAction::Right);
            }
            return pulse(dy < 0.0f ? ProductAction::Up : ProductAction::Down);
        }
        case State::Overlay:
        case State::Jump:
        case State::Cancelled:
            return {};
        }
        return {};
    }

    std::vector<AndroidTouchActionChange> cancel(int64_t pointer) {
        const auto found = contacts_.find(pointer);
        if (found == contacts_.end()) return {};
        const State state = found->second.state;
        contacts_.erase(found);
        return release(state);
    }

    std::vector<AndroidTouchActionChange> cancel_all() {
        std::vector<AndroidTouchActionChange> result;
        for (const auto& entry : contacts_) {
            const auto changes = release(entry.second.state);
            result.insert(result.end(), changes.begin(), changes.end());
        }
        contacts_.clear();
        return result;
    }

    void set_overlay_bounds(float left, float right, float bottom) {
        overlay_left_ = left;
        overlay_right_ = right;
        overlay_bottom_ = bottom;
    }

private:
    enum class State {
        Left, Right, Pending, Up, Down, Overlay, Jump, Cancelled, Menu
    };
    struct Contact {
        float start_x;
        float start_y;
        uint64_t started_ms;
        State state;
    };

    static std::vector<AndroidTouchActionChange> hold(
        ProductAction action, bool down) {
        return {{action, down}};
    }
    static std::vector<AndroidTouchActionChange> pulse(ProductAction action) {
        return {{action, true}, {action, false}};
    }

    bool steering_active() const {
        for (const auto& entry : contacts_) {
            if (entry.second.state == State::Left ||
                entry.second.state == State::Right) {
                return true;
            }
        }
        return false;
    }

    std::vector<AndroidTouchActionChange> begin_steering(
        ProductAction action) {
        std::vector<AndroidTouchActionChange> result = hold(action, true);
        // Handle the inverse finger order too: if the centre finger landed
        // just before the steering finger, promote that pending tap to the
        // same immediate, gesture-locked jump.
        for (auto& entry : contacts_) {
            if (entry.second.state != State::Pending) continue;
            entry.second.state = State::Jump;
            const auto jump = pulse(ProductAction::Jump);
            result.insert(result.end(), jump.begin(), jump.end());
        }
        return result;
    }
    static std::vector<AndroidTouchActionChange> release(State state) {
        switch (state) {
        case State::Left: return hold(ProductAction::Left, false);
        case State::Right: return hold(ProductAction::Right, false);
        case State::Up: return hold(ProductAction::Up, false);
        case State::Down: return hold(ProductAction::Down, false);
        default: return {};
        }
    }

    std::unordered_map<int64_t, Contact> contacts_;
    float overlay_left_ = kOverlayLeft;
    float overlay_right_ = kOverlayRight;
    float overlay_bottom_ = kOverlayBottom;
};

} // namespace skyroads
