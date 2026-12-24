// How a window's picture moves between its place on the stage and its card (and from one place on the stage to
// another): off softly, most of the way quickly, and a long soft landing, as things on springs move on macOS.
// Its place, size and turn do not run in step: put away, it shrinks ahead of its way to the strip; brought back,
// it grows as it arrives; up and down lags a little behind across, so the way is a shallow arc, not a line.
#pragma once

#include <algorithm>
#include <cmath>

namespace wuyou {

// How long a flight takes, ms, at normal speed (stageInSpeed, stageOutSpeed: motion::SpeedPace times it), and how much
// later each further window of a set sets off.
constexpr double kStageInMs = 480, kStageOutMs = 440, kStageStaggerMs = 34;
constexpr int kStageStaggerMost = 4;

// A critically damped spring let go at rest, run to where it is as good as still: 0 at 0, 1 at 1, never past it.
inline float StageEase(float t)
{
    constexpr float kW = 9;
    t = std::clamp(t, 0.f, 1.f);
    const auto at = [](float x) { return 1 - (1 + kW * x) * std::exp(-kW * x); };
    return at(t) / at(1.f);
}

// A window on the stage going to another size there. Its new look comes over the old one on the way: that takes a way that is
// still seen by then (StageEase is as good as there before half of the time).
inline float StageSlideEase(float t)
{
    t = std::clamp(t, 0.f, 1.f);
    const float left = (1 - t) * (1 - t);
    return 1 - left * left * (1 + 4 * t);
}

struct StageStep {
    float x = 0, y = 0, size = 0, turn = 0; // how far each is, 0..1
    float lean = 0;                         // 0 at both ends: the picture leans into its way in between
};

inline StageStep StageFlightStep(float t, bool toStrip)
{
    t = std::clamp(t, 0.f, 1.f);
    StageStep s;
    s.x = StageEase(t);
    s.y = StageEase(std::pow(t, 1.22f));
    s.size = StageEase(std::pow(t, toStrip ? 0.92f : 1.12f));
    s.turn = StageEase(std::pow(t, toStrip ? 1.12f : 0.92f));
    s.lean = 4 * s.x * (1 - s.x);
    return s;
}

// A length on its way from a to b: half as a length, half as a ratio, so that a window ten times its card
// does not shrink at the last moment only.
inline float StageLength(float a, float b, float s)
{
    const float line = a + (b - a) * s;
    if (a <= 0 || b <= 0)
        return line;
    return (line + a * std::pow(b / a, s)) / 2;
}

// A picture over its window (ui/stage_slide.cpp): does it go on its way, or stand still yet?
// letting: the window has not been let change yet. waits: where to is known only once it has changed (`sized`, ms since; < 0:
// not yet, or no longer known, as it is seen again). unseen: the window beneath. Once on its way it always goes on: one that
// stood still then stayed over its window for good, and hid it.
inline constexpr double kStageVeilWaitMs = 240;
inline bool StageSlideGoes(bool moving, bool letting, bool waits, double sized, bool unseen, double heldMs)
{
    if (letting)
        return false;
    return moving || (!(waits && sized < 0) && (unseen || heldMs >= kStageVeilWaitMs));
}

} // namespace wuyou
