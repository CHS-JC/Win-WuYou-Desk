using System;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml.Media;

namespace Atrium.Settings;

// The window is kept off the screen (cloaked by DWM) until its first frame with content is drawn: shown at
// once, it stood black for a moment while WinUI laid out its first frame and the Mica came in.
public sealed partial class MainWindow
{
    [DllImport("dwmapi.dll")] private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref int value, int size);
    private const int DwmwaCloak = 13;
    private const int FirstFrameWaitMs = 1500; // a slow first layout: shown all the same after this
    private bool _cloaked;
    private int _framesToShow;
    private DispatcherQueueTimer? _cloakTimer;
    private Action? _shown;

    private void CloakUntilDrawn()
    {
        int on = 1;
        _cloaked = DwmSetWindowAttribute(WinRT.Interop.WindowNative.GetWindowHandle(this), DwmwaCloak, ref on, sizeof(int)) == 0;
        if (!_cloaked) return;
        // Two frames after the content is in: the first one drawn is on the screen by the second.
        RootGrid.Loaded += (_, _) =>
        {
            _framesToShow = 2;
            CompositionTarget.Rendering += OnFirstFrames;
        };
        _cloakTimer = DispatcherQueue.CreateTimer();
        _cloakTimer.Interval = TimeSpan.FromMilliseconds(FirstFrameWaitMs);
        _cloakTimer.IsRepeating = false;
        _cloakTimer.Tick += (_, _) => Uncloak();
        _cloakTimer.Start();
    }

    // `action` once the window is on the screen (at once if it is): a language change closes the old window
    // only then, so the screen never shows neither.
    internal void AfterShown(Action action)
    {
        if (_cloaked) _shown += action;
        else action();
    }

    private void OnFirstFrames(object? sender, object e)
    {
        if (--_framesToShow <= 0) Uncloak();
    }

    private void Uncloak()
    {
        CompositionTarget.Rendering -= OnFirstFrames;
        _cloakTimer?.Stop();
        if (!_cloaked) return;
        _cloaked = false;
        int off = 0;
        _ = DwmSetWindowAttribute(WinRT.Interop.WindowNative.GetWindowHandle(this), DwmwaCloak, ref off, sizeof(int));
        var shown = _shown;
        _shown = null;
        shown?.Invoke();
    }
}
