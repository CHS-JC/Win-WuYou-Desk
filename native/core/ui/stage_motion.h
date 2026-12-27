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

// From this part of its time on a flight is where it goes, to less than half a px on the largest screen, and does not move any
// more. Its window is seen again under it only then, and the picture goes only then: a hundredth too small a moment before, it
// was seen to lie beside itself, blurred, and to jump into place.
inline constexpr float kStageLanded = 0.8f;

// Off softly like a spring let go at rest, 0 at 0 and never past 1; other than a spring it does arrive.
inline float StageEase(float t)
{
    t = std::clamp(t, 0.f, 1.f);
    const float left = 1 - t, two = left * left;
    return 1 - two * two * two * left * (1 + 7 * t);
}

// A window on the stage going to another size there. Its new look comes over the old one on the way: that takes a way that is
// still seen by then (StageEase is as good as there at half of the time).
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
    if (t >= kStageLanded)
        return {1, 1, 1, 1, 0};
    StageStep s;
    s.x = StageEase(t);
    s.y = StageEase(std::pow(t, 1.22f));
    s.size = StageEase(std::pow(t, toStrip ? 0.92f : 1.12f));
    s.turn = StageEase(std::pow(t, toStrip ? 1.12f : 0.92f));
    s.lean = 4 * s.x * (1 - s.x);
    return s;
}

// How much is seen of a window's picture near its own size, over the small one of its card: `wide` px are drawn, the small one
// has `small_`. It takes over as soon as the small one would have to be drawn larger than it is: drawn out, that is a blur, and
// what came over it later was seen to get sharp all at once.
inline float StageSharp(float wide, float small_)
{
    if (small_ <= 0)
        return 1;
    const float t = std::clamp((wide / small_ - 0.95f) / 0.5f, 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// The shadow of a picture that flies, 0..1: together with its window's own it is to look as one. Windows gives a maximized
// window none (`bare`), so its picture, still over it or back at its place, has none either: with one, the edge of the screen
// around it went dark for a moment each time it was minimized or came back. Any other has its own while it is seen (`beneath`).
inline float StageFlightShade(float size, bool toStrip, bool bare, bool beneath)
{
    if (beneath)
        return 0;
    const auto soft = [size](float a, float b) {
        const float t = std::clamp((size - a) / (b - a), 0.f, 1.f);
        return t * t * (3 - 2 * t);
    };
    return !bare ? 1.f : toStrip ? soft(0.04f, 0.35f) : 1 - soft(0.5f, 0.92f);
}

// It goes there no faster than the window's own fades in or out as it is seen again (StageGlide::kRevealMs). < 0: not drawn yet.
inline constexpr double kStageShadeMs = 60;
inline float StageShadeStep(float is, float to, double step)
{
    const float by = float(std::max(step, 0.0) / kStageShadeMs);
    return is < 0 ? to : std::clamp(to, is - by, is + by);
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
