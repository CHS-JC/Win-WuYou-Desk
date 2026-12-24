//! The saved window place, sort order and pane width.

use super::*;

/// Where the file manager window was when it last closed: %LOCALAPPDATA%\WuYou\files\window.txt, `max|normal left top right bottom`
/// (the restored rectangle, so un-maximizing goes back to the size it had).
pub(super) fn place_file() -> PathBuf {
    setting_file("window.txt")
}

pub(super) fn parse_place(s: &str) -> Option<(bool, RECT)> {
    let mut it = s.split_whitespace();
    let max = match it.next()? { "max" => true, "normal" => false, _ => return None };
    let n: Vec<i32> = it.map(str::parse).collect::<Result<_, _>>().ok()?;
    let [left, top, right, bottom] = n[..] else { return None };
    (right - left >= 200 && bottom - top >= 150).then_some((max, RECT { left, top, right, bottom })) // junk or a collapsed window: default size
}

pub(super) fn save_place(h: HWND) {
    let mut wp: WINDOWPLACEMENT = unsafe { std::mem::zeroed() };
    wp.length = size_of::<WINDOWPLACEMENT>() as u32;
    if unsafe { GetWindowPlacement(h, &mut wp) } == 0 { return; }
    let r = wp.rcNormalPosition;
    let f = place_file();
    let _ = fs::create_dir_all(f.parent().unwrap_or(&f));
    let _ = fs::write(f, format!("{} {} {} {} {}", if wp.showCmd == SW_SHOWMAXIMIZED as u32 { "max" } else { "normal" }, r.left, r.top, r.right, r.bottom));
    let _ = fs::write(sort_file(), format!("{} {}", SORT_COL.load(Relaxed), SORT_ASC.load(Relaxed) as u8));
}

/// The file manager's sort order: %LOCALAPPDATA%\WuYou\files\sort.txt, `column ascending` (columns of sort_rows, 1 = ascending).
pub(super) fn sort_file() -> PathBuf { place_file().with_file_name("sort.txt") }

/// Saved width (in DIP) of the left navigation pane: %LOCALAPPDATA%\WuYou\files\nav.txt.
pub(super) fn nav_file() -> PathBuf { place_file().with_file_name("nav.txt") }

pub(super) fn load_nav_w() -> Option<i32> {
    fs::read_to_string(nav_file()).ok()?.trim().parse().ok()
}

pub(super) fn save_nav_w(w: i32) {
    let f = nav_file();
    let _ = fs::create_dir_all(f.parent().unwrap_or(&f));
    let _ = fs::write(f, w.to_string());
}

pub(super) fn parse_sort(s: &str) -> Option<(usize, bool)> {
    let (c, a) = s.trim().split_once(' ')?;
    let c: usize = c.parse().ok()?;
    (c <= 3).then_some((c, a == "1"))
}

/// The saved place, if it is still on a monitor (one may have been unplugged since).
pub(super) fn saved_place() -> Option<(bool, RECT)> {
    use windows_sys::Win32::Graphics::Gdi::{MONITOR_DEFAULTTONULL, MonitorFromRect};
    let (max, r) = parse_place(&fs::read_to_string(place_file()).ok()?)?;
    (!unsafe { MonitorFromRect(&r, MONITOR_DEFAULTTONULL) }.is_null()).then_some((max, r))
}

/// The desktop's icon list covers every monitor (#125); the icons then keep to the monitors' areas (desk::Grid).
pub(super) fn place_desk_list(list: HWND) {
    let (.., vw, vh) = virt();
    unsafe { MoveWindow(list, 0, 0, vw, vh, 1) };
    desk::relayout(list); // the bar's strips or a monitor changed
}

/// What the bars leave free of the primary monitor, whose corner is (0, 0).
fn work() -> RECT {
    let mut r = RECT::default();
    if unsafe { SystemParametersInfoW(SPI_GETWORKAREA, 0, &mut r as *mut _ as *mut _, 0) } == 0 {
        r = unsafe { RECT { left: 0, top: 0, right: GetSystemMetrics(SM_CXSCREEN), bottom: GetSystemMetrics(SM_CYSCREEN) } };
    }
    let screen = unsafe { RECT { left: 0, top: 0, right: GetSystemMetrics(SM_CXSCREEN), bottom: GetSystemMetrics(SM_CYSCREEN) } };
    without_margin(r, screen, ui::sc(MARGIN_MOST))
}

/// The work area `r` of `screen`, but for a margin of at most `most`: that is room WuYou's bar keeps round the windows
/// while it is in view, no bar. The icons stay where they are as it comes and goes.
pub(super) fn without_margin(r: RECT, screen: RECT, most: i32) -> RECT {
    RECT {
        left: if r.left - screen.left <= most { screen.left } else { r.left },
        top: if r.top - screen.top <= most { screen.top } else { r.top },
        right: if screen.right - r.right <= most { screen.right } else { r.right },
        bottom: if screen.bottom - r.bottom <= most { screen.bottom } else { r.bottom },
    }
}
pub(super) const MARGIN_MOST: i32 = 18; // logical pixels

/// Margins of the desktop's icons on the primary monitor.
pub(super) fn desk_top() -> i32 { work().top.max(0) + ui::sc(8) }

pub(super) fn desk_bottom() -> i32 { (unsafe { GetSystemMetrics(SM_CYSCREEN) } - work().bottom).max(0) + ui::sc(4) }

pub(super) fn desk_sides() -> (i32, i32) {
    let r = work();
    (r.left.max(0), (unsafe { GetSystemMetrics(SM_CXSCREEN) } - r.right).max(0))
}

#[cfg(test)]
mod margin_tests {
    use super::{without_margin, RECT};

    #[test]
    fn a_margin_round_the_windows_is_no_bar() {
        let of = |r: RECT| (r.left, r.top, r.right, r.bottom);
        let at = |left, top, right, bottom| RECT { left, top, right, bottom };
        let screen = at(0, 0, 3840, 2160);
        // WuYou's bar below, its margin on the other sides: the icons stay where they are without it
        assert_eq!(of(without_margin(at(27, 27, 3813, 1950), screen, 40)), (0, 0, 3840, 1950));
        assert_eq!(of(without_margin(at(0, 0, 3840, 1950), screen, 40)), (0, 0, 3840, 1950));
        // a real bar at a side counts, on the second monitor too
        assert_eq!(of(without_margin(at(3920, 27, 5733, 1080), at(3840, 0, 5760, 1080), 40)), (3920, 0, 5760, 1080));
    }
}
