// What the lab needs of Windows: real input, window states, screenshots.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace Lab
{
    public static class Native
    {
        [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
        [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
        [StructLayout(LayoutKind.Sequential)] struct MOUSEINPUT { public int dx, dy; public uint data, flags, time; public IntPtr extra; }
        [StructLayout(LayoutKind.Sequential)] struct KEYBDINPUT { public ushort vk, scan; public uint flags, time; public IntPtr extra; }
        [StructLayout(LayoutKind.Explicit)] struct U { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }
        [StructLayout(LayoutKind.Sequential)] struct INPUT { public uint type; public U u; }
        [StructLayout(LayoutKind.Sequential)] struct ANIMATIONINFO { public uint cb; public int min; }
        delegate bool EnumProc(IntPtr h, IntPtr l);

        [DllImport("user32.dll")] static extern uint SendInput(uint n, INPUT[] i, int size);
        [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
        [DllImport("user32.dll")] static extern int GetSystemMetrics(int i);
        [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc p, IntPtr l);
        [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
        [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
        [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);
        [DllImport("user32.dll")] static extern bool IsZoomed(IntPtr h);
        [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
        [DllImport("user32.dll")] static extern IntPtr GetWindow(IntPtr h, uint c);
        [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
        [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
        [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int c);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowExW(IntPtr p, IntPtr a, string cls, string title);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool SystemParametersInfoW(uint a, uint n, ref ANIMATIONINFO p, uint f);
        [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SystemParametersInfoW")] static extern bool SpiPtr(uint a, uint n, IntPtr p, uint f);
        [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SystemParametersInfoW")]
        static extern bool SpiRect(uint a, uint n, ref RECT p, uint f);
        [DllImport("user32.dll")] static extern bool SetProcessDPIAware();
        [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(POINT p);
        [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, int a, out RECT r, int n);

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        struct DEVMODE
        {
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string name;
            public ushort spec, driver, size, extra; public uint fields;
            public int x, y; public uint orientation, fixedOutput; public short color, duplex, yres, tt, collate;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string form;
            public ushort logPixels; public uint bpp, w, h, flags, freq, a, b, c, d, e, f, g, i;
        }
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool EnumDisplaySettingsW(string dev, int mode, ref DEVMODE m);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int ChangeDisplaySettingsW(ref DEVMODE m, uint flags);

        public static bool SetResolution(int w, int h)
        {
            var m = new DEVMODE(); m.size = (ushort)Marshal.SizeOf(typeof(DEVMODE));
            if (!EnumDisplaySettingsW(null, -1, ref m)) return false;
            m.w = (uint)w; m.h = (uint)h; m.fields = 0x180000;
            return ChangeDisplaySettingsW(ref m, 0) == 0;
        }
        public static void MakeDpiAware() { SetProcessDPIAware(); }
        public static int ScreenW { get { return GetSystemMetrics(0); } }
        public static int ScreenH { get { return GetSystemMetrics(1); } }

        public static RECT WorkArea() { RECT r = new RECT(); SpiRect(0x30, 0, ref r, 0); return r; }

        public static void SetAnimations(bool on)
        {
            var ai = new ANIMATIONINFO { cb = 8, min = on ? 1 : 0 };
            SystemParametersInfoW(0x49, 8, ref ai, 0);
            SpiPtr(0x1043, 0, new IntPtr(on ? 1 : 0), 0);
        }

        static void Mouse(uint flags, int data = 0)
        {
            var i = new INPUT[1];
            i[0].type = 0; i[0].u.mi.flags = flags; i[0].u.mi.data = unchecked((uint)data);
            SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
        }

        // Through SendInput (absolute), so that low-level hooks and hovering see it as a real pointer.
        public static void Move(int x, int y)
        {
            var i = new INPUT[1];
            i[0].type = 0;
            i[0].u.mi.dx = (int)Math.Ceiling(x * 65536.0 / ScreenW) ; i[0].u.mi.dy = (int)Math.Ceiling(y * 65536.0 / ScreenH);
            i[0].u.mi.flags = 0x8001;
            SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
        }

        public static void Glide(int x, int y, int ms)
        {
            POINT p; GetCursorPos(out p);
            int steps = Math.Max(1, ms / 12);
            for (int k = 1; k <= steps; ++k) { Move(p.X + (x - p.X) * k / steps, p.Y + (y - p.Y) * k / steps); Thread.Sleep(12); }
        }
        [DllImport("user32.dll")] static extern bool GetCursorPos(out POINT p);

        public static void Down() { Mouse(2); }
        public static void Up() { Mouse(4); }
        public static void Click(int x, int y, int settle = 250) { Glide(x, y, 180); Thread.Sleep(settle); Down(); Thread.Sleep(60); Up(); }
        public static void Drag(int x0, int y0, int x1, int y1, int ms)
        {
            Glide(x0, y0, 180); Thread.Sleep(200); Down(); Thread.Sleep(120);
            Glide(x1, y1, ms); Thread.Sleep(250); Up();
        }

        public static void Keys(params int[] vks)
        {
            foreach (int k in vks) Key(k, false);
            Thread.Sleep(40);
            for (int j = vks.Length - 1; j >= 0; --j) Key(vks[j], true);
        }
        static void Key(int vk, bool up)
        {
            var i = new INPUT[1];
            i[0].type = 1; i[0].u.ki.vk = (ushort)vk;
            i[0].u.ki.flags = (up ? 2u : 0u) | ((vk >= 0x21 && vk <= 0x2E) || vk == 0x5B ? 1u : 0u);
            SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
            Thread.Sleep(15);
        }

        public static IntPtr MainWindow(int pid)
        {
            IntPtr found = IntPtr.Zero;
            EnumWindows((h, l) =>
            {
                uint p; GetWindowThreadProcessId(h, out p);
                if (p == pid && IsWindowVisible(h) && GetWindow(h, 4) == IntPtr.Zero && Title(h).Length > 0) { found = h; return false; }
                return true;
            }, IntPtr.Zero);
            return found;
        }
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
        // The runner's own console would take a place on the stage: out of the way.
        public static int HideConsoles()
        {
            int n = 0;
            EnumWindows((h, l) =>
            {
                var c = new StringBuilder(64); GetClassNameW(h, c, 64);
                string s = c.ToString();
                if (IsWindowVisible(h) && (s == "CASCADIA_HOSTING_WINDOW_CLASS" || s == "ConsoleWindowClass")) { ShowWindow(h, 0); ++n; }
                return true;
            }, IntPtr.Zero);
            return n;
        }
        public static IntPtr Named(string title) { return FindWindowExW(IntPtr.Zero, IntPtr.Zero, null, title); }
        public static string Title(IntPtr h) { var s = new StringBuilder(256); GetWindowTextW(h, s, 256); return s.ToString(); }
        public static bool IsMinimized(IntPtr h) { return IsIconic(h); }
        public static bool IsMaximized(IntPtr h) { return IsZoomed(h); }
        public static bool Visible(IntPtr h) { return IsWindowVisible(h); }
        public static IntPtr Foreground() { return GetForegroundWindow(); }
        public static void Show(IntPtr h, int cmd) { ShowWindow(h, cmd); }
        public static RECT Frame(IntPtr h) { RECT r; if (DwmGetWindowAttribute(h, 9, out r, 16) != 0) GetWindowRect(h, out r); return r; }
        public static string Under(int x, int y) { return Title(WindowFromPoint(new POINT { X = x, Y = y })); }
        // Down and up of Alt first: Windows lets only the process of the last input change the foreground.
        public static bool ForceForeground(IntPtr h)
        {
            for (int k = 0; k < 5 && GetForegroundWindow() != h; ++k) { Key(0x12, false); Key(0x12, true); SetForegroundWindow(h); Thread.Sleep(120); }
            return GetForegroundWindow() == h;
        }

        static Bitmap Grab()
        {
            var b = new Bitmap(ScreenW, ScreenH, PixelFormat.Format24bppRgb);
            using (var g = Graphics.FromImage(b)) g.CopyFromScreen(0, 0, 0, 0, b.Size, CopyPixelOperation.SourceCopy);
            return b;
        }
        public static void Screenshot(string path) { using (var b = Grab()) b.Save(path, ImageFormat.Png); }
        public static string PixelAt(int x, int y) { using (var b = Grab()) return ColorTranslator.ToHtml(b.GetPixel(x, y)); }

        // Taken first, drawn after: writing a picture takes longer than the frames are apart. One sheet of up to
        // 16 frames, each with its time.
        public static void Burst(string prefix, int ms)
        {
            var frames = new List<KeyValuePair<long, Bitmap>>();
            var sw = Stopwatch.StartNew();
            while (sw.ElapsedMilliseconds < ms && frames.Count < 60)
            {
                long t = sw.ElapsedMilliseconds;
                frames.Add(new KeyValuePair<long, Bitmap>(t, Grab()));
                Thread.Sleep(8);
            }
            int n = Math.Min(16, frames.Count), w = 480, h = w * ScreenH / ScreenW;
            using (var sheet = new Bitmap(w * 4, h * ((n + 3) / 4), PixelFormat.Format24bppRgb))
            using (var g = Graphics.FromImage(sheet))
            using (var font = new Font("Consolas", 14))
            {
                for (int i = 0; i < n; ++i)
                {
                    var f = frames[n == 1 ? 0 : i * (frames.Count - 1) / (n - 1)];
                    int x = i % 4 * w, y = i / 4 * h;
                    g.DrawImage(f.Value, x, y, w - 2, h - 2);
                    g.DrawString(f.Key + " ms", font, Brushes.Black, x + 7, y + 7); g.DrawString(f.Key + " ms", font, Brushes.Yellow, x + 6, y + 6);
                }
                sheet.Save(prefix + "-sheet.png", ImageFormat.Png);
            }
            foreach (var f in frames) f.Value.Dispose();
        }
        // The picture as a JPEG small enough for the job's log.
        public static string Jpeg64(string path, int width, long quality)
        {
            using (var b = new Bitmap(path))
            using (var o = new Bitmap(b, Math.Min(width, b.Width), b.Height * Math.Min(width, b.Width) / b.Width))
            using (var m = new System.IO.MemoryStream())
            using (var p = new EncoderParameters(1))
            {
                p.Param[0] = new EncoderParameter(System.Drawing.Imaging.Encoder.Quality, quality);
                foreach (var c in ImageCodecInfo.GetImageEncoders()) if (c.MimeType == "image/jpeg") o.Save(m, c, p);
                return Convert.ToBase64String(m.ToArray());
            }
        }

        public static string ReadShared(string path)
        {
            if (!File.Exists(path)) return "";
            using (var f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
            using (var r = new StreamReader(f, Encoding.UTF8, true)) return r.ReadToEnd();
        }
    }
}
