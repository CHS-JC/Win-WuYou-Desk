using System.Numerics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Windows.Foundation;
using Windows.UI;

namespace Atrium.Settings;

public sealed partial class MainWindow
{
    // ---- The input method: its entry on the bar, stepping through the languages ----

    // With the bubble on (imeBubble), each switch also shows where the next key lands, as it does while the bar
    // is hidden: a small round piece of glass pops out of the text caret (kPop, as every popup), a further
    // switch only crossfades its glyph, and a second after the last one it closes back into the caret
    // (native/core/ui/ime_bubble_model.h). The scene switches three times in a row, then rests.
    private sealed class ImeScene : ModuleScene
    {
        private static readonly string[] Glyphs = ["中", "a", "A"];
        private const double StepMs = 450;                               // one switch per step...
        private const int SwitchSteps = 3, CycleSteps = 8;               // ...three in a row, then a rest
        private const double SwapMs = 180, HoldMs = 1000;                // kSwapMs, kHoldMs
        private const double OpenFadeMs = 160, CloseScaleMs = 130, CloseFadeMs = 120; // PopVisual
        private const double Diameter = 30, Glyph = 16, Gap = 6, CaretH = 18, CaretOverBar = 84; // DIP
        private readonly Microsoft.UI.Dispatching.DispatcherQueueTimer _tick;
        private int _index, _step;
        private string _barPrev = "", _prev = "";
        private double _changed;
        private double _openAt = -1, _swapAt = double.NegativeInfinity, _last; // the bubble: -1 none
        private readonly Canvas _text = new() { IsHitTestVisible = false };
        private readonly Rectangle _line = new() { Fill = new SolidColorBrush(Color.FromArgb(0x70, 0xFF, 0xFF, 0xFF)) };
        private readonly Rectangle _caret = new() { Fill = new SolidColorBrush(Color.FromArgb(0xF0, 0xFF, 0xFF, 0xFF)) };
        private readonly Canvas _bubble = new() { IsHitTestVisible = false };
        private readonly ScaleTransform _popScale = new();
        private readonly Ellipse _skin = new()
        {
            Fill = new SolidColorBrush(Color.FromArgb(0x55, 0xFF, 0xFF, 0xFF)),
            Stroke = new SolidColorBrush(Color.FromArgb(0xC0, 0xFF, 0xFF, 0xFF)),
            StrokeThickness = 1,
        };
        private readonly TextBlock _letter = NewLetter(), _letterPrev = NewLetter();

        private static TextBlock NewLetter() => new()
        {
            Foreground = new SolidColorBrush(Color.FromArgb(0xFF, 0x1F, 0x23, 0x29)),
            FontWeight = Microsoft.UI.Text.FontWeights.SemiBold,
            TextAlignment = TextAlignment.Center,
        };

        public ImeScene(MainWindow m) : base(m, m.ImeStage, m.ImeCanvas)
        {
            _text.Children.Add(_line);
            _text.Children.Add(_caret);
            _bubble.Children.Add(_skin);
            _bubble.Children.Add(_letterPrev);
            _bubble.Children.Add(_letter);
            _bubble.RenderTransform = _popScale;
            m.ImeCanvas.Children.Add(_text);   // a line being typed, over the bar
            m.ImeCanvas.Children.Add(_bubble);
            _tick = m.DispatcherQueue.CreateTimer();
            _tick.Interval = TimeSpan.FromMilliseconds(StepMs);
            _tick.Tick += (_, _) =>
            {
                Now = Environment.TickCount64;
                if (_step++ % CycleSteps < SwitchSteps) Switch();
                Kick();
            };
        }

        private void Switch()
        {
            _barPrev = Glyphs[_index];
            _index = (_index + 1) % Glyphs.Length;
            _changed = Now;
            if (!M.CurrentSettings.ImeStatus || !M.CurrentSettings.ImeBubble) return;
            if (_openAt < 0)
            {
                _openAt = Now; // pops out of the caret
                _swapAt = double.NegativeInfinity;
                _prev = "";
            }
            else
            {
                _swapAt = Now; // up already: the glyph crossfades in place
                _prev = _barPrev;
            }
            _last = Now;
        }

        private bool ArrangeBubble()
        {
            _text.Opacity = M.CurrentSettings.ImeStatus && M.CurrentSettings.ImeBubble ? 1 : 0;
            if (Bar == null) return false;
            double cx = W / 2, caretBottom = Bar.BarY - (CaretOverBar - CaretH / 2) * S, caretTop = caretBottom - CaretH * S;
            Place(_caret, cx - 1 * S, caretTop, 2 * S, CaretH * S);
            _caret.RadiusX = _caret.RadiusY = 1 * S;
            Place(_line, cx - 100 * S, (caretTop + caretBottom) / 2 - 4 * S, 94 * S, 8 * S);
            _line.RadiusX = _line.RadiusY = 4 * S;
            if (_openAt < 0)
            {
                _bubble.Opacity = 0;
                return false;
            }
            double k, o, closeAt = _last + HoldMs;
            if (Now < closeAt)
            {
                double t = (Now - _openAt) / 1000;
                k = 0.92 + 0.08 * Motion.Spring(t, 0.36, 0.62); // kPop
                o = Motion.EaseOut((Now - _openAt) / OpenFadeMs);
            }
            else
            {
                double u = Now - closeAt; // back into the caret, quicker than it came and without a bounce
                k = 1 - 0.05 * Motion.EaseOut(u / CloseScaleMs);
                o = 1 - Motion.EaseOut(u / CloseFadeMs);
                if (u >= CloseScaleMs + 10)
                {
                    _openAt = -1;
                    _bubble.Opacity = 0;
                    return false;
                }
            }
            double d = Diameter * S, top = caretBottom + Gap * S;
            Place(_bubble, cx - d / 2, top, d, d);
            Place(_skin, 0, 0, d, d);
            _popScale.CenterX = d / 2; // the caret's foot, in the bubble's own coordinates
            _popScale.CenterY = -Gap * S;
            _popScale.ScaleX = _popScale.ScaleY = k;
            double e = _prev.Length == 0 ? 1 : Motion.EaseOut((Now - _swapAt) / SwapMs);
            _letter.Text = Glyphs[_index];
            _letterPrev.Text = _prev;
            PlaceLetter(_letter, d);
            PlaceLetter(_letterPrev, d);
            _letter.Opacity = e;
            _letterPrev.Opacity = 1 - e;
            _bubble.Opacity = o;
            return true;
        }

        private void PlaceLetter(TextBlock letter, double d)
        {
            letter.FontSize = Glyph * S;
            Place(letter, 0, d / 2 - Glyph * 0.7 * S, d, Glyph * 1.4 * S);
        }

        private static void Place(FrameworkElement e, double x, double y, double w, double h)
        {
            Canvas.SetLeft(e, x);
            Canvas.SetTop(e, y);
            e.Width = Math.Max(0, w);
            e.Height = Math.Max(0, h);
        }

        protected override bool IsOpen => false;
        protected override Size PopupSize => new(1, 0);
        protected override Vector2 Anchor => new((float)(Bar!.ImeX >= 0 ? Bar.ImeX + Bar.P / 2 : BarRight), (float)PopupBottom);
        protected override (GlassTile[] Tiles, object State) Pieces() => (Array.Empty<GlassTile>(), 0);
        protected override void Ink(int piece, bool dark) { }

        protected override void Entered()
        {
            _index = 0;
            _step = 0;
            _barPrev = _prev = "";
            _changed = 0;
            _openAt = -1;
            _bubble.Opacity = 0;
            Face.ShowIme(Glyphs[0]);
            if (!M._scenesPaused) _tick.Start();
        }

        protected override void Left() => _tick.Stop(); protected override void Paused() => _tick.Stop(); protected override void Resumed() => _tick.Start();

        protected override bool Arrange(object state, double dt)
        {
            double e = _barPrev.Length == 0 ? 1 : Motion.EaseOut((Now - _changed) / SwapMs);
            Face.ShowIme(Glyphs[_index], _barPrev, e);
            return ArrangeBubble() | e < 1;
        }
    }
}
