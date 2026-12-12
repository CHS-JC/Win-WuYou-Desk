// The IME bubble: while the bar of the display a window types in is hidden, a switch of the input
// method or of its Chinese/English state shows itself where the next key lands — a small round piece
// of glass with the new glyph, just under the text caret. It pops out of the caret as every popup pops
// out of its entry (the shared kPop, played by the compositor), a further switch while it is up only
// crossfades the glyph (Win+Space held and Space tapped through the languages: one bubble, its glyph
// following), and a second after the last switch it closes back into the caret. With no caret to
// read, it sits at the bottom of the display, where the bar and its input method entry live, and pops
// from the screen's bottom edge. Same material and adaptive ink as every popup; the window never
// takes focus or input.
//
// Placement and timeline are the model's (ime_bubble_model.h). Between the pop and the close nothing
// is drawn: the glyph's crossfade is the only animation the surface paints itself.
#pragma once

#include "shell/ime_status.h"
#include "ui/ime_bubble_model.h"
#include "ui/surface.h"

#include <windows.h>

#include <optional>
#include <string>

namespace atrium {

class ImeBubble {
public:
    explicit ImeBubble(HINSTANCE instance);

    bool Visible() const { return bubble_.Visible(); }

    // The freshly settled state. `caret` is where the window types (physical screen px), when it
    // shows a caret; `work` is the display's work area and `screenBottom` its physical bottom edge.
    // Opens the bubble there, or, while it is up at the same place, crossfades to the new glyph.
    void Show(const ImeStatus& status, std::optional<RECT> caret, RECT work, int screenBottom);

    // Takes a live bubble down at once (its setting was turned off): no glass left behind.
    void Cancel();

private:
    static constexpr UINT_PTR kCloseTimer = 1;

    void ArmCloseTimer(double now);
    void Close(bool animate);
    void Paint(Canvas& c);
    void PaintGlyph(Canvas& c, const std::wstring& glyph, const Theme& theme, float opacity);

    std::wstring glyph_;     // the OS's mark for this language and mode, from Show
    std::wstring previous_;  // the one it crossfades from
    RECT rect_{};            // where the bubble is, screen px
    ImeBubbleModel model_;
    Surface bubble_;
};

} // namespace atrium
