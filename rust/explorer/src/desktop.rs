//! The desktop's window: icon size, the Recycle Bin's icon, the menu, and how it ends.

use super::*;
use std::sync::atomic::AtomicIsize;

thread_local! {
    pub(super) static DESK_IL: std::cell::Cell<isize> = const { std::cell::Cell::new(0) };
    pub(super) static DESK_FONT: std::cell::Cell<isize> = const { std::cell::Cell::new(0) };
    pub(super) static DESK_ICON_MAP: std::cell::RefCell<std::collections::HashMap<i32, i32>> = std::cell::RefCell::new(std::collections::HashMap::new());
}

/// Explorer's own switches for the desktop: read, never written. They count until the user picks something here.
const EXPLORER: &str = r"HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer";

type BinStamp = Vec<(String, Option<std::time::SystemTime>)>;

fn bin_query_needed(last: Option<&BinStamp>, now: &BinStamp, known: bool) -> bool {
    !known || last.map(Vec::as_slice) != Some(now.as_slice())
}

/// Write times of each local drive's user `$Recycle.Bin\<sid>` folder; no handle is kept open (safe for eject).
fn bin_stamp(sid: &str) -> BinStamp {
    recycle::drives()
        .into_iter()
        .map(|root| {
            let mtime = fs::metadata(format!(r"{root}$Recycle.Bin\{sid}")).and_then(|m| m.modified()).ok();
            (root, mtime)
        })
        .collect()
}

fn wake_bin_worker() {
    use std::sync::{OnceLock, mpsc::{SyncSender, sync_channel}};
    static BIN_TX: OnceLock<SyncSender<()>> = OnceLock::new();
    let tx = BIN_TX.get_or_init(|| {
        let (tx, rx) = sync_channel::<()>(1);
        std::thread::spawn(move || {
            use windows_sys::Win32::UI::Shell::{SHQUERYRBINFO, SHQueryRecycleBinW};
            let sid = recycle::user_sid();
            let mut last: Option<BinStamp> = None;
            while rx.recv().is_ok() {
                let stamp = sid.as_deref().map(bin_stamp);
                let known = BIN_FULL.load(Relaxed) != 0;
                if let Some(now) = stamp.as_ref() {
                    if !bin_query_needed(last.as_ref(), now, known) { continue; }
                }
                let mut q = SHQUERYRBINFO { cbSize: size_of::<SHQUERYRBINFO>() as u32, i64Size: 0, i64NumItems: 0 };
                if unsafe { SHQueryRecycleBinW(ptr::null(), &mut q) } >= 0 {
                    BIN_FULL.store(if q.i64NumItems > 0 { 2 } else { 1 }, Relaxed);
                    last = stamp;
                }
            }
        });
        tx
    });
    let _ = tx.try_send(());
}

/// The desktop's 2 s timer: the bin icon turns empty / full when its contents change, whoever emptied or filled it.
pub(super) fn follow_bin(list: HWND) {
    if bin_hidden() { return; }
    wake_bin_worker();
    let now = BIN_FULL.load(Relaxed);
    if now == 0 || BIN_SHOWN.replace(now) == now { return; }
    let i = ST.with_borrow_mut(|st| st.rows.iter_mut().position(|r| r.name == BIN).inspect(|&i| st.rows[i].icon = -1));
    if let Some(i) = i {
        put(list, LVM_REDRAWITEMS, i, i as isize);
        unsafe { desk_alpha::request_render(list) };
    }
}

/// The desktop follows its folders without F5 (#286).
pub(super) fn watch_desktop(hw: isize) {
    use windows_sys::Win32::Storage::FileSystem::*;
    use windows_sys::Win32::System::Threading::{INFINITE, WaitForSingleObject};
    for dir in sh::desktop_dirs() {
        std::thread::spawn(move || unsafe {
            let c = FindFirstChangeNotificationW(w(&dir.to_string_lossy()).as_ptr(), 0, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME);
            if c == INVALID_HANDLE_VALUE { return; }
            while WaitForSingleObject(c, INFINITE) == 0 {
                PostMessageW(hw as HWND, WM_DESKCHANGED, 0, 0);
                if FindNextChangeNotification(c) == 0 { break; }
            }
        });
    }
}

/// A switch of ours as it was last set, or what Explorer has for it while it was never touched here.
fn switch(file: &str, explorer: impl FnOnce() -> bool) -> bool {
    match fs::read_to_string(setting_file(file)) {
        Ok(s) => s.trim() == "1",
        Err(_) => explorer(),
    }
}

fn save_setting(file: &str, value: &str) {
    let file = setting_file(file);
    if let Some(dir) = file.parent() { let _ = fs::create_dir_all(dir); }
    let _ = fs::write(file, value);
}

/// "Hide Recycle Bin on the desktop" (#1073).
pub(super) fn bin_hidden() -> bool {
    switch("desktop-bin-hidden.txt", || {
        wuyou_common::reg::get_dword(&format!(r"{EXPLORER}\HideDesktopIcons\NewStartPanel"), BIN.trim_start_matches(':')).unwrap_or(0) != 0
    })
}

/// The desktop sizes, smallest first: the "Desktop size" menu and Ctrl+wheel step through them.
pub(super) const DESKTOP_SIZES: [u32; 4] = [75, 85, 100, 125];

/// The size closest to an icon edge of Explorer's desktop, in logical pixels.
fn size_for_icon(px: u32) -> u32 {
    DESKTOP_SIZES.into_iter().min_by_key(|&s| (desk_metrics::desktop_metrics(s).0 - px.min(256) as i32).abs()).unwrap_or(100)
}

pub(super) fn desktop_scale() -> u32 {
    fs::read_to_string(setting_file("desktop-size.txt")).ok().and_then(|s| s.trim().parse::<u32>().ok())
        .filter(|v| DESKTOP_SIZES.contains(v))
        .unwrap_or_else(|| wuyou_common::reg::get_dword(r"HKCU\Software\Microsoft\Windows\Shell\Bags\1\Desktop", "IconSize").map_or(100, size_for_icon))
}

/// The next desktop size up or down from `size`, staying at the ends.
pub(super) fn desktop_size_step(size: u32, bigger: bool) -> u32 {
    let i = DESKTOP_SIZES.iter().position(|&s| s == size).unwrap_or(2);
    DESKTOP_SIZES[if bigger { (i + 1).min(DESKTOP_SIZES.len() - 1) } else { i.saturating_sub(1) }]
}

/// Saves the desktop size and resizes icons, labels and grid; a reload after it maps the saved positions to the new grid.
pub(super) fn set_desktop_scale(size: u32) {
    save_setting("desktop-size.txt", &size.to_string());
    unsafe { apply_icon_size(ST.with_borrow(|st| st.list)) };
}

/// Fit one more usable row when the remaining desktop height is nearly a full icon cell.
pub(super) fn desktop_row_spacing(height: i32, desired: i32) -> i32 {
    if height <= 0 || desired <= 0 { return desired; }
    let rows = (height + desired - 1) / desired;
    let fitted = height / rows;
    if fitted * 5 >= desired * 4 { fitted } else { desired }
}

pub(super) fn set_desktop_spacing(list: HWND) -> bool {
    let (_, cx, desired_cy) = desk_metrics::desktop_metrics(desktop_scale());
    // the list spans every monitor (#125): rows are fitted to the primary monitor's free height, where desk::Grid starts
    let height = (unsafe { GetSystemMetrics(SM_CYSCREEN) }) - desk_top() - desk_bottom();
    let cy = desktop_row_spacing(height, ui::sc(desired_cy));
    let want = ((cy as isize) << 16) | ui::sc(cx) as isize;
    if put(list, LVM_GETITEMSPACING, 0, 0) == want { return false; }
    put(list, LVM_SETICONSPACING, 0, want);
    true
}

/// Resize an icon from the high-DPI shell list (SHIL_EXTRALARGE / SHIL_JUMBO) into the desktop's image list.
#[allow(unsafe_op_in_unsafe_fn)]
pub(super) unsafe fn desktop_icon(system_index: i32) -> i32 {
    if system_index < 0 { return I_IMAGENONE; }
    if let Some(index) = DESK_ICON_MAP.with_borrow(|map| map.get(&system_index).copied()) { return index; }
    let px = ui::sc(desk_metrics::desktop_metrics(desktop_scale()).0).max(1);
    let mut icon = desk_icons::build_hd_hicon(system_index, px);
    if icon.is_null() {
        let mut fi: SHFILEINFOW = std::mem::zeroed();
        let source = SHGetFileInfoW(w("C:\\").as_ptr(), 0, &mut fi, size_of::<SHFILEINFOW>() as u32, SHGFI_SYSICONINDEX | SHGFI_LARGEICON);
        let raw = ImageList_GetIcon(source as _, system_index, ILD_NORMAL);
        if raw.is_null() { return I_IMAGENONE; }
        let resized = CopyImage(raw as _, IMAGE_ICON, px, px, 0) as HICON;
        if !resized.is_null() { DestroyIcon(raw); icon = resized; } else { icon = raw; }
    }
    let index = ImageList_ReplaceIcon(DESK_IL.get() as _, -1, icon);
    DestroyIcon(icon);
    if index >= 0 { DESK_ICON_MAP.with_borrow_mut(|map| { map.insert(system_index, index); }); }
    index
}

/// Change desktop icons, labels, and grid spacing together. The regular file manager keeps its own scale.
#[allow(unsafe_op_in_unsafe_fn)]
pub(super) unsafe fn apply_icon_size(list: HWND) {
    let px = ui::sc(desk_metrics::desktop_metrics(desktop_scale()).0).max(1);
    desk_icons::clear_cache(px);
    crate::desk_thumbs::reset(); // pictures were made for the old icon size
    desk_alpha::clear_label_cache();
    let il = ImageList_Create(px, px, ILC_COLOR32 | ILC_MASK, 64, 64);
    if il == 0 { return; }
    let old = DESK_IL.replace(il as isize);
    DESK_ICON_MAP.with_borrow_mut(|map| map.clear());
    put(list, LVM_SETIMAGELIST, LVSIL_NORMAL as usize, il as isize);
    if old != 0 { ImageList_Destroy(old as _); }
    set_desktop_spacing(list);
    let font = windows_sys::Win32::Graphics::Gdi::CreateFontW(-ui::sc(12), 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 4, 0, w(ui::ui_face()).as_ptr());
    put(list, WM_SETFONT, font as usize, 1);
    let old_font = DESK_FONT.replace(font as isize);
    if old_font != 0 { windows_sys::Win32::Graphics::Gdi::DeleteObject(old_font as _); }
    desk_alpha::request_render(list);
}

pub(super) fn icons_hidden() -> bool {
    switch("desktop-icons-hidden.txt", || wuyou_common::reg::get_dword(&format!(r"{EXPLORER}\Advanced"), "HideIcons").unwrap_or(0) != 0)
}

pub(super) fn set_icons_hidden(hide: bool) {
    save_setting("desktop-icons-hidden.txt", if hide { "1" } else { "0" });
    let list = ST.with_borrow(|st| st.list);
    unsafe {
        if !hide { place_desk_list(list); }
        ShowWindow(list, if hide { SW_HIDE } else { SW_SHOW });
        desk::check_live(GetParent(list), list);
        if !hide { desk_alpha::request_render(list); }
    }
}

/// Right click on empty space of the desktop.
#[allow(unsafe_op_in_unsafe_fn)]
pub(super) unsafe fn menu(h: HWND, at: Option<POINT>) {
    let m = CreatePopupMenu();
    let choices = common_rows(m);
    menu::sep(m);
    let sort = CreatePopupMenu();
    menu::item(sort, 8, "\u{E8D2}", t!("Упорядочить значки по имени", "Sort icons by name", ja: "名前順にアイコンを並べ替え", pt: "Classificar ícones por nome", zh: "按名称排列图标", es: "Ordenar íconos por nombre", de: "Symbole nach Name sortieren", fr: "Trier les icônes par nom", tr: "Simgeleri ada göre sırala", tw: "依名稱排列圖示", uk: "Упорядкувати значки за назвою"), false);
    menu::item(sort, 9, "\u{E787}", t!("Упорядочить значки по дате", "Sort icons by date", ja: "日付順にアイコンを並べ替え", pt: "Classificar ícones por data", zh: "按日期排列图标", es: "Ordenar íconos por fecha", de: "Symbole nach Datum sortieren", fr: "Trier les icônes par date", tr: "Simgeleri tarihe göre sırala", tw: "依日期排列圖示", uk: "Упорядкувати значки за датою"), false);
    menu::item(sort, 10, "\u{E9D9}", t!("Упорядочить значки по размеру", "Sort icons by size", ja: "サイズ順にアイコンを並べ替え", pt: "Classificar ícones por tamanho", zh: "按大小排列图标", es: "Ordenar íconos por tamaño", de: "Symbole nach Größe sortieren", fr: "Trier les icônes par taille", tr: "Simgeleri boyuta göre sırala", tw: "依大小排列圖示", uk: "Упорядкувати значки за розміром"), false);
    menu::submenu(m, "\u{E8CB}", t!("Сортировка", "Sort by", ja: "並べ替え", pt: "Classificar por", zh: "排序方式", es: "Ordenar por", de: "Sortieren nach", fr: "Trier par", tr: "Sırala", tw: "排序方式", uk: "Сортування"), sort);
    let view = CreatePopupMenu();
    let sizes = CreatePopupMenu();
    // Explorer's three names, plus the step between that only we have
    for (id, size, name) in [(43usize, 125, Some(viewmode::large_label())), (42, 100, Some(viewmode::medium_label())), (41, 85, None), (40, 75, Some(viewmode::small_label()))] {
        menu::item(sizes, id, "\u{E8A9}", &name.map_or_else(|| format!("{size}%"), |n| format!("{n} ({size}%)")), desktop_scale() == size);
    }
    menu::submenu(view, "\u{E8A9}", t!("Размер значков рабочего стола", "Desktop icon size", ja: "デスクトップ アイコンのサイズ", pt: "Tamanho dos ícones da área de trabalho", zh: "桌面图标大小", es: "Tamaño de los iconos del escritorio", de: "Größe der Desktopsymbole", fr: "Taille des icônes du bureau", tr: "Masaüstü simge boyutu", tw: "桌面圖示大小", uk: "Розмір значків робочого стола"), sizes);
    menu::item(view, 11, "\u{E80A}", t!("Выровнять значки", "Arrange icons", ja: "アイコンの整列", pt: "Alinhar ícones", zh: "排列图标", es: "Organizar íconos", de: "Symbole anordnen", fr: "Organiser les icônes", tr: "Simgeleri düzenle", tw: "排列圖示", uk: "Упорядкувати значки"), false);
    let lbl = if icons_hidden() { t!("Показать значки рабочего стола", "Show desktop icons", ja: "デスクトップ アイコンを表示", pt: "Mostrar ícones da área de trabalho", zh: "显示桌面图标", es: "Mostrar íconos del escritorio", de: "Desktopsymbole anzeigen", fr: "Afficher les icônes du bureau", tr: "Masaüstü simgelerini göster", tw: "顯示桌面圖示", uk: "Показувати значки робочого стола") } else { t!("Скрыть значки рабочего стола", "Hide desktop icons", ja: "デスクトップ アイコンを非表示", pt: "Ocultar ícones da área de trabalho", zh: "隐藏桌面图标", es: "Ocultar íconos del escritorio", de: "Desktopsymbole ausblenden", fr: "Masquer les icônes du bureau", tr: "Masaüstü simgelerini gizle", tw: "隱藏桌面圖示", uk: "Приховати значки робочого стола") };
    menu::item(view, 7, "\u{E7B3}", lbl, false);
    menu::item(view, 45, "\u{E74D}", t!("Показать корзину", "Show Recycle Bin", ja: "ごみ箱を表示", pt: "Mostrar Lixeira", zh: "显示回收站", es: "Mostrar Papelera de reciclaje", de: "Papierkorb anzeigen", fr: "Afficher la Corbeille", tr: "Geri Dönüşüm Kutusu'nu göster", tw: "顯示資源回收筒", ko: "휴지통 표시", uk: "Показати Кошик"), !bin_hidden());
    menu::submenu(m, "\u{E890}", t!("Просмотр", "View", ja: "表示", pt: "Exibir", zh: "查看", es: "Ver", de: "Ansicht", fr: "Affichage", tr: "Görünüm", tw: "檢視", uk: "Перегляд"), view);
    menu::sep(m);
    menu::item(m, 4, "\u{E72C}", t!("Обновить", "Refresh", ja: "最新の情報に更新", pt: "Atualizar", zh: "刷新", es: "Actualizar", de: "Aktualisieren", fr: "Actualiser", tr: "Yenile", tw: "重新整理", uk: "Оновити"), false);
    menu::item(m, 5, "\u{E946}", t!("Свойства", "Properties", ja: "プロパティ", pt: "Propriedades", zh: "属性", es: "Propiedades", de: "Eigenschaften", fr: "Propriétés", tr: "Özellikler", tw: "內容", uk: "Властивості"), false);
    menu::sep(m);
    menu::item(m, 35, "\u{E7F4}", t!("Параметры экрана", "Display settings", ja: "ディスプレイ設定", pt: "Configurações de exibição", zh: "显示设置", es: "Configuración de pantalla", de: "Anzeigeeinstellungen", fr: "Paramètres d’affichage", tr: "Ekran ayarları", tw: "顯示設定", uk: "Параметри екрана"), false);
    menu::item(m, 36, "\u{E771}", t!("Персонализация", "Personalize", ja: "個人用設定", pt: "Personalizar", zh: "个性化", es: "Personalizar", de: "Anpassen", fr: "Personnaliser", tr: "Kişiselleştir", tw: "個人化", uk: "Персоналізація"), false);
    let id = menu::track_at(h, m, at);
    let dir = cur_dir();
    if choices.run(h, id) || common_run(h, id, &dir) { return; }
    match id {
        7 => return set_icons_hidden(!icons_hidden()), // the list is still filled: no reload (#267)
        8..=11 => { // the saved cells are dropped: reload lays every icon out again, down the columns in sort order
            let list = ST.with_borrow(|st| st.list);
            let before = desk::snapshot(list).0;
            desk::forget_positions();
            if id != 11 { SORT_COL.store([0, 1, 3][id as usize - 8], Relaxed); SORT_ASC.store(true, Relaxed); }
            reload(h);
            return undo::record_layout(before, desk::snapshot(list).0);
        }
        35 => return open_settings(h, "ms-settings:display"),
        36 => return open_settings(h, "ms-settings:personalization"),
        40..=43 => set_desktop_scale(DESKTOP_SIZES[id as usize - 40]), // keep saved icon positions, mapped to the new grid
        45 => save_setting("desktop-bin-hidden.txt", if bin_hidden() { "0" } else { "1" }), // the reload adds or removes the row
        _ => {}
    }
    if id != 0 { reload(h); }
}

/// WuYou opens it while Explorer is closed: it sees to the shell that Settings needs, and to Settings being seen.
fn open_settings(h: HWND, uri: &str) {
    use windows_sys::Win32::UI::Shell::ShellExecuteW;
    const WINDOWS_SETTINGS: u32 = 0x8000 + 35; // WM_WINDOWS_SETTINGS, native/core/host_messages.h
    let host = unsafe { FindWindowW(w("WuYouCoreHost").as_ptr(), ptr::null()) };
    let page = if uri.ends_with("display") { 1 } else { 2 };
    if !host.is_null() && unsafe { PostMessageW(host, WINDOWS_SETTINGS, page, 0) } != 0 { return; }
    let r = unsafe { ShellExecuteW(h, w("open").as_ptr(), w(uri).as_ptr(), ptr::null(), ptr::null(), SW_SHOWNORMAL) } as isize;
    if r <= 32 { warn(h, &std::io::Error::last_os_error().to_string()); }
}

// ---------- one desktop, and its end ----------

/// The window's title; its class is Explorer's ("Progman"), so that wallpaper apps and WuYou itself find it.
pub(super) const TITLE: &str = "WuYou desktop";

/// WuYou asks the desktop to go. A registered message, so nothing else can mean something different by its number.
pub(super) fn quit_msg() -> u32 {
    static MSG: std::sync::OnceLock<u32> = std::sync::OnceLock::new();
    *MSG.get_or_init(|| unsafe { RegisterWindowMessageW(w("WuYou.Desktop.Quit").as_ptr()) })
}

static OWNER: AtomicIsize = AtomicIsize::new(0); // the mutex of the one desktop

/// False when another desktop of ours is up already. `FindWindowW` alone would race while that one still starts.
pub(super) fn claim() -> bool {
    let Some(mutex) = claim_named(r"Local\WuYou-Files-Desktop") else { return false };
    if !unsafe { FindWindowW(w("Progman").as_ptr(), w(TITLE).as_ptr()) }.is_null() {
        release(mutex);
        return false;
    }
    OWNER.store(mutex, Relaxed);
    true
}

fn release(mutex: isize) { unsafe { CloseHandle(mutex as HANDLE) }; }

fn claim_named(name: &str) -> Option<isize> {
    use windows_sys::Win32::System::Threading::CreateMutexW;
    unsafe {
        let mutex = CreateMutexW(ptr::null(), 0, w(name).as_ptr());
        let err = GetLastError();
        if mutex.is_null() { return None; } // access denied: an elevated desktop has it
        if err == ERROR_ALREADY_EXISTS {
            CloseHandle(mutex);
            return None;
        }
        Some(mutex as isize)
    }
}

/// The desktop goes with the WuYou that started it: `pid` is that process.
pub(super) fn follow_owner(h: HWND, pid: u32) {
    use windows_sys::Win32::System::Threading::{INFINITE, OpenProcess, PROCESS_SYNCHRONIZE, WaitForSingleObject};
    let (h, msg) = (h as isize, quit_msg());
    std::thread::spawn(move || unsafe {
        let owner = OpenProcess(PROCESS_SYNCHRONIZE, 0, pid);
        if !owner.is_null() {
            WaitForSingleObject(owner, INFINITE);
            CloseHandle(owner);
        }
        PostMessageW(h as HWND, msg, 0, 0);
    });
}

/// Windows keeps the shell's desktop under every window; ours is an ordinary one at the bottom. A window that is minimized
/// goes under it, and one brought back without being activated stays there, up but behind the wallpaper.
pub(super) fn sink(h: HWND) {
    unsafe { SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER) };
}

static SUNK: AtomicIsize = AtomicIsize::new(0); // the desktop's window, for the hook

pub(super) fn stay_below(h: HWND) {
    use windows_sys::Win32::UI::Accessibility::{HWINEVENTHOOK, SetWinEventHook};
    unsafe extern "system" fn moved(_: HWINEVENTHOOK, _: u32, _: HWND, object: i32, _: i32, _: u32, _: u32) {
        let h = SUNK.load(Relaxed);
        if object == OBJID_WINDOW && h != 0 { sink(h as HWND); }
    }
    SUNK.store(h as isize, Relaxed);
    let flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    unsafe { SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, ptr::null_mut(), Some(moved), 0, 0, flags) };
}

pub(super) const QUIT_TIMER: usize = 15;

/// Takes the desktop off the screen at once. Explorer only becomes the shell again when no "Progman" is there, and a
/// window under HWND_MESSAGE is not found by its class; a copy or move that still runs keeps its window and finishes.
pub(super) fn quit(h: HWND) {
    let mutex = OWNER.swap(0, Relaxed);
    if mutex == 0 { return; } // already going
    wallpaper_service::stop();
    release(mutex);
    unsafe {
        ShowWindow(h, SW_HIDE);
        SetParent(h, HWND_MESSAGE);
        SetTimer(h, QUIT_TIMER, 100, None);
    }
}

pub(super) fn quit_when_idle(h: HWND) {
    if jobs::busy() || moving() || desk::dragging() { return; }
    unsafe { KillTimer(h, QUIT_TIMER); DestroyWindow(h); }
}

#[cfg(test)]
mod tests {
    use super::{bin_query_needed, claim_named, release};
    use std::time::{Duration, UNIX_EPOCH};

    #[test]
    fn bin_query_needed_only_when_unknown_or_stamp_changes() {
        let t1 = UNIX_EPOCH + Duration::from_secs(10);
        let t2 = UNIX_EPOCH + Duration::from_secs(20);
        let s1 = vec![("C:\\".to_string(), Some(t1))];
        let s2 = vec![("C:\\".to_string(), Some(t2))];
        let s_drive = vec![("C:\\".to_string(), Some(t1)), ("D:\\".to_string(), None)];
        let s_none = vec![("C:\\".to_string(), None)];
        assert!(bin_query_needed(None, &s1, false));
        assert!(bin_query_needed(Some(&s1), &s1, false));
        assert!(!bin_query_needed(Some(&s1), &s1, true));
        assert!(bin_query_needed(Some(&s1), &s2, true));
        assert!(bin_query_needed(Some(&s1), &s_drive, true));
        assert!(bin_query_needed(Some(&s_none), &s1, true));
    }

    #[test]
    fn explorers_icon_size_picks_the_nearest_of_ours() {
        assert_eq!(super::size_for_icon(32), 75);
        assert_eq!(super::size_for_icon(48), 100);
        assert_eq!(super::size_for_icon(96), 125);
        assert_eq!(super::size_for_icon(u32::MAX), 125);
    }

    #[test]
    fn desktop_mutex_allows_only_one_owner_until_dropped() {
        let name = format!(r"Local\WuYou-Files-Desktop-Test-{}", std::process::id());
        let first = claim_named(&name).expect("first desktop claim should succeed");
        assert!(claim_named(&name).is_none(), "second desktop claim must be rejected while first lives");
        release(first);
        assert!(claim_named(&name).is_some(), "desktop claim should succeed again after release");
    }
}
