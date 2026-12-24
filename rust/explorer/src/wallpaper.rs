//! The desktop's background: the wallpaper as Windows has it (picture, position and colour, for each monitor), painted into
//! one bitmap for the whole virtual screen. Only reads what is set; nothing of Windows' own copies is touched.
#![allow(unsafe_op_in_unsafe_fn)]

use super::*;
use std::time::SystemTime;
use windows_sys::Win32::Graphics::{Gdi::*, GdiPlus::*};

const DESKTOP_KEY: &str = r"HKCU\Control Panel\Desktop";

/// How a picture is laid onto a monitor (Settings > Personalization > Background).
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
enum Fit { Center, Tile, Stretch, Fit, #[default] Fill, Span }

impl Fit {
    /// The registry's WallpaperStyle and TileWallpaper.
    fn from_registry(style: &str, tile: &str) -> Fit {
        match (style.trim(), tile.trim()) {
            ("0", "1") => Fit::Tile,
            ("0", _) => Fit::Center,
            ("2", _) => Fit::Stretch,
            ("6", _) => Fit::Fit,
            ("22", _) => Fit::Span,
            _ => Fit::Fill,
        }
    }
}

/// Every monitor's rectangle, relative to the virtual screen's top-left (vx, vy).
pub(super) fn monitors(vx: i32, vy: i32) -> Vec<RECT> {
    unsafe extern "system" fn each(_: HMONITOR, _: HDC, r: *mut RECT, lp: isize) -> i32 {
        (*(lp as *mut Vec<RECT>)).push(*r);
        1
    }
    let mut v: Vec<RECT> = Vec::new();
    unsafe { EnumDisplayMonitors(ptr::null_mut(), ptr::null(), Some(each), &mut v as *mut _ as isize) };
    v.iter().map(|r| RECT { left: r.left - vx, top: r.top - vy, right: r.right - vx, bottom: r.bottom - vy }).collect()
}

/// Where the whole picture (bw x bh) goes on an area, in the area's own coordinates: x, y, width, height. What sticks out
/// is clipped. Not for `Tile`.
fn lay(fit: Fit, bw: i32, bh: i32, w: i32, h: i32) -> (i32, i32, i32, i32) {
    let (bw, bh) = (bw.max(1), bh.max(1));
    let wider = bw as i64 * h as i64 > bh as i64 * w as i64;
    let by_height = ((bw as i64 * h as i64 / bh as i64) as i32, h);
    let by_width = (w, (bh as i64 * w as i64 / bw as i64) as i32);
    let (dw, dh) = match fit {
        Fit::Stretch => (w, h),
        Fit::Center | Fit::Tile => (bw, bh),
        Fit::Fit => if wider { by_width } else { by_height },
        Fit::Fill | Fit::Span => if wider { by_height } else { by_width },
    };
    ((w - dw) / 2, (h - dh) / 2, dw, dh)
}

fn from_registry() -> (Option<PathBuf>, Fit) {
    let text = |name| wuyou_common::reg::get_text(DESKTOP_KEY, name).unwrap_or_default();
    let file = Some(PathBuf::from(text("WallPaper"))).filter(|p| p.is_file());
    (file, Fit::from_registry(&text("WallpaperStyle"), &text("TileWallpaper")))
}

/// Explorer's own decoded copy: the picture of a slide show, of Spotlight, and of formats GDI+ does not read.
pub(super) fn transcoded() -> Option<PathBuf> {
    let dir = PathBuf::from(env::var_os("APPDATA")?).join(r"Microsoft\Windows\Themes");
    Some(dir.join("TranscodedWallpaper")).filter(|p| p.is_file())
}

type Stamp = (String, String, String, Option<SystemTime>, Option<SystemTime>, u32);

/// Changes when another picture, position or colour is chosen, or the picture is rewritten.
fn stamp() -> Stamp {
    let text = |name| wuyou_common::reg::get_text(DESKTOP_KEY, name).unwrap_or_default();
    let time = |p: PathBuf| fs::metadata(p).and_then(|m| m.modified()).ok();
    let file = text("WallPaper");
    let changed = time(PathBuf::from(&file));
    (file, text("WallpaperStyle"), text("TileWallpaper"), changed, transcoded().and_then(time), unsafe { GetSysColor(COLOR_BACKGROUND) })
}

/// The picture of each of `areas` (screen coordinates) and the position they all have; None when Windows does not say.
fn per_monitor(areas: &[RECT]) -> Option<(Vec<Option<PathBuf>>, Fit)> {
    use windows::{core::{HSTRING, PCWSTR, PWSTR}, Win32::{System::Com::{CLSCTX_ALL, CoCreateInstance, CoTaskMemFree}, UI::Shell::*}};
    let take = |s: PWSTR| unsafe {
        let text = s.to_string().ok();
        CoTaskMemFree(Some(s.0 as _));
        text
    };
    unsafe {
        let desk: IDesktopWallpaper = CoCreateInstance(&DesktopWallpaper, None, CLSCTX_ALL).ok()?;
        let fit = match desk.GetPosition().ok()? {
            DWPOS_CENTER => Fit::Center,
            DWPOS_TILE => Fit::Tile,
            DWPOS_STRETCH => Fit::Stretch,
            DWPOS_FIT => Fit::Fit,
            DWPOS_SPAN => Fit::Span,
            _ => Fit::Fill,
        };
        let mut files = vec![None; areas.len()];
        let mut said = vec![]; // for Settings, once Explorer cannot be asked any more
        for i in 0..desk.GetMonitorDevicePathCount().ok()? {
            let Some(id) = desk.GetMonitorDevicePathAt(i).ok().and_then(take).map(HSTRING::from) else { continue };
            let Some(r) = desk.GetMonitorRECT(PCWSTR(id.as_ptr())).ok() else { continue }; // a monitor that is not connected now
            let Some(k) = areas.iter().position(|a| (a.left, a.top) == (r.left, r.top)) else { continue };
            files[k] = desk.GetWallpaper(PCWSTR(id.as_ptr())).ok().and_then(take).map(PathBuf::from).filter(|p| p.is_file());
            if let Some(p) = &files[k] { said.push((id.to_string(), p.clone())); }
        }
        wallpaper_service::remember(said);
        files.iter().any(|f| f.is_some()).then_some((files, fit))
    }
}

struct Picture(*mut GpBitmap);
impl Drop for Picture {
    fn drop(&mut self) { unsafe { GdipDisposeImage(self.0 as *mut GpImage) }; }
}

impl Picture {
    /// Turned as the camera noted it (EXIF), like Windows shows it.
    fn open(file: &Path) -> Option<Picture> {
        let mut bmp: *mut GpBitmap = ptr::null_mut();
        if unsafe { GdipCreateBitmapFromFile(w(&file.to_string_lossy()).as_ptr(), &mut bmp) } != 0 || bmp.is_null() { return None; }
        let picture = Picture(bmp);
        const ORIENTATION: u32 = 0x0112;
        unsafe {
            let (mut size, img) = (0u32, bmp as *mut GpImage);
            if GdipGetPropertyItemSize(img, ORIENTATION, &mut size) == 0 && size as usize >= size_of::<PropertyItem>() + 2 {
                let mut buf = vec![0u64; (size as usize).div_ceil(8)];
                let item = buf.as_mut_ptr() as *mut PropertyItem;
                if GdipGetPropertyItem(img, ORIENTATION, size, item) == 0 && !(*item).value.is_null() {
                    let turn = match *((*item).value as *const u16) { 2 => 4, 3 => 2, 4 => 6, 5 => 5, 6 => 1, 7 => 7, 8 => 3, _ => 0 };
                    if turn != 0 { GdipImageRotateFlip(img, turn); }
                }
            }
        }
        picture.size().map(|_| picture)
    }

    fn size(&self) -> Option<(i32, i32)> {
        let (mut bw, mut bh) = (0u32, 0u32);
        unsafe { GdipGetImageWidth(self.0 as *mut GpImage, &mut bw); GdipGetImageHeight(self.0 as *mut GpImage, &mut bh); }
        (bw > 0 && bh > 0).then_some((bw as i32, bh as i32))
    }

    unsafe fn draw(&self, dc: HDC, area: RECT, fit: Fit) {
        let Some((bw, bh)) = self.size() else { return };
        let (w, h) = (area.right - area.left, area.bottom - area.top);
        let mut g: *mut GpGraphics = ptr::null_mut();
        if GdipCreateFromHDC(dc, &mut g) != 0 || g.is_null() { return; }
        GdipSetInterpolationMode(g, InterpolationModeHighQualityBicubic);
        GdipSetPixelOffsetMode(g, PixelOffsetModeHalf); // no lighter edge where the scaled picture ends
        GdipSetClipRectI(g, area.left, area.top, w, h, CombineModeReplace);
        let img = self.0 as *mut GpImage;
        if fit == Fit::Tile {
            for y in (area.top..area.bottom).step_by(bh as usize) {
                for x in (area.left..area.right).step_by(bw as usize) { GdipDrawImageRectI(g, img, x, y, bw, bh); }
            }
        } else {
            let (x, y, dw, dh) = lay(fit, bw, bh, w, h);
            GdipDrawImageRectI(g, img, area.left + x, area.top + y, dw, dh);
        }
        GdipDeleteGraphics(g);
    }
}

/// The background of the virtual screen (vx, vy, cw x ch): each monitor gets its whole picture. 0 = only the colour.
fn load(vx: i32, vy: i32, cw: i32, ch: i32) -> isize {
    let mut areas = monitors(vx, vy);
    if areas.is_empty() { areas.push(RECT { left: 0, top: 0, right: cw, bottom: ch }); }
    let (file, fit) = from_registry();
    // no picture chosen: a colour. (A file that is gone leaves Windows' own copy of it.)
    let none = wuyou_common::reg::get_text(DESKTOP_KEY, "WallPaper").is_none_or(|s| s.trim().is_empty());
    let on_screen: Vec<RECT> = areas.iter().map(|r| RECT { left: r.left + vx, top: r.top + vy, right: r.right + vx, bottom: r.bottom + vy }).collect();
    let (files, fit) = per_monitor(&on_screen).unwrap_or_else(|| (vec![file.clone(); areas.len()], fit));
    if none && files.iter().all(|f| f.is_none()) { return 0; }
    if fit == Fit::Span { areas = vec![RECT { left: 0, top: 0, right: cw, bottom: ch }]; }
    unsafe {
        let screen = GetDC(ptr::null_mut());
        let bmp = CreateCompatibleBitmap(screen, cw, ch);
        let dc = CreateCompatibleDC(screen);
        ReleaseDC(ptr::null_mut(), screen);
        if bmp.is_null() || dc.is_null() {
            if !bmp.is_null() { DeleteObject(bmp); }
            if !dc.is_null() { DeleteDC(dc); }
            return 0;
        }
        let old = SelectObject(dc, bmp);
        FillRect(dc, &RECT { left: 0, top: 0, right: cw, bottom: ch }, GetSysColorBrush(COLOR_BACKGROUND));
        let mut opened: Vec<(PathBuf, Option<Picture>)> = vec![]; // monitors mostly share one picture: read it once
        let mut drawn = false;
        for (i, area) in areas.iter().enumerate() {
            let Some(file) = files.get(i).cloned().flatten().or_else(|| file.clone()).or_else(transcoded) else { continue };
            if !opened.iter().any(|(f, _)| *f == file) {
                let picture = Picture::open(&file).or_else(|| transcoded().and_then(|t| Picture::open(&t)));
                opened.push((file.clone(), picture));
            }
            let Some(picture) = opened.iter().find(|(f, _)| *f == file).and_then(|(_, p)| p.as_ref()) else { continue };
            picture.draw(dc, *area, fit);
            drawn = true;
        }
        SelectObject(dc, old);
        DeleteDC(dc);
        if !drawn { DeleteObject(bmp); return 0; }
        bmp as isize
    }
}

pub(super) fn paint(dc: HDC, bmp: isize, cw: i32, ch: i32) {
    unsafe {
        let m = CreateCompatibleDC(dc);
        let old = SelectObject(m, bmp as _);
        BitBlt(dc, 0, 0, cw, ch, m, 0, 0, SRCCOPY);
        SelectObject(m, old);
        DeleteDC(m);
    }
}

thread_local! { static SHOWN: RefCell<Option<Stamp>> = const { RefCell::new(None) }; }

/// Renders the wallpaper for the current monitor layout (at start and when monitors change), freeing the old one.
pub(super) fn reload_wall() {
    SHOWN.set(Some(stamp()));
    let (vx, vy, cw, ch) = virt();
    let old = WALL.replace((load(vx, vy, cw, ch), cw, ch)).0;
    if old != 0 { unsafe { DeleteObject(old as _) }; }
}

/// Repaints the desktop when the wallpaper was changed (#188). Without Explorer a change is not always announced, so the
/// desktop's 2 s timer asks too.
pub(super) fn follow_wallpaper(h: HWND) {
    let now = stamp();
    if SHOWN.with_borrow(|old| old.as_ref() == Some(&now)) { return; }
    show_again(h);
}

pub(super) fn show_again(h: HWND) {
    reload_wall();
    let list = ST.with_borrow(|st| st.list);
    unsafe {
        RedrawWindow(h, ptr::null(), ptr::null_mut(), RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        desk_alpha::invalidate_wallpaper(list);
    }
}

#[cfg(test)]
mod tests {
    use super::{Fit, lay};

    #[test]
    fn positions_like_windows() {
        assert_eq!(lay(Fit::Fill, 1920, 1080, 1920, 1080), (0, 0, 1920, 1080));
        assert_eq!(lay(Fit::Fill, 1920, 1080, 1080, 1080), (-420, 0, 1920, 1080)); // a square screen: the sides go
        assert_eq!(lay(Fit::Fill, 1920, 1080, 2560, 1080), (0, -180, 2560, 1440)); // ultrawide: top and bottom go
        assert_eq!(lay(Fit::Fit, 1920, 1080, 1080, 1080), (0, 236, 1080, 607)); // the whole picture, colour around it
        assert_eq!(lay(Fit::Stretch, 10, 1000, 800, 600), (0, 0, 800, 600));
        assert_eq!(lay(Fit::Center, 100, 50, 300, 150), (100, 50, 100, 50));
        lay(Fit::Fill, 0, 0, 0, 0); // no division by zero
    }

    #[test]
    fn styles_from_the_registry() {
        assert_eq!(Fit::from_registry("10", "0"), Fit::Fill);
        assert_eq!(Fit::from_registry("0", "1"), Fit::Tile);
        assert_eq!(Fit::from_registry("0", "0"), Fit::Center);
        assert_eq!(Fit::from_registry("22", "0"), Fit::Span);
        assert_eq!(Fit::from_registry("", ""), Fit::Fill);
    }
}
