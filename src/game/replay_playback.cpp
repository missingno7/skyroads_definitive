#include "replay_playback.hpp"

#include <algorithm>
#include <cmath>

#include "road_stats.hpp"

namespace skyroads {

ReplayPlayback::ReplayPlayback(RunRecord run, DecodedRoadLevel level)
    : run_(std::move(run)), level_(std::move(level)) {}

void ReplayPlayback::set_paused(bool paused) { paused_ = paused; }

void ReplayPlayback::toggle_pause() {
    if (paused_ && at_end()) {
        position_ = 0.0;
        paused_ = false;
        return;
    }
    paused_ = !paused_;
}

void ReplayPlayback::faster() { speed_ = std::min(speed_ + 1, kSpeeds.size() - 1); }
void ReplayPlayback::slower() { speed_ = speed_ > 0 ? speed_ - 1 : 0; }

void ReplayPlayback::advance(double seconds) {
    if (paused_ || seconds <= 0.0) return;
    position_ += seconds * speed() * kGameTicksPerSecond;
    if (position_ >= double(length())) {
        position_ = double(length());
        paused_ = true;
    }
}

void ReplayPlayback::seek(double position) {
    position_ = std::clamp(position, 0.0, double(length()));
}

void ReplayPlayback::step(int ticks) {
    paused_ = true;
    const double whole = ticks < 0 ? std::ceil(position_) : std::floor(position_);
    seek(whole + ticks);
}

std::uint32_t ReplayPlayback::displayed_tick() const {
    return std::min(length(), std::uint32_t(std::ceil(position_)));
}

double ReplayPlayback::alpha() const {
    const double gap = double(displayed_tick()) - position_;
    return std::clamp(1.0 - gap, 0.0, 1.0);
}

void ReplayPlayback::step_once() {
    const RunTick& tick = run_.ticks[stepper_->ticks()];
    stepper_->step(unpack_controls(tick.controls), tick.clock);
    const GameplaySfxTape& sfx = stepper_->last_sfx();
    for (std::size_t i = 0; i < sfx.count; ++i) sfx_.push_back(sfx.events[i]);
}

} // namespace skyroads
