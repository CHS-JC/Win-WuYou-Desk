//! Windows' "Desktop Wallpaper" class (IDesktopWallpaper) while Explorer is closed. Explorer offers it only as long as it
//! runs; Windows' Settings ask it for the picture they show beside the PC's name and set a new one through it. The class is
//! announced to COM by this process and goes with it: nothing is written to the registry for it.

use super::{CloseHandle, Path, PathBuf, w, wallpaper};
use std::sync::{Mutex, mpsc};
use windows::Win32::{
    Foundation::{CLASS_E_NOAGGREGATION, COLORREF, E_FAIL, E_INVALIDARG, E_NOTIMPL, ERROR_FILE_NOT_FOUND, RECT as Rect},
    System::Com::{
        CLSCTX_LOCAL_SERVER, COINIT_MULTITHREADED, CoCreateInstance, CoInitializeEx, CoRegisterClassObject, CoRevokeClassObject, IClassFactory,
        IClassFactory_Impl, REGCLS_MULTIPLEUSE,
    },
    UI::Shell::*,
};
use windows::core::{BOOL, GUID, HRESULT, HSTRING, IUnknown, Interface, PCWSTR, PWSTR, Ref, Result as ComResult, implement};

const DESKTOP_KEY: &str = r"Control Panel\Desktop";

/// What Explorer said of each display before it went: its device path and picture, with the registry's picture of that
/// moment. Another one there means that a new picture was chosen since, for every display.
static KNOWN: Mutex<Option<(String, Vec<(String, PathBuf)>)>> = Mutex::new(None);

fn chosen() -> String { wuyou_common::reg::get_text(&format!(r"HKCU\{DESKTOP_KEY}"), "WallPaper").unwrap_or_default() }

pub(super) fn remember(displays: Vec<(String, PathBuf)>) { *KNOWN.lock().unwrap_or_else(|e| e.into_inner()) = Some((chosen(), displays)); }

/// The picture of one display (None: of all). Empty: there is none, or they differ.
fn picture(known: Option<&(String, Vec<(String, PathBuf)>)>, chosen: &str, copy: Option<PathBuf>, monitor: Option<&str>) -> PathBuf {
    if chosen.trim().is_empty() { return PathBuf::new(); } // a colour
    let there = |p: PathBuf| if p.is_file() { p } else { copy.clone().unwrap_or_default() }; // gone: Windows' own copy of it
    let displays = known.filter(|(at, _)| at == chosen).map(|(_, d)| d.as_slice()).unwrap_or_default();
    match monitor {
        Some(id) => there(displays.iter().find(|(d, _)| d.eq_ignore_ascii_case(id)).map_or_else(|| PathBuf::from(chosen), |(_, p)| p.clone())),
        None if displays.windows(2).any(|two| two[0].1 != two[1].1) => PathBuf::new(),
        None => there(displays.first().map_or_else(|| PathBuf::from(chosen), |(_, p)| p.clone())),
    }
}

/// The displays as this class names them: device path and place on the screen.
fn displays() -> Vec<(String, Rect)> {
    use windows::Win32::Graphics::Gdi::*;
    unsafe extern "system" fn each(m: HMONITOR, _: HDC, _: *mut Rect, all: windows::Win32::Foundation::LPARAM) -> BOOL {
        let mut info = MONITORINFOEXW::default();
        info.monitorInfo.cbSize = size_of::<MONITORINFOEXW>() as u32;
        let mut device = DISPLAY_DEVICEW { cb: size_of::<DISPLAY_DEVICEW>() as u32, ..Default::default() };
        const INTERFACE_NAME: u32 = 1; // EDD_GET_DEVICE_INTERFACE_NAME
        unsafe {
            if GetMonitorInfoW(m, &mut info as *mut _ as *mut MONITORINFO).as_bool() {
                let _ = EnumDisplayDevicesW(PCWSTR(info.szDevice.as_ptr()), 0, &mut device, INTERFACE_NAME);
                let name = |s: &[u16]| String::from_utf16_lossy(&s[..s.iter().position(|&c| c == 0).unwrap_or(s.len())]);
                let id = Some(name(&device.DeviceID)).filter(|s| !s.is_empty()).unwrap_or_else(|| name(&info.szDevice));
                (*(all.0 as *mut Vec<(String, Rect)>)).push((id, info.monitorInfo.rcMonitor));
            }
        }
        true.into()
    }
    let mut all: Vec<(String, Rect)> = vec![];
    unsafe { let _ = EnumDisplayMonitors(None, None, Some(each), windows::Win32::Foundation::LPARAM(&mut all as *mut _ as isize)); }
    all
}

/// WallpaperStyle and TileWallpaper of a position; the reverse of `position_of`.
fn style_of(position: DESKTOP_WALLPAPER_POSITION) -> Option<(&'static str, &'static str)> {
    Some(match position {
        DWPOS_CENTER => ("0", "0"),
        DWPOS_TILE => ("0", "1"),
        DWPOS_STRETCH => ("2", "0"),
        DWPOS_FIT => ("6", "0"),
        DWPOS_FILL => ("10", "0"),
        DWPOS_SPAN => ("22", "0"),
        _ => return None,
    })
}

fn position_of(style: &str, tile: &str) -> DESKTOP_WALLPAPER_POSITION {
    [DWPOS_CENTER, DWPOS_TILE, DWPOS_STRETCH, DWPOS_FIT, DWPOS_SPAN].into_iter().find(|p| style_of(*p) == Some((style.trim(), if tile.trim() == "1" { "1" } else { "0" }))).unwrap_or(DWPOS_FILL)
}

fn write(key: &str, name: &str, text: &str) -> bool {
    use windows_sys::Win32::System::Registry::{HKEY_CURRENT_USER, REG_SZ, RegSetKeyValueW};
    let text = w(text);
    unsafe { RegSetKeyValueW(HKEY_CURRENT_USER, w(key).as_ptr(), w(name).as_ptr(), REG_SZ, text.as_ptr() as _, (text.len() * 2) as u32) == 0 }
}

/// Windows tells every window of a new picture, the one that asked here as well, and that one waits for this answer: so on a
/// thread of its own, and not waited for longer than a moment.
fn apart(work: impl FnOnce() -> bool + Send + 'static) -> ComResult<()> {
    let (done, answer) = mpsc::channel();
    std::thread::spawn(move || { let _ = done.send(work()); });
    match answer.recv_timeout(std::time::Duration::from_secs(1)) { Ok(false) => Err(E_FAIL.into()), _ => Ok(()) }
}

fn apply(picture: &str) -> bool {
    use windows_sys::Win32::UI::WindowsAndMessaging::{SPI_SETDESKWALLPAPER, SPIF_SENDCHANGE, SPIF_UPDATEINIFILE, SystemParametersInfoW};
    unsafe { SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, w(picture).as_ptr() as _, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE) != 0 }
}

fn text(p: &PCWSTR) -> Option<String> { if p.is_null() { None } else { unsafe { p.to_string() }.ok() } }
fn give(s: &str) -> ComResult<PWSTR> { unsafe { SHStrDupW(&HSTRING::from(s)) } }

#[implement(IDesktopWallpaper)]
struct Wallpaper;

impl IDesktopWallpaper_Impl for Wallpaper_Impl {
    fn SetWallpaper(&self, monitor: &PCWSTR, file: &PCWSTR) -> ComResult<()> {
        let file = text(file).unwrap_or_default();
        if !file.is_empty() && !Path::new(&file).is_file() { return Err(HRESULT::from_win32(ERROR_FILE_NOT_FOUND.0).into()); }
        // a picture for one of several displays is Explorer's to keep
        if !monitor.is_null() && displays().len() > 1 { return Err(E_NOTIMPL.into()); }
        apart(move || apply(&file))
    }
    fn GetWallpaper(&self, monitor: &PCWSTR) -> ComResult<PWSTR> {
        let known = KNOWN.lock().unwrap_or_else(|e| e.into_inner()).clone();
        give(&picture(known.as_ref(), &chosen(), wallpaper::transcoded(), text(monitor).as_deref()).to_string_lossy())
    }
    fn GetMonitorDevicePathAt(&self, i: u32) -> ComResult<PWSTR> { displays().get(i as usize).ok_or_else(|| E_INVALIDARG.into()).and_then(|(id, _)| give(id)) }
    fn GetMonitorDevicePathCount(&self) -> ComResult<u32> { Ok(displays().len() as u32) }
    fn GetMonitorRECT(&self, monitor: &PCWSTR) -> ComResult<Rect> {
        let id = text(monitor).unwrap_or_default();
        displays().into_iter().find(|(d, _)| d.eq_ignore_ascii_case(&id)).map(|(_, r)| r).ok_or_else(|| E_INVALIDARG.into())
    }
    fn SetBackgroundColor(&self, color: COLORREF) -> ComResult<()> {
        use windows_sys::Win32::Graphics::Gdi::{COLOR_BACKGROUND, SetSysColors};
        let c = color.0;
        apart(move || write(r"Control Panel\Colors", "Background", &format!("{} {} {}", c & 255, c >> 8 & 255, c >> 16 & 255)) && unsafe { SetSysColors(1, &COLOR_BACKGROUND, &c) != 0 })
    }
    fn GetBackgroundColor(&self) -> ComResult<COLORREF> { Ok(COLORREF(unsafe { windows_sys::Win32::Graphics::Gdi::GetSysColor(windows_sys::Win32::Graphics::Gdi::COLOR_BACKGROUND) })) }
    fn SetPosition(&self, position: DESKTOP_WALLPAPER_POSITION) -> ComResult<()> {
        let Some((style, tile)) = style_of(position) else { return Err(E_INVALIDARG.into()) };
        apart(move || write(DESKTOP_KEY, "WallpaperStyle", style) && write(DESKTOP_KEY, "TileWallpaper", tile) && apply(&chosen()))
    }
    fn GetPosition(&self) -> ComResult<DESKTOP_WALLPAPER_POSITION> {
        let value = |name| wuyou_common::reg::get_text(&format!(r"HKCU\{DESKTOP_KEY}"), name).unwrap_or_default();
        Ok(position_of(&value("WallpaperStyle"), &value("TileWallpaper")))
    }
    // A slide show is Explorer's: it rests meanwhile and is left as it is.
    fn SetSlideshow(&self, _: Ref<IShellItemArray>) -> ComResult<()> { Err(E_NOTIMPL.into()) }
    fn GetSlideshow(&self) -> ComResult<IShellItemArray> { Err(E_FAIL.into()) }
    fn SetSlideshowOptions(&self, _: DESKTOP_SLIDESHOW_OPTIONS, _: u32) -> ComResult<()> { Err(E_NOTIMPL.into()) }
    fn GetSlideshowOptions(&self, options: *mut DESKTOP_SLIDESHOW_OPTIONS, tick: *mut u32) -> ComResult<()> {
        if options.is_null() || tick.is_null() { return Err(E_INVALIDARG.into()); }
        unsafe { *options = DESKTOP_SLIDESHOW_OPTIONS(0); *tick = 30 * 60 * 1000; }
        Ok(())
    }
    fn AdvanceSlideshow(&self, _: &PCWSTR, _: DESKTOP_SLIDESHOW_DIRECTION) -> ComResult<()> { Err(E_NOTIMPL.into()) }
    fn GetStatus(&self) -> ComResult<DESKTOP_SLIDESHOW_STATE> { Ok(DSS_ENABLED) }
    fn Enable(&self, on: BOOL) -> ComResult<()> { if on.as_bool() { Ok(()) } else { Err(E_NOTIMPL.into()) } }
}

#[implement(IClassFactory)]
struct Factory;

impl IClassFactory_Impl for Factory_Impl {
    fn CreateInstance(&self, outer: Ref<IUnknown>, iid: *const GUID, object: *mut *mut core::ffi::c_void) -> ComResult<()> {
        if !outer.is_null() { return Err(CLASS_E_NOAGGREGATION.into()); }
        let made: IDesktopWallpaper = Wallpaper.into();
        unsafe { made.query(iid, object).ok() }
    }
    fn LockServer(&self, _: BOOL) -> ComResult<()> { Ok(()) } // it lives as long as the desktop
}

/// Explorer is the shell: the class is its own.
fn explorer_is_shell() -> bool {
    use windows_sys::Win32::UI::WindowsAndMessaging::{GetShellWindow, GetWindowThreadProcessId};
    let mut pid = 0;
    let shell = unsafe { GetShellWindow() };
    if shell.is_null() || unsafe { GetWindowThreadProcessId(shell, &mut pid) } == 0 { return false; }
    use windows_sys::Win32::System::Threading::{OpenProcess, PROCESS_QUERY_LIMITED_INFORMATION, QueryFullProcessImageNameW};
    unsafe {
        let process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, pid);
        if process.is_null() { return false; }
        let (mut name, mut len) = ([0u16; 1024], 1024);
        let ok = QueryFullProcessImageNameW(process, 0, name.as_mut_ptr(), &mut len) != 0;
        CloseHandle(process);
        ok && String::from_utf16_lossy(&name[..len as usize]).to_lowercase().ends_with(r"\explorer.exe")
    }
}

static STOP: Mutex<Option<mpsc::Sender<()>>> = Mutex::new(None);

/// The desktop goes; a copy that still runs may keep the process, and Explorer offers the class itself again.
pub(super) fn stop() { STOP.lock().unwrap_or_else(|e| e.into_inner()).take(); }

/// Offers the class while nobody else does, until `stop`.
pub(super) fn start() {
    let (stop, stopped) = mpsc::channel::<()>();
    *STOP.lock().unwrap_or_else(|e| e.into_inner()) = Some(stop);
    std::thread::spawn(move || unsafe {
        if CoInitializeEx(None, COINIT_MULTITHREADED).is_err() { return; }
        let mut offered = None;
        loop {
            let explorers = explorer_is_shell();
            if explorers {
                if let Some(cookie) = offered.take() { let _ = CoRevokeClassObject(cookie); }
            } else if offered.is_none() && CoCreateInstance::<_, IDesktopWallpaper>(&DesktopWallpaper, None, CLSCTX_LOCAL_SERVER).is_err() {
                let factory: IClassFactory = Factory.into();
                offered = CoRegisterClassObject(&DesktopWallpaper, &factory, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE).ok();
            }
            // quick while Explorer is about to go, for Settings may be opened right after
            let pause = std::time::Duration::from_secs(if explorers { 2 } else { 15 });
            if stopped.recv_timeout(pause) != Err(mpsc::RecvTimeoutError::Timeout) { break; }
        }
        if let Some(cookie) = offered { let _ = CoRevokeClassObject(cookie); }
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    #[test]
    fn positions_go_both_ways() {
        for p in [DWPOS_CENTER, DWPOS_TILE, DWPOS_STRETCH, DWPOS_FIT, DWPOS_FILL, DWPOS_SPAN] {
            let (style, tile) = style_of(p).unwrap();
            assert_eq!(position_of(style, tile), p);
        }
        assert_eq!(position_of("", ""), DWPOS_FILL);
        assert!(style_of(DESKTOP_WALLPAPER_POSITION(9)).is_none());
    }

    #[test]
    fn each_display_keeps_its_picture_until_a_new_one_is_chosen() {
        let dir = std::env::temp_dir().join(format!("wuyou-wallpaper-{}", std::process::id()));
        fs::create_dir_all(&dir).unwrap();
        let file = |n: &str| { let p = dir.join(n); fs::write(&p, "x").unwrap(); p };
        let (a, b, copy) = (file("a.jpg"), file("b.jpg"), file("copy"));
        let at = a.to_string_lossy().into_owned();
        let known = (at.clone(), vec![("ONE".to_string(), a.clone()), ("TWO".to_string(), b.clone())]);
        let ask = |chosen: &str, monitor| picture(Some(&known), chosen, Some(copy.clone()), monitor);
        assert_eq!((ask(&at, Some("one")), ask(&at, Some("TWO")), ask(&at, Some("new"))), (a.clone(), b.clone(), a.clone()));
        assert_eq!(ask(&at, None), PathBuf::new()); // they differ
        let new = b.to_string_lossy().into_owned();
        assert_eq!((ask(&new, Some("one")), ask(&new, None)), (b.clone(), b.clone())); // another one was chosen since
        assert_eq!(ask("", Some("one")), PathBuf::new()); // a colour
        assert_eq!(ask(r"C:\gone.jpg", None), copy); // Windows' own copy
        let _ = fs::remove_dir_all(&dir);
    }

    /// As Settings ask, without another process between.
    #[test]
    fn a_program_that_asks_gets_displays_and_picture() {
        unsafe {
            let factory: IClassFactory = Factory.into();
            let desk: IDesktopWallpaper = factory.CreateInstance(None).unwrap();
            let known = displays();
            assert_eq!(desk.GetMonitorDevicePathCount().unwrap() as usize, known.len());
            assert!(desk.GetMonitorDevicePathAt(known.len() as u32).is_err());
            if let Some((id, area)) = known.first() {
                assert_eq!(desk.GetMonitorDevicePathAt(0).unwrap().to_string().unwrap(), *id);
                assert_eq!(desk.GetMonitorRECT(&HSTRING::from(id)).unwrap(), *area);
                assert!(desk.GetWallpaper(&HSTRING::from(id)).is_ok());
            }
            assert!(desk.GetWallpaper(PCWSTR::null()).is_ok() && desk.GetPosition().is_ok() && desk.GetBackgroundColor().is_ok());
            assert_eq!(desk.GetStatus().unwrap(), DSS_ENABLED);
            assert!(factory.CreateInstance::<_, IShellItemArray>(None).is_err());
        }
    }
}
