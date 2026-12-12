// The IME bubble's model: where the bubble sits and how long it stays. Pure (no window, no device),
// so the placement and the timeline are testable anywhere.
//
// A switch of the input method changes what the next key types, so it is told where the next key
// lands: a small round piece of glass just under the text caret. It pops out of the caret as every
// popup pops out of its entry (the shared kPop, run by the compositor), a further switch only
// crossfades the glyph inside it, and a moment after the last switch it closes back into the caret.
// Where no caret can be read it sits at the bottom of the display, where the bar and its input method
// entry live, and pops from the screen's bottom edge. Nothing grows, merges, rises or bursts: a
// switch happens many times an hour, and the moment is for reading, not for watching (Apple HIG,
// Motion: "generally avoid adding motion to UI interactions that occur frequently"; a mode "needs a
// clear indicator near the affected object").
#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

namespace atrium {

class ImeBubbleModel {
public:
    // Screen rectangles in physical px (what the core places windows in).
    struct Box {
        float left = 0, top = 0, right = 0, bottom = 0;
        float Width() const { return right - left; }
        float Height() const { return bottom - top; }
    };
    struct Placement {
        Box rect;                    // the bubble, px
        float anchorX = 0, anchorY = 0; // the point it pops out of and closes back into, px
        bool atCaret = false;        // false: the bottom of the display
        bool above = false;          // over the caret's line: no room under it
    };

    // DIP and ms.
    static constexpr float kDiameter = 30; // the bubble: a circle around one glyph
    static constexpr float kGlyph = 16;    // the glyph's size in it
    static constexpr float kGap = 6;       // between the caret and the bubble
    static constexpr float kEdge = 8;      // kept clear of the work area's edges
    static constexpr float kBottom = 24;   // no caret: above the work area's bottom edge
    static constexpr float kMinCaretPx = 4; // a caret this short is a stand-in (an IME's 1x1 dummy), not a line
    static constexpr double kSwapMs = 180;  // the glyph's crossfade, as on the bar's input method entry
    static constexpr double kHoldMs = 1000; // on screen after the last switch, then it closes (130 ms)

    // Where the bubble goes on a display whose work area is `work`, `screenBottom` its physical bottom
    // edge, `scale` px per DIP. `caret` is the text caret (px), when one could be read: one that is
    // too short or outside the work area is not trusted and the bubble goes to the bottom instead.
    static Placement Place(std::optional<Box> caret, Box work, float screenBottom, float scale)
    {
        const float d = kDiameter * scale, edge = kEdge * scale;
        const float minX = work.left + edge, maxX = std::max(minX, work.right - edge - d);
        Placement p;
        if (caret && Trusted(*caret, work)) {
            const Box c = *caret;
            const float cx = (c.left + c.right) / 2;
            const float x = std::clamp(cx - d / 2, minX, maxX);
            float y = c.bottom + kGap * scale;
            p.atCaret = true;
            p.anchorX = cx;
            p.anchorY = c.bottom;
            if (y + d > work.bottom - edge) { // no room under the line: over it instead
                y = c.top - kGap * scale - d;
                p.above = true;
                p.anchorY = c.top;
            }
            y = std::clamp(y, work.top + edge, std::max(work.top + edge, work.bottom - edge - d));
            p.rect = Box{x, y, x + d, y + d};
            return p;
        }
        const float cx = (work.left + work.right) / 2;
        const float y = work.bottom - kBottom * scale - d;
        p.rect = Box{cx - d / 2, y, cx + d / 2, y + d};
        p.anchorX = cx;
        p.anchorY = screenBottom; // out of the screen's bottom edge, where the bar comes from
        return p;
    }

    // A caret worth placing the bubble at: a real line (taller than a dummy) whose centre is on the
    // work area. The size of a line is capped too: a "caret" taller than a third of the work area is
    // a selection or a stale rectangle, not where the next key lands.
    static bool Trusted(const Box& c, const Box& work)
    {
        const float h = c.Height();
        if (!(h >= kMinCaretPx) || !(c.Width() >= 0) || h > work.Height() / 3 || !std::isfinite(c.left + c.top + c.right + c.bottom))
            return false;
        const float cx = (c.left + c.right) / 2, cy = (c.top + c.bottom) / 2;
        return cx >= work.left && cx <= work.right && cy >= work.top && cy <= work.bottom;
    }

    // A new state at `now`. The first one opens the bubble (the caller pops it); a further one while
    // it is up crossfades the glyph and keeps the bubble another kHoldMs.
    void Show(double now)
    {
        swapStart_ = shown_ ? now : -1e9; // the first state has no glyph to fade from
        shown_ = true;
        last_ = now;
    }
    void Close() { shown_ = false; }
    bool Shown() const { return shown_; }

    // 0..1: how far the newest glyph has replaced the one before (ease-out); 1 when nothing fades.
    float Mix(double now) const
    {
        const double t = std::clamp((now - swapStart_) / kSwapMs, 0.0, 1.0);
        const double u = 1 - t;
        return float(1 - u * u * u);
    }
    bool Swapping(double now) const { return shown_ && now - swapStart_ < kSwapMs; }
    // When the bubble closes: kHoldMs after the last switch.
    double CloseAt() const { return last_ + kHoldMs; }

private:
    bool shown_ = false;
    double last_ = 0, swapStart_ = -1e9;
};

} // namespace atrium
