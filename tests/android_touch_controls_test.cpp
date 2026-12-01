#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "android_touch_controls.hpp"

namespace {
using skyroads::AndroidTouchActionChange;
using skyroads::AndroidTouchControls;
using skyroads::ProductAction;

struct Probe {
    std::array<int, static_cast<std::size_t>(ProductAction::Count)> held{};
    std::array<int, static_cast<std::size_t>(ProductAction::Count)> presses{};
    void apply(const std::vector<AndroidTouchActionChange>& changes) {
        for (const auto& change : changes) {
            const auto i = static_cast<std::size_t>(change.action);
            if (change.down) { ++held[i]; ++presses[i]; }
            else if (held[i] != 0) --held[i];
        }
    }
    int held_action(ProductAction action) const {
        return held[static_cast<std::size_t>(action)];
    }
    int pressed(ProductAction action) const {
        return presses[static_cast<std::size_t>(action)];
    }
};

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

} // namespace

int main() {
    try {
        AndroidTouchControls touch;
        Probe probe;
        probe.apply(touch.down(1, .10f, .50f, 0, true));
        check(probe.held_action(ProductAction::Left) == 1, "left down");
        probe.apply(touch.move(1, .90f, .10f, 10));
        check(probe.held_action(ProductAction::Left) == 1 &&
              probe.held_action(ProductAction::Up) == 0, "left role lock");
        probe.apply(touch.up(1, .90f, .10f, 20));
        check(probe.held_action(ProductAction::Left) == 0, "left release");

        probe.apply(touch.down(2, .90f, .50f, 0, true));
        check(probe.held_action(ProductAction::Right) == 1, "right down");
        probe.apply(touch.up(2, .90f, .50f, 10));
        check(probe.held_action(ProductAction::Right) == 0, "right release");

        probe.apply(touch.down(12, .20f, .50f, 0, true));
        check(probe.held_action(ProductAction::Left) == 0,
              "steering zone ends at fifteen percent");
        probe.apply(touch.move(12, .20f, .40f, 20));
        check(probe.held_action(ProductAction::Up) == 1,
              "outside steering zone remains a gesture area");
        probe.apply(touch.up(12, .20f, .40f, 30));
        check(probe.held_action(ProductAction::Up) == 0,
              "narrow-zone gesture release");

        probe.apply(touch.down(3, .50f, .50f, 0, true));
        probe.apply(touch.move(3, .53f, .52f, 40));
        probe.apply(touch.up(3, .53f, .52f, 120));
        check(probe.pressed(ProductAction::Jump) == 1 &&
              probe.held_action(ProductAction::Up) == 0, "centre tap once");

        probe.apply(touch.down(4, .50f, .50f, 0, true));
        probe.apply(touch.move(4, .51f, .40f, 20));
        check(probe.held_action(ProductAction::Up) == 1, "up activates");
        probe.apply(touch.move(4, .51f, .70f, 30));
        check(probe.held_action(ProductAction::Up) == 1 &&
              probe.held_action(ProductAction::Down) == 0, "up locks");
        probe.apply(touch.up(4, .51f, .70f, 40));
        check(probe.held_action(ProductAction::Up) == 0 &&
              probe.pressed(ProductAction::Jump) == 1, "up releases no jump");

        probe.apply(touch.down(5, .50f, .50f, 0, true));
        probe.apply(touch.move(5, .49f, .61f, 20));
        check(probe.held_action(ProductAction::Down) == 1, "down activates");
        probe.apply(touch.up(5, .49f, .61f, 40));
        check(probe.held_action(ProductAction::Down) == 0, "down release");

        const int jumps_before_long_hold = probe.pressed(ProductAction::Jump);
        probe.apply(touch.down(6, .50f, .50f, 0, true));
        probe.apply(touch.up(6, .50f, .50f, 400));
        check(probe.pressed(ProductAction::Jump) == jumps_before_long_hold,
              "long hold inert");
        const int jumps_before_drag = probe.pressed(ProductAction::Jump);
        probe.apply(touch.down(7, .50f, .50f, 0, true));
        probe.apply(touch.move(7, .62f, .50f, 20));
        probe.apply(touch.up(7, .62f, .50f, 30));
        check(probe.pressed(ProductAction::Jump) == jumps_before_drag &&
              probe.held_action(ProductAction::Left) == 0, "horizontal inert");

        const int jumps_before_steering =
            probe.pressed(ProductAction::Jump);
        probe.apply(touch.down(8, .10f, .50f, 0, true));
        probe.apply(touch.down(9, .50f, .50f, 0, true));
        probe.apply(touch.move(9, .50f, .38f, 20));
        check(probe.held_action(ProductAction::Left) == 1 &&
              probe.held_action(ProductAction::Up) == 0 &&
              probe.pressed(ProductAction::Jump) ==
                  jumps_before_steering + 1,
              "steering makes centre touch an immediate locked jump");
        probe.apply(touch.cancel(9));
        check(probe.held_action(ProductAction::Left) == 1 &&
              probe.held_action(ProductAction::Up) == 0, "cancel one");
        probe.apply(touch.cancel_all());
        check(probe.held_action(ProductAction::Left) == 0, "cancel all");

        const int jumps_before_inverse_order =
            probe.pressed(ProductAction::Jump);
        probe.apply(touch.down(13, .50f, .50f, 0, true));
        probe.apply(touch.down(14, .90f, .50f, 5, true));
        probe.apply(touch.move(13, .50f, .38f, 10));
        check(probe.held_action(ProductAction::Right) == 1 &&
              probe.held_action(ProductAction::Up) == 0 &&
              probe.pressed(ProductAction::Jump) ==
                  jumps_before_inverse_order + 1,
              "centre then steering has the same immediate jump policy");
        probe.apply(touch.cancel_all());

        probe.apply(touch.down(10, .90f, .10f, 0, true));
        check(probe.pressed(ProductAction::Overlay) == 1 &&
              probe.held_action(ProductAction::Right) == 0, "overlay priority");
        probe.apply(touch.up(10, .90f, .10f, 10));
        const int overlays_before_menu = probe.pressed(ProductAction::Overlay);
        probe.apply(touch.down(11, .90f, .10f, 0, false));
        probe.apply(touch.up(11, .90f, .10f, 10));
        check(probe.pressed(ProductAction::Overlay) == overlays_before_menu &&
              probe.pressed(ProductAction::Confirm) == 1,
              "no invisible menu overlay");
        std::cout << "PASS android-touch-controls" << std::endl;
    } catch (const std::exception& error) {
        std::cerr << "FAIL android-touch-controls: " << error.what() << std::endl;
        return 1;
    }
}
