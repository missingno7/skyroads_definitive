// DEMO.REC -> gameplay InputActions seam.
#pragma once

#include <cstdint>
#include <utility>

#include "demo_recording.hpp"
#include "gameplay_core.hpp"

namespace skyroads {

inline InputActions demo_input_actions(
    const DecodedDemoControl& control) {
    return {
        control.throttle(),
        control.steer(),
        control.jump(),
    };
}

class DemoController {
public:
    explicit DemoController(DemoRecording recording)
        : recording_(std::move(recording)) {}

    InputActions sample(uint32_t forward_position) const {
        return demo_input_actions(
            recording_.record_for_progress(forward_position));
    }

    const DemoRecording& recording() const { return recording_; }

private:
    DemoRecording recording_;
};

} // namespace skyroads
