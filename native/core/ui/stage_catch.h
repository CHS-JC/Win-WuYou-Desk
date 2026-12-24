// Over a window that is on its way to another size (ui/stage_slide.cpp): it takes the clicks meant for it. The window itself
// is out of sight in that moment, and what is seen is drawn on a layer that clicks go through: they would reach whatever
// lies beneath, another app, or the desktop, and a click on the desktop puts all windows away.
//
// Nothing is ever drawn in it.
#pragma once

#include <windows.h>

#include <functional>

namespace wuyou {

class StageCatch {
public:
    StageCatch() = default;
    ~StageCatch();
    StageCatch(const StageCatch&) = delete;
    StageCatch& operator=(const StageCatch&) = delete;

    // At `at` (screen px), right under `layer`; empty: gone.
    void Over(const RECT& at, HWND layer);
    std::function<void(POINT)> twice; // clicked twice there (screen px)

private:
    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l);
    HWND hwnd_ = nullptr;
    RECT at_{};
};

} // namespace wuyou
