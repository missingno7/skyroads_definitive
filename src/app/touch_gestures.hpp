// Touch gestures for the pointer-driven screens (launcher, pop-ups, settings,
// replay player, results). Fingers become what those screens already
// understand: a tap is one click (a second tap soon after at the same place a
// double click), a long press is a right click (context menu), and one- or
// two-finger drags scroll the content under the finger, gliding on after a
// flick. Two fingers moving apart or together zoom.
//
// Pure logic: positions in window points, time in milliseconds, distances in
// points scaled by `dp` (points per density-independent pixel). Gameplay and
// the original's own menus keep AndroidTouchControls.
#pragma once

#include <cmath>
#include <cstdint>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace skyroads {

struct TouchGesture {
    // Press/Drag/Lift: pointer mode only (one finger is a held left button).
    // Cancel: a second finger landed during a press, so the press was the
    // start of a two-finger gesture: the screen undoes what it began.
    enum class Kind { Tap, LongPress, Scroll, Zoom, Press, Drag, Lift, Cancel } kind = Kind::Tap;
    float x = 0;    // Tap/LongPress: position; Zoom: centre
    float y = 0;
    float dx = 0;   // Scroll: how far the content moves with the finger (points)
    float dy = 0;
    int taps = 1;   // Tap: 2 for the second tap of a double tap
    float zoom = 1; // Zoom: factor since the previous Zoom
};

class TouchGestures {
public:
    static constexpr float kSlopDp = 10.0f;          // movement still counted as a tap
    static constexpr uint64_t kLongPressMs = 450;
    static constexpr uint64_t kDoubleTapMs = 320;
    static constexpr float kDoubleTapDp = 32.0f;
    static constexpr float kFlingMinDpPerS = 250.0f;
    static constexpr float kFlingTimeConstantS = 0.325f;  // velocity decays as exp(-t/T)
    static constexpr float kFlingStopDpPerS = 20.0f;

    explicit TouchGestures(float dp = 1.0f) : dp_(dp > 0 ? dp : 1.0f) {}
    void set_dp(float dp) { if (dp > 0) dp_ = dp; }
    // Pointer mode (a drawing canvas): one finger presses, drags and lifts
    // like a held left button from the moment it lands; two fingers still
    // scroll and zoom (and cancel the first finger's press).
    void set_pointer_mode(bool on) {
        if (on != pointer_mode_) cancel_all();
        pointer_mode_ = on;
    }
    bool pointer_mode() const { return pointer_mode_; }

    std::vector<TouchGesture> down(int64_t id, float x, float y, uint64_t ms) {
        std::vector<TouchGesture> out;
        // A touch stops a glide; that touch is not a tap or long press on
        // whatever slid under the finger (it can still drag).
        const bool stopping = fling_;
        fling_ = false;
        Finger f{x, y, x, y, ms, ms, 0, 0};
        fingers_[id] = f;
        if (fingers_.size() == 1 && pointer_mode_) {
            state_ = State::Pointer;
            out.push_back(at(TouchGesture::Kind::Press, x, y));
        } else if (fingers_.size() == 1) {
            state_ = State::Pending;
            stopper_ = stopping;
        } else {
            // A second finger: two-finger scroll and zoom, never a tap.
            if (state_ == State::Pointer) {
                const Finger& first = fingers_.begin()->first == id ? std::next(fingers_.begin())->second
                                                                    : fingers_.begin()->second;
                out.push_back(at(TouchGesture::Kind::Cancel, first.x, first.y));
            }
            state_ = State::Multi;
            multi_ = centre_and_spread();
        }
        return out;
    }

    std::vector<TouchGesture> move(int64_t id, float x, float y, uint64_t ms) {
        std::vector<TouchGesture> out;
        const auto it = fingers_.find(id);
        if (it == fingers_.end()) return out;
        Finger& f = it->second;
        const float px = f.x, py = f.y;
        track_velocity(f, x, y, ms);
        f.x = x;
        f.y = y;
        switch (state_) {
        case State::Pointer:
            out.push_back(at(TouchGesture::Kind::Drag, x, y));
            break;
        case State::Pending:
            if (distance(x - f.start_x, y - f.start_y) > kSlopDp * dp_) {
                state_ = State::Drag;
                // Scroll from where the finger left the slop circle on, so the
                // content stays under the finger without a jump.
                out.push_back(scroll(x - px, y - py));
            }
            break;
        case State::Drag:
            out.push_back(scroll(x - px, y - py));
            break;
        case State::Multi: {
            const Spread now = centre_and_spread();
            out.push_back(scroll(now.cx - multi_.cx, now.cy - multi_.cy));
            if (multi_.spread > 4.0f * dp_ && now.spread > 4.0f * dp_) {
                TouchGesture z;
                z.kind = TouchGesture::Kind::Zoom;
                z.x = now.cx;
                z.y = now.cy;
                z.zoom = now.spread / multi_.spread;
                if (std::fabs(z.zoom - 1.0f) > 0.001f) out.push_back(z);
            }
            multi_ = now;
            break;
        }
        case State::LongPressed:
        case State::Idle:
            break;
        }
        return out;
    }

    std::vector<TouchGesture> up(int64_t id, float x, float y, uint64_t ms) {
        std::vector<TouchGesture> out;
        const auto it = fingers_.find(id);
        if (it == fingers_.end()) return out;
        const Finger f = it->second;
        fingers_.erase(it);
        if (state_ == State::Pointer) {
            out.push_back(at(TouchGesture::Kind::Lift, x, y));
            state_ = State::Idle;
            return out;
        }
        if (state_ == State::Multi) {
            if (fingers_.empty()) state_ = State::Idle;
            else multi_ = centre_and_spread();
            return out;
        }
        if (state_ == State::Pending && !stopper_ && ms - f.down_ms < kLongPressMs) {
            TouchGesture t;
            t.kind = TouchGesture::Kind::Tap;
            t.x = f.start_x;
            t.y = f.start_y;
            const bool second = last_tap_ms_ != 0 && ms - last_tap_ms_ <= kDoubleTapMs &&
                                distance(t.x - last_tap_x_, t.y - last_tap_y_) <= kDoubleTapDp * dp_;
            t.taps = second ? 2 : 1;
            last_tap_ms_ = second ? 0 : ms;  // a third tap starts a new pair
            last_tap_x_ = t.x;
            last_tap_y_ = t.y;
            out.push_back(t);
        } else if (state_ == State::Drag) {
            const float speed = distance(f.vx, f.vy);
            if (speed >= kFlingMinDpPerS * dp_) {
                fling_ = true;
                fling_vx_ = f.vx;
                fling_vy_ = f.vy;
                fling_ms_ = ms;
            }
        }
        (void)x;
        (void)y;
        state_ = State::Idle;
        return out;
    }

    std::vector<TouchGesture> cancel(int64_t id) {
        fingers_.erase(id);
        if (fingers_.empty()) state_ = State::Idle;
        return {};
    }

    void cancel_all() {
        fingers_.clear();
        state_ = State::Idle;
        fling_ = false;
    }

    // Time passes: a held finger becomes a long press, a flick glides on.
    std::vector<TouchGesture> tick(uint64_t ms) {
        std::vector<TouchGesture> out;
        if (state_ == State::Pending && !stopper_ && fingers_.size() == 1) {
            const Finger& f = fingers_.begin()->second;
            if (ms - f.down_ms >= kLongPressMs) {
                state_ = State::LongPressed;
                TouchGesture g;
                g.kind = TouchGesture::Kind::LongPress;
                g.x = f.start_x;
                g.y = f.start_y;
                out.push_back(g);
            }
        }
        if (fling_ && ms > fling_ms_) {
            const float dt = float(ms - fling_ms_) / 1000.0f;
            fling_ms_ = ms;
            const float decay = std::exp(-dt / kFlingTimeConstantS);
            // The distance covered while the velocity decays over dt.
            const float k = kFlingTimeConstantS * (1.0f - decay);
            out.push_back(scroll(fling_vx_ * k, fling_vy_ * k));
            fling_vx_ *= decay;
            fling_vy_ *= decay;
            if (distance(fling_vx_, fling_vy_) < kFlingStopDpPerS * dp_) fling_ = false;
        }
        return out;
    }

    bool gliding() const { return fling_; }
    bool active() const { return !fingers_.empty() || fling_; }

private:
    enum class State { Idle, Pending, Drag, LongPressed, Multi, Pointer };
    struct Finger {
        float start_x, start_y, x, y;
        uint64_t down_ms, last_ms;
        float vx, vy;  // points per second, smoothed
    };
    struct Spread {
        float cx = 0, cy = 0, spread = 0;
    };

    static float distance(float dx, float dy) { return std::sqrt(dx * dx + dy * dy); }

    static TouchGesture at(TouchGesture::Kind kind, float x, float y) {
        TouchGesture g;
        g.kind = kind;
        g.x = x;
        g.y = y;
        return g;
    }

    static TouchGesture scroll(float dx, float dy) {
        TouchGesture g;
        g.kind = TouchGesture::Kind::Scroll;
        g.dx = dx;
        g.dy = dy;
        return g;
    }

    static void track_velocity(Finger& f, float x, float y, uint64_t ms) {
        if (ms <= f.last_ms) return;
        const float dt = float(ms - f.last_ms) / 1000.0f;
        const float vx = (x - f.x) / dt, vy = (y - f.y) / dt;
        // Exponential smoothing weighted to recent motion.
        const float a = dt / (dt + 0.03f);
        f.vx += (vx - f.vx) * a;
        f.vy += (vy - f.vy) * a;
        f.last_ms = ms;
    }

    Spread centre_and_spread() const {
        Spread s;
        if (fingers_.empty()) return s;
        for (const auto& e : fingers_) {
            s.cx += e.second.x;
            s.cy += e.second.y;
        }
        s.cx /= float(fingers_.size());
        s.cy /= float(fingers_.size());
        for (const auto& e : fingers_) s.spread += distance(e.second.x - s.cx, e.second.y - s.cy);
        s.spread /= float(fingers_.size());
        return s;
    }

    float dp_ = 1.0f;
    bool pointer_mode_ = false;
    State state_ = State::Idle;
    std::unordered_map<int64_t, Finger> fingers_;
    Spread multi_{};
    uint64_t last_tap_ms_ = 0;
    float last_tap_x_ = 0, last_tap_y_ = 0;
    bool stopper_ = false;
    bool fling_ = false;
    float fling_vx_ = 0, fling_vy_ = 0;
    uint64_t fling_ms_ = 0;
};

} // namespace skyroads
