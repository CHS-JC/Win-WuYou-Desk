// Three- and four-finger swipes on a precision touchpad, read from its fingers as they move (TouchpadInput feeds
// it): which way they went, how far and how fast, every frame, so that what they do on the screen follows them.
// Pure: no Windows calls, unit-tested.
//
// The fingers are followed by their own steps, not by where their middle is: a finger that lands late or lifts
// early moves no one. A swipe is decided once they have gone kLockMm one way (sideways or up and down: the axis
// it keeps), and ends as they lift (one left, or fewer than it began with for a moment).
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace atrium {

// One finger on the pad: the pad's id for it and where it is, mm from the pad's top left (y down).
struct PadContact {
    int id = 0;
    float x = 0, y = 0;
};

enum class PadAxis { None, Horizontal, Vertical };

struct PadGesture {
    enum class Kind { None, Begin, Move, End } kind = Kind::None;
    int fingers = 0; // 3 or 4
    PadAxis axis = PadAxis::None;
    float dx = 0, dy = 0;          // how far they went since they came down, mm (y down)
    float vx = 0, vy = 0;          // how fast they go now, mm/s
    float padW = 100, padH = 65;   // the pad, mm
};

// How a gesture lands: the way it was going, or back. `progress` how far (1: all the way), `velocity` how fast
// toward 1 (per second). Where it would come to rest if let go on its own (macOS's projection), past half.
inline bool PadCommits(float progress, float velocity)
{
    constexpr float kFling = 1.6f, kProject = 0.16f; // a flick: this fast decides alone
    if (velocity >= kFling)
        return true;
    if (velocity <= -kFling)
        return false;
    return progress + velocity * kProject >= 0.5f;
}

// Past the end (nothing further that way): the swipe goes on, but less and less, never beyond `reach`.
inline float PadRubber(float over, float reach)
{
    const float a = std::fabs(over);
    const float r = reach * (1 - 1 / (a / reach + 1));
    return over < 0 ? -r : r;
}

class PadRecognizer {
public:
    static constexpr float kLockMm = 5;         // how far before a swipe is decided
    static constexpr double kLostMs = 60;       // fewer fingers this long: lifted
    static constexpr double kQuietMs = 160;     // no frame this long while swiping: lifted (Idle)
    static constexpr double kVelocityMs = 40;   // the speed is that of about the last 40 ms

    void SetPad(float widthMm, float heightMm)
    {
        padW_ = widthMm;
        padH_ = heightMm;
    }

    // A frame: every finger on the pad now (lifted ones absent), at `ms`. What it began, moved or ended.
    PadGesture Frame(const std::vector<PadContact>& contacts, double ms)
    {
        const int n = int(contacts.size());
        // Their steps since the last frame: the fingers on the pad then and now.
        float mx = 0, my = 0;
        int matched = 0;
        for (const PadContact& c : contacts)
            for (const PadContact& p : last_)
                if (p.id == c.id) {
                    mx += c.x - p.x;
                    my += c.y - p.y;
                    ++matched;
                    break;
                }
        if (matched > 0) {
            mx /= float(matched);
            my /= float(matched);
        }
        const double dt = lastMs_ > 0 ? std::clamp(ms - lastMs_, 1.0, 100.0) : 8.0;
        last_ = contacts;
        lastMs_ = ms;

        switch (state_) {
        case State::Idle:
            if (n >= 3 && n <= 4)
                Arm(n);
            return {};
        case State::Done:
            if (n == 0)
                state_ = State::Idle;
            return {};
        case State::Waiting:
            if (n < 3 || n > 4) {
                state_ = n == 0 ? State::Idle : State::Done;
                return {};
            }
            if (n != fingers_) { // they came down one by one: counted from all of them
                Arm(n);
                return {};
            }
            dx_ += mx;
            dy_ += my;
            Speed(mx, my, dt);
            if (std::hypot(dx_, dy_) < kLockMm)
                return {};
            state_ = State::Tracking;
            axis_ = std::fabs(dx_) >= std::fabs(dy_) ? PadAxis::Horizontal : PadAxis::Vertical;
            lostAt_ = -1;
            return Make(PadGesture::Kind::Begin);
        case State::Tracking:
            dx_ += mx;
            dy_ += my;
            if (n <= 1)
                return Finish(n);
            if (n < fingers_) {
                if (lostAt_ < 0)
                    lostAt_ = ms;
                if (ms - lostAt_ >= kLostMs)
                    return Finish(n);
            } else {
                lostAt_ = -1;
                Speed(mx, my, dt); // lifting fingers drag the rest a little: not counted
            }
            return Make(PadGesture::Kind::Move);
        }
        return {};
    }

    // Called now and then with no frame: the pad stopped reporting (all lifted, its last report missed).
    PadGesture Idle(double ms)
    {
        if (state_ == State::Tracking && lastMs_ > 0 && ms - lastMs_ >= kQuietMs) {
            last_.clear();
            return Finish(0);
        }
        if (state_ == State::Waiting && lastMs_ > 0 && ms - lastMs_ >= kQuietMs) {
            last_.clear();
            state_ = State::Idle;
        }
        return {};
    }

    bool Tracking() const { return state_ == State::Tracking; }

private:
    enum class State { Idle, Waiting, Tracking, Done };

    void Arm(int n)
    {
        state_ = State::Waiting;
        fingers_ = n;
        dx_ = dy_ = vx_ = vy_ = 0;
        axis_ = PadAxis::None;
    }

    void Speed(float mx, float my, double dt)
    {
        const float k = float(1 - std::exp(-dt / kVelocityMs));
        vx_ += (mx / float(dt / 1000) - vx_) * k;
        vy_ += (my / float(dt / 1000) - vy_) * k;
    }

    PadGesture Finish(int n)
    {
        PadGesture g = Make(PadGesture::Kind::End);
        state_ = n == 0 ? State::Idle : State::Done;
        return g;
    }

    PadGesture Make(PadGesture::Kind kind) const
    {
        PadGesture g;
        g.kind = kind;
        g.fingers = fingers_;
        g.axis = axis_;
        g.dx = dx_;
        g.dy = dy_;
        g.vx = vx_;
        g.vy = vy_;
        g.padW = padW_;
        g.padH = padH_;
        return g;
    }

    State state_ = State::Idle;
    std::vector<PadContact> last_;
    double lastMs_ = 0, lostAt_ = -1;
    int fingers_ = 0;
    PadAxis axis_ = PadAxis::None;
    float dx_ = 0, dy_ = 0, vx_ = 0, vy_ = 0;
    float padW_ = 100, padH_ = 65;
};

// How far a swipe has gone, as the screen shows it: up and down, the share of kVerticalShare of the pad's height
// (between kMinMm and kMaxMm: a whole Mission Control opens over about 3 cm); sideways, a whole screen over about
// half the pad's width.
struct PadTravel {
    static float Vertical(const PadGesture& g) { return std::clamp(g.padH * 0.45f, 18.f, 40.f); }
    static float Horizontal(const PadGesture& g) { return std::clamp(g.padW * 0.5f, 40.f, 75.f); }
    // Three fingers sideways: one window further on the switcher.
    static float Step(const PadGesture& g) { return std::clamp(g.padW * 0.12f, 10.f, 18.f); }
};

} // namespace atrium
