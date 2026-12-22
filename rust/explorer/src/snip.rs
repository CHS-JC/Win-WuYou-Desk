//! `WuYouFiles.exe --snip region|screen|window`: a picture of the screen, into Pictures\Screenshots and the clipboard.
//! Windows' own capture (ms-screenclip:) does not come up while Explorer is not the shell; WuYou starts this instead
//! (native/core/shell/shell_duties.h). After WinRust's shot.rs / snip.rs, without its editor, formats and upload.
use std::{cell::Cell, path::{Path, PathBuf}, ptr, time::Duration};
use windows_sys::Win32::{
    Foundation::*,
    Graphics::{Dwm::{DWMWA_EXTENDED_FRAME_BOUNDS, DwmGetWindowAttribute}, Gdi::*},
    System::{DataExchange::*, Diagnostics::Debug::MessageBeep, LibraryLoader::GetModuleHandleW, SystemInformation::GetLocalTime},
    UI::{Input::KeyboardAndMouse::*, WindowsAndMessaging::*},
};
use crate::w;

const CLASS: &str = "WuYouSnip";
const CF_BITMAP: u32 = 2;
const PNG: windows_sys::core::GUID = windows_sys::core::GUID::from_u128(0x557cf406_1a04_11d3_9a73_0000f81ef32e);
const SCREENSHOTS: windows_sys::core::GUID = windows_sys::core::GUID::from_u128(0xb7bede81_df94_4682_a7d8_57a52620b86f);

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Snip { Region, Screen, Window }

/// What the arguments ask for; None: something else was started.
pub fn wanted(args: impl Iterator<Item = String>) -> Option<Snip> {
    let mut args = args.skip_while(|a| a != "--snip").skip(1);
    match args.next()?.as_str() {
        "region" => Some(Snip::Region),
        "screen" => Some(Snip::Screen),
        "window" => Some(Snip::Window),
        _ => None,
    }
}

pub unsafe fn run(what: Snip) { unsafe {
    let screen = virtual_screen();
    // before any window of ours: what is in front is the user's
    let area = match what {
        Snip::Window => window_in_front().map_or(screen, |r| both(r, screen)),
        _ => screen,
    };
    if what == Snip::Region && !FindWindowW(w(CLASS).as_ptr(), ptr::null()).is_null() { return; } // one is open already
    let Some(shot) = Bitmap::of_screen(area) else { return };
    let owner = window(RECT { left: 0, top: 0, right: 0, bottom: 0 }, 0);
    if what == Snip::Region {
        if let Some(part) = choose(&shot, screen).and_then(|r| shot.part(r)) { keep(part, owner); }
    } else {
        keep(shot, owner);
        flash(area);
    }
    DestroyWindow(owner);
}}

fn virtual_screen() -> RECT {
    let m = |i| unsafe { GetSystemMetrics(i) };
    let (x, y) = (m(SM_XVIRTUALSCREEN), m(SM_YVIRTUALSCREEN));
    RECT { left: x, top: y, right: x + m(SM_CXVIRTUALSCREEN), bottom: y + m(SM_CYVIRTUALSCREEN) }
}

/// The window in front without its shadow; None for the desktop.
unsafe fn window_in_front() -> Option<RECT> { unsafe {
    let h = GetForegroundWindow();
    let mut class = [0u16; 32];
    let n = GetClassNameW(h, class.as_mut_ptr(), 32).max(0) as usize;
    if h.is_null() || ["Progman", "WorkerW"].contains(&String::from_utf16_lossy(&class[..n]).as_str()) { return None; }
    let mut r: RECT = std::mem::zeroed();
    if DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS as u32, (&raw mut r).cast(), size_of::<RECT>() as u32) != 0 && GetWindowRect(h, &mut r) == 0 {
        return None;
    }
    Some(r)
}}

/// What the two have in common. A maximized window sticks out of its display.
fn both(a: RECT, b: RECT) -> RECT {
    RECT { left: a.left.max(b.left), top: a.top.max(b.top), right: a.right.min(b.right), bottom: a.bottom.min(b.bottom) }
}

/// The rectangle between two points, whichever way it was drawn; both corners belong to it.
fn between(a: POINT, b: POINT) -> RECT {
    RECT { left: a.x.min(b.x), top: a.y.min(b.y), right: a.x.max(b.x) + 1, bottom: a.y.max(b.y) + 1 }
}

fn size(r: RECT) -> (i32, i32) { (r.right - r.left, r.bottom - r.top) }

/// A bitmap in a device context of its own.
struct Bitmap { dc: HDC, bmp: HBITMAP, old: HGDIOBJ, w: i32, h: i32 }

impl Bitmap {
    unsafe fn new(w: i32, h: i32) -> Option<Self> { unsafe {
        if w <= 0 || h <= 0 { return None; }
        let screen = GetDC(ptr::null_mut());
        let (dc, bmp) = (CreateCompatibleDC(screen), CreateCompatibleBitmap(screen, w, h));
        ReleaseDC(ptr::null_mut(), screen);
        if dc.is_null() || bmp.is_null() {
            DeleteObject(bmp);
            DeleteDC(dc);
            return None;
        }
        Some(Self { dc, bmp, old: SelectObject(dc, bmp), w, h })
    }}

    unsafe fn copy(from: HDC, r: RECT, how: u32) -> Option<Self> { unsafe {
        let (w, h) = size(r);
        let new = Self::new(w, h)?;
        (BitBlt(new.dc, 0, 0, w, h, from, r.left, r.top, how) != 0).then_some(new)
    }}

    unsafe fn of_screen(r: RECT) -> Option<Self> { unsafe {
        let screen = GetDC(ptr::null_mut());
        let shot = Self::copy(screen, r, SRCCOPY | CAPTUREBLT); // layered windows too
        ReleaseDC(ptr::null_mut(), screen);
        shot
    }}

    unsafe fn part(&self, r: RECT) -> Option<Self> { unsafe { Self::copy(self.dc, r, SRCCOPY) } }

    /// The same picture, darker: around the part that is being chosen.
    unsafe fn dimmed(&self) -> Option<Self> { unsafe {
        let dark = Self::new(self.w, self.h)?;
        PatBlt(dark.dc, 0, 0, self.w, self.h, BLACKNESS);
        let blend = BLENDFUNCTION { BlendOp: AC_SRC_OVER as u8, BlendFlags: 0, SourceConstantAlpha: 150, AlphaFormat: 0 };
        AlphaBlend(dark.dc, 0, 0, self.w, self.h, self.dc, 0, 0, self.w, self.h, blend);
        Some(dark)
    }}

    /// Out of its device context, for GDI+ and the clipboard; the caller's from here on.
    unsafe fn release(self) -> HBITMAP { unsafe {
        SelectObject(self.dc, self.old);
        DeleteDC(self.dc);
        let bmp = self.bmp;
        std::mem::forget(self);
        bmp
    }}
}

impl Drop for Bitmap {
    fn drop(&mut self) {
        unsafe {
            SelectObject(self.dc, self.old);
            DeleteDC(self.dc);
            DeleteObject(self.bmp);
        }
    }
}

unsafe fn window(r: RECT, style: WINDOW_EX_STYLE) -> HWND { unsafe {
    let inst = GetModuleHandleW(ptr::null());
    let class = w(CLASS);
    RegisterClassW(&WNDCLASSW { lpfnWndProc: Some(proc), hInstance: inst, lpszClassName: class.as_ptr(), hCursor: LoadCursorW(ptr::null_mut(), IDC_CROSS), ..std::mem::zeroed() });
    let (cx, cy) = size(r);
    // the class name alone finds the overlay; the clipboard's owner has another parent and is not found by it
    let parent = if style == 0 { HWND_MESSAGE } else { ptr::null_mut() };
    CreateWindowExW(style, class.as_ptr(), ptr::null(), WS_POPUP, r.left, r.top, cx, cy, parent, ptr::null_mut(), inst, ptr::null())
}}

#[derive(Clone, Copy)]
struct Choice { bright: HDC, dark: HDC, from: Option<POINT>, to: POINT, done: Option<RECT>, open: bool }

thread_local! { static CHOICE: Cell<Option<Choice>> = const { Cell::new(None) }; }

/// The part the user draws, in the bitmap's pixels. None: Esc, the right button, or another window came to the front.
unsafe fn choose(shot: &Bitmap, screen: RECT) -> Option<RECT> { unsafe {
    let dark = shot.dimmed()?;
    CHOICE.set(Some(Choice { bright: shot.dc, dark: dark.dc, from: None, to: POINT { x: 0, y: 0 }, done: None, open: true }));
    let h = window(screen, WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
    if h.is_null() { return None; }
    ShowWindow(h, SW_SHOW);
    if GetForegroundWindow() != h { wuyou_common::fg::force(h); }
    let mut msg = std::mem::zeroed();
    while CHOICE.get().is_some_and(|c| c.open) && GetMessageW(&mut msg, ptr::null_mut(), 0, 0) > 0 {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    let done = CHOICE.take().and_then(|c| c.done);
    DestroyWindow(h);
    done
}}

fn close(done: Option<RECT>) {
    if let Some(c) = CHOICE.get() { CHOICE.set(Some(Choice { done, open: false, ..c })); }
}

unsafe fn paint(h: HWND, c: Choice) { unsafe {
    let mut ps: PAINTSTRUCT = std::mem::zeroed();
    let dc = BeginPaint(h, &mut ps);
    let p = ps.rcPaint;
    if let Some(back) = Bitmap::copy(c.dark, p, SRCCOPY) {
        if let Some(r) = c.from.map(|f| between(f, c.to)) {
            SetViewportOrgEx(back.dc, -p.left, -p.top, ptr::null_mut());
            let (cx, cy) = size(r);
            BitBlt(back.dc, r.left, r.top, cx, cy, c.bright, r.left, r.top, SRCCOPY);
            FrameRect(back.dc, &grown(r, 1), GetStockObject(WHITE_BRUSH));
            SetViewportOrgEx(back.dc, 0, 0, ptr::null_mut());
        }
        BitBlt(dc, p.left, p.top, back.w, back.h, back.dc, 0, 0, SRCCOPY);
    }
    EndPaint(h, &ps);
}}

fn grown(r: RECT, by: i32) -> RECT { RECT { left: r.left - by, top: r.top - by, right: r.right + by, bottom: r.bottom + by } }

unsafe extern "system" fn proc(h: HWND, m: u32, wp: WPARAM, l: LPARAM) -> LRESULT { unsafe {
    let Some(c) = CHOICE.get().filter(|c| c.open) else { return DefWindowProcW(h, m, wp, l) };
    let at = POINT { x: (l & 0xffff) as i16 as i32, y: (l >> 16 & 0xffff) as i16 as i32 };
    match m {
        WM_ERASEBKGND => return 1,
        WM_PAINT => paint(h, c),
        WM_LBUTTONDOWN => {
            SetCapture(h);
            CHOICE.set(Some(Choice { from: Some(at), to: at, ..c }));
        }
        WM_MOUSEMOVE => if let Some(from) = c.from {
            for r in [between(from, c.to), between(from, at)] { InvalidateRect(h, &grown(r, 1), 0); }
            CHOICE.set(Some(Choice { to: at, ..c }));
        },
        WM_LBUTTONUP => if let Some(from) = c.from {
            let r = between(from, at);
            // a click without a drag chooses nothing yet
            if size(r).0 < 4 || size(r).1 < 4 { CHOICE.set(Some(Choice { from: None, ..c })); ReleaseCapture(); } else { close(Some(r)); }
        },
        WM_RBUTTONUP | WM_CLOSE => close(None),
        WM_KEYDOWN if wp == VK_ESCAPE as usize => close(None),
        WM_ACTIVATE if wp & 0xffff == WA_INACTIVE as usize => close(None),
        _ => return DefWindowProcW(h, m, wp, l),
    }
    // the loop looks again also after a message that was sent, not posted
    if CHOICE.get().is_some_and(|c| !c.open) { PostMessageW(h, WM_NULL, 0, 0); }
    0
}}

/// Pictures\Screenshots, wherever the user has it.
fn folder() -> PathBuf {
    use windows_sys::Win32::{System::Com::CoTaskMemFree, UI::Shell::{KF_FLAG_CREATE, SHGetKnownFolderPath}};
    unsafe {
        let mut path: *mut u16 = ptr::null_mut();
        let ok = SHGetKnownFolderPath(&SCREENSHOTS, KF_FLAG_CREATE as u32, ptr::null_mut(), &mut path) == 0 && !path.is_null();
        let known = ok.then(|| {
            let n = (0..).take_while(|&i| *path.add(i) != 0).count();
            PathBuf::from(String::from_utf16_lossy(std::slice::from_raw_parts(path, n)))
        });
        CoTaskMemFree(path as _);
        known.unwrap_or_else(|| PathBuf::from(std::env::var_os("USERPROFILE").unwrap_or_default()).join(r"Pictures\Screenshots"))
    }
}

/// A name that is still free: pictures within one second do not replace each other.
fn free_name(dir: &Path, stem: &str) -> PathBuf {
    (1..).map(|n| dir.join(if n == 1 { format!("{stem}.png") } else { format!("{stem} ({n}).png") })).find(|p| !p.exists()).unwrap_or_default()
}

unsafe fn save(bmp: HBITMAP, path: &Path) -> bool { unsafe {
    use windows_sys::Win32::Graphics::GdiPlus::*;
    let mut picture: *mut GpBitmap = ptr::null_mut();
    if GdipCreateBitmapFromHBITMAP(bmp, ptr::null_mut(), &mut picture) != 0 || picture.is_null() { return false; }
    let ok = GdipSaveImageToFile(picture.cast(), w(&path.to_string_lossy()).as_ptr(), &PNG, ptr::null()) == 0;
    GdipDisposeImage(picture.cast());
    ok
}}

unsafe fn keep(shot: Bitmap, owner: HWND) { unsafe {
    let bmp = shot.release();
    // the clipboard first: it is what the user pastes a moment later
    let mut copied = false;
    for _ in 0..10 { // another program may have it open just now
        if OpenClipboard(owner) != 0 {
            EmptyClipboard();
            let copy = CopyImage(bmp, IMAGE_BITMAP, 0, 0, 0);
            copied = !SetClipboardData(CF_BITMAP, copy).is_null(); // the clipboard's from here on
            if !copied { DeleteObject(copy); }
            CloseClipboard();
            break;
        }
        std::thread::sleep(Duration::from_millis(30));
    }
    let mut t: SYSTEMTIME = std::mem::zeroed();
    GetLocalTime(&mut t);
    let stem = format!("Screenshot {:04}-{:02}-{:02} {:02}{:02}{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    let dir = folder();
    let _ = std::fs::create_dir_all(&dir);
    let saved = save(bmp, &free_name(&dir, &stem));
    DeleteObject(bmp);
    if !copied && !saved { MessageBeep(MB_ICONWARNING); }
}}

/// A short flash over what was taken: nothing else shows that a key without a window did something.
unsafe fn flash(r: RECT) { unsafe {
    let h = window(r, WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    if h.is_null() { return; }
    for alpha in [90u8, 60, 30] {
        SetLayeredWindowAttributes(h, 0, alpha, LWA_ALPHA);
        ShowWindow(h, SW_SHOWNOACTIVATE);
        let dc = GetDC(h);
        let (cx, cy) = size(r);
        PatBlt(dc, 0, 0, cx, cy, WHITENESS);
        ReleaseDC(h, dc);
        std::thread::sleep(Duration::from_millis(40));
    }
    DestroyWindow(h);
}}

#[cfg(test)]
mod tests {
    use super::*;

    fn args(line: &str) -> Option<Snip> { wanted(line.split(' ').map(String::from)) }

    #[test]
    fn asks_for_a_picture_only_with_its_word() {
        assert_eq!(args("x.exe --snip region"), Some(Snip::Region));
        assert_eq!(args("x.exe --snip screen"), Some(Snip::Screen));
        assert_eq!(args("x.exe --snip window"), Some(Snip::Window));
        for other in ["x.exe", "x.exe --snip", "x.exe --snip all", "x.exe region", "x.exe --desktop 12"] { assert_eq!(args(other), None, "{other}"); }
    }

    #[test]
    fn a_part_drawn_either_way_is_the_same() {
        let (a, b) = (POINT { x: 10, y: 90 }, POINT { x: 40, y: 20 });
        for r in [between(a, b), between(b, a)] { assert_eq!((r.left, r.top, r.right, r.bottom), (10, 20, 41, 91)); }
    }

    #[test]
    fn a_picture_is_saved_as_png_under_a_free_name() {
        crate::ui::gdiplus_start();
        let dir = std::env::temp_dir().join(format!("wuyou-snip-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        unsafe {
            let shot = Bitmap::new(20, 10).unwrap();
            PatBlt(shot.dc, 0, 0, 20, 10, WHITENESS);
            let part = shot.part(RECT { left: 5, top: 5, right: 20, bottom: 10 }).unwrap();
            assert_eq!((part.w, part.h), (15, 5));
            let bmp = part.release();
            let first = free_name(&dir, "a");
            assert!(save(bmp, &first));
            assert_eq!(free_name(&dir, "a").file_name().unwrap(), "a (2).png");
            DeleteObject(bmp);
            let bytes = std::fs::read(&first).unwrap();
            assert_eq!(&bytes[..8], b"\x89PNG\r\n\x1a\n");
            assert_eq!((bytes[19], bytes[23]), (15, 5), "the size it was cut to");
        }
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
