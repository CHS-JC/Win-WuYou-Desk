//! `--pick`: the window as another program's open or save dialog. WuYouDialogs.dll (native/dialogs), which that program has
//! loaded in place of Windows' own, writes what it wants to stdin and reads what was chosen from stdout. Nothing written:
//! the program shows Windows' dialog instead.
#![allow(unsafe_op_in_unsafe_fn)]
use super::*;
use super::ui::{pal, sc, ui_face};
use std::{cell::Cell, io::{Read, Write}, sync::OnceLock};
use windows_sys::Win32::{
    Graphics::Gdi::*,
    UI::Input::KeyboardAndMouse::{EnableWindow, TME_LEAVE, TRACKMOUSEEVENT, TrackMouseEvent, VK_DOWN, VK_ESCAPE, VK_F4, VK_RETURN, VK_SHIFT, VK_TAB},
};

// FILEOPENDIALOGOPTIONS
const OVERWRITE_PROMPT: u32 = 0x2;
const PICK_FOLDERS: u32 = 0x20;
const NO_VALIDATE: u32 = 0x100;
const MULTI: u32 = 0x200;
const FILE_MUST_EXIST: u32 = 0x1000;
const CREATE_PROMPT: u32 = 0x2000;
const KEEP_LINKS: u32 = 0x10_0000;
const SHOW_HIDDEN_FILES: u32 = 0x1000_0000;

const WM_CHOSEN: u32 = WM_APP + 1; // to the panel: the list's selection changed
const WM_MOUSELEAVE: u32 = 0x02A3;
const TYPE: isize = 11; // the buttons' ids
const OK: isize = 12;
const CANCEL: isize = 13;

#[derive(Default, Debug, PartialEq)]
struct Want {
    save: bool,
    owner: isize,
    pid: u32, // the program's process
    options: u32,
    title: String,
    ok: String,
    label: String,
    name: String,
    ext: String,
    folder: String,
    default_folder: String,
    app: String,
    types: Vec<(String, String)>, // name, patterns
    index: usize,                 // into types
}

static WANT: OnceLock<Want> = OnceLock::new();
static INDEX: AtomicUsize = AtomicUsize::new(0); // the type chosen
static PENDING: AtomicBool = AtomicBool::new(false); // a WM_CHOSEN is on its way

thread_local! {
    static PANEL: Cell<HWND> = const { Cell::new(ptr::null_mut()) };
    static EDIT: Cell<HWND> = const { Cell::new(ptr::null_mut()) };
    static HOT: Cell<isize> = const { Cell::new(0) };
    static FONT: Cell<(i32, isize)> = const { Cell::new((0, 0)) }; // for this size of the interface
    static BRUSH: Cell<(u32, isize)> = const { Cell::new((0, 0)) };
    /// What the list's selection put into the name box, and the files it stands for (search hits lie in other folders).
    static FROM_LIST: RefCell<(String, Vec<PathBuf>)> = const { RefCell::new((String::new(), Vec::new())) };
}

// ---------- pure parts ----------

fn parse(text: &str) -> Option<Want> {
    let mut v = Want::default();
    let mut mode = false;
    for item in text.split('\0').take_while(|i| !i.is_empty()) {
        let (key, value) = item.split_once('=')?;
        let value = value.to_string();
        match key {
            "mode" => { mode = true; v.save = value == "save"; }
            "owner" => v.owner = value.parse::<usize>().ok()? as isize,
            "pid" => v.pid = value.parse().ok()?,
            "options" => v.options = value.parse().ok()?,
            "title" => v.title = value,
            "ok" => v.ok = value,
            "label" => v.label = value,
            "name" => v.name = value,
            "ext" => v.ext = value.trim_start_matches('.').to_string(),
            "folder" => v.folder = value,
            "default" => v.default_folder = value,
            "app" => v.app = value,
            "type" => v.types.push((value, "*.*".into())),
            "patterns" => if let Some(t) = v.types.last_mut() { t.1 = value },
            "index" => v.index = value.parse::<usize>().ok()?.saturating_sub(1),
            _ => {}
        }
    }
    if v.index >= v.types.len() { v.index = 0; }
    // a program that gives a whole path as the name
    let whole = PathBuf::from(&v.name);
    if let (true, Some(dir), Some(name)) = (whole.is_absolute(), whole.parent(), whole.file_name()) {
        if v.folder.is_empty() { v.folder = dir.to_string_lossy().into_owned(); }
        v.name = name.to_string_lossy().into_owned();
    }
    mode.then_some(v)
}

fn reply(paths: &[PathBuf], index: usize) -> Vec<u8> {
    let mut out = String::new();
    if paths.is_empty() { out.push_str("cancel\0"); }
    for p in paths { out.push_str("path="); out.push_str(&p.to_string_lossy()); out.push('\0'); }
    out.push_str(&format!("type={}\0\0", index + 1));
    out.into_bytes()
}

/// Whether a file of this name is of the type `patterns` ("*.png;*.jpg").
fn matches(name: &str, patterns: &str) -> bool {
    patterns.split(';').map(str::trim).filter(|p| !p.is_empty()).any(|p| p == "*.*" || p == "*" || wildcard_match(name, p))
}

/// The extensions a type names, without the dot; none when it takes any file.
fn extensions(patterns: &str) -> Vec<&str> {
    patterns.split(';').filter_map(|p| p.trim().strip_prefix("*.")).filter(|e| !e.is_empty() && !e.contains(['*', '?'])).collect()
}

/// The names typed: `"a.txt" "b.txt"`, or the text as it is.
fn names(text: &str) -> Vec<String> {
    let text = text.trim();
    if !text.contains('"') { return if text.is_empty() { vec![] } else { vec![text.to_string()] }; }
    text.split('"').skip(1).step_by(2).map(str::trim).filter(|s| !s.is_empty()).map(str::to_string).collect()
}

/// The name a file is saved under: with the type's extension, unless the user typed one that Windows `knows`.
fn with_ext(name: &str, patterns: &str, default: &str, knows: impl Fn(&str) -> bool) -> String {
    let own = Path::new(name).extension().map(|e| e.to_string_lossy().into_owned()).unwrap_or_default();
    let exts = extensions(patterns);
    if exts.iter().any(|e| name.to_lowercase().ends_with(&format!(".{}", e.to_lowercase()))) { return name.into(); }
    let add = if default.is_empty() { "" } else { exts.iter().find(|e| e.eq_ignore_ascii_case(default)).or(exts.first()).copied().unwrap_or(default) };
    if add.is_empty() || own.eq_ignore_ascii_case(add) || (!own.is_empty() && knows(&own)) { return name.into(); }
    format!("{}.{add}", name.trim_end_matches('.'))
}

/// How the files chosen read in the name box.
fn listed(paths: &[PathBuf]) -> String {
    let name = |p: &PathBuf| p.file_name().unwrap_or(p.as_os_str()).to_string_lossy().into_owned();
    match paths { [one] => name(one), many => many.iter().map(|p| format!("\"{}\"", name(p))).collect::<Vec<_>>().join(" ") }
}

// ---------- the request ----------

/// The program's wishes, read before anything else is done. False: nothing to be understood.
pub(super) fn read() -> bool {
    let (mut all, mut part) = (Vec::new(), [0u8; 4096]);
    let mut stdin = std::io::stdin().lock();
    while !all.ends_with(b"\0\0") {
        match stdin.read(&mut part) { Ok(n) if n > 0 => all.extend_from_slice(&part[..n]), _ => break }
    }
    let Some(want) = parse(&String::from_utf8_lossy(&all)).filter(|_| all.ends_with(b"\0\0")) else { return false };
    INDEX.store(want.index, Relaxed);
    if want.options & SHOW_HIDDEN_FILES != 0 { SHOW_HIDDEN.store(true, Relaxed); }
    WANT.set(want).is_ok()
}

pub(super) fn on() -> bool { WANT.get().is_some() }
fn want() -> &'static Want { WANT.get().expect("only while picking") }
fn folders() -> bool { want().options & PICK_FOLDERS != 0 }
fn patterns() -> &'static str { want().types.get(INDEX.load(Relaxed)).map_or("*.*", |t| t.1.as_str()) }

/// Whether the list shows this file or folder.
pub(super) fn shows(name: &str, dir: bool) -> bool {
    if !on() || dir { return true; }
    if folders() { return false; }
    matches(name.rsplit('\\').next().unwrap_or(name), patterns())
}

pub(super) fn title() -> &'static str {
    let v = want();
    if !v.title.is_empty() { return &v.title; }
    if folders() { t!("Выбор папки", "Select folder", ja: "フォルダーの選択", pt: "Selecionar pasta", zh: "选择文件夹", es: "Seleccionar carpeta", de: "Ordner auswählen", fr: "Sélectionner un dossier", tr: "Klasör seç", tw: "選擇資料夾", uk: "Вибір теки") }
    else if v.save { t!("Сохранение", "Save as", ja: "名前を付けて保存", pt: "Salvar como", zh: "另存为", es: "Guardar como", de: "Speichern unter", fr: "Enregistrer sous", tr: "Farklı kaydet", tw: "另存新檔", uk: "Зберегти як") }
    else { t!("Открытие", "Open", ja: "開く", pt: "Abrir", zh: "打开", es: "Abrir", de: "Öffnen", fr: "Ouvrir", tr: "Aç", tw: "開啟", uk: "Відкрити") }
}

fn ok_label() -> String {
    let v = want();
    if !v.ok.is_empty() { return v.ok.replace('&', ""); }
    if folders() { t!("Выбрать папку", "Select folder", ja: "フォルダーの選択", pt: "Selecionar pasta", zh: "选择文件夹", es: "Seleccionar carpeta", de: "Ordner auswählen", fr: "Sélectionner", tr: "Klasör seç", tw: "選擇資料夾", uk: "Вибрати теку") }
    else if v.save { t!("Сохранить", "Save", ja: "保存", pt: "Salvar", zh: "保存", es: "Guardar", de: "Speichern", fr: "Enregistrer", tr: "Kaydet", tw: "儲存", uk: "Зберегти") }
    else { t!("Открыть", "Open", ja: "開く", pt: "Abrir", zh: "打开", es: "Abrir", de: "Öffnen", fr: "Ouvrir", tr: "Aç", tw: "開啟", uk: "Відкрити") }.into()
}

fn cancel_label() -> &'static str { t!("Отмена", "Cancel", ja: "キャンセル", pt: "Cancelar", zh: "取消", es: "Cancelar", de: "Abbrechen", fr: "Annuler", tr: "İptal", tw: "取消", uk: "Скасувати") }

fn name_label() -> String {
    let v = want();
    if !v.label.is_empty() { return v.label.replace('&', ""); }
    if folders() { t!("Папка:", "Folder:", ja: "フォルダー:", pt: "Pasta:", zh: "文件夹:", es: "Carpeta:", de: "Ordner:", fr: "Dossier :", tr: "Klasör:", tw: "資料夾:", uk: "Тека:") }
    else { t!("Имя файла:", "File name:", ja: "ファイル名:", pt: "Nome:", zh: "文件名:", es: "Nombre:", de: "Dateiname:", fr: "Nom du fichier :", tr: "Dosya adı:", tw: "檔案名稱:", uk: "Ім'я файлу:") }.into()
}

// ---------- where each program was last ----------

fn places_file() -> PathBuf { setting_file("picker.txt") }

/// Lines "program TAB folder", the latest first.
fn last_place(text: &str, app: &str) -> Option<PathBuf> {
    text.lines().find_map(|l| l.split_once('\t').filter(|(a, _)| *a == app)).map(|(_, dir)| PathBuf::from(dir))
}

fn remembered(text: &str, app: &str, dir: &str) -> String {
    let rest = text.lines().filter(|l| l.split_once('\t').is_some_and(|(a, _)| a != app)).take(99);
    std::iter::once(format!("{app}\t{dir}")).chain(rest.map(str::to_string)).collect::<Vec<_>>().join("\n")
}

/// The folder the window starts in: the one the program asks for, else where it was last.
pub(super) fn start() -> PathBuf {
    let v = want();
    let given = |s: &String| (!s.is_empty()).then(|| PathBuf::from(s));
    let last = || last_place(&fs::read_to_string(places_file()).unwrap_or_default(), &v.app);
    let known = |id| sh::known_dir(id);
    use windows::Win32::UI::Shell::{FOLDERID_Documents, FOLDERID_Downloads};
    [given(&v.folder), last(), given(&v.default_folder), known(&FOLDERID_Documents), known(&FOLDERID_Downloads)]
        .into_iter().flatten().find(|d| d.is_dir()).unwrap_or_else(|| THIS_PC.into())
}

// ---------- the window ----------

pub(super) unsafe fn create(cls: &[u16], inst: HINSTANCE) -> HWND {
    RegisterClassW(&WNDCLASSW { lpfnWndProc: Some(proc), hInstance: inst, lpszClassName: w("RxPick").as_ptr(), hCursor: LoadCursorW(0 as _, IDC_ARROW), ..std::mem::zeroed() });
    let mut owner = want().owner as HWND;
    if !owner.is_null() { owner = GetAncestor(owner, GA_ROOT); } // null as well when it is gone
    let size = fs::read_to_string(size_file()).ok().and_then(|s| { let (a, b) = s.trim().split_once(' ')?; Some((a.parse().ok()?, b.parse().ok()?)) });
    let (cw, ch): (i32, i32) = size.filter(|&(a, b): &(i32, i32)| (400..8000).contains(&a) && (300..5000).contains(&b)).unwrap_or((960, 640));
    let p = wuyou_common::place::centered(sc(cw), sc(ch));
    let (mut x, mut y) = (p.x, p.y);
    let (mut width, mut height) = (p.w, p.h);
    let mut mi: MONITORINFO = std::mem::zeroed();
    mi.cbSize = size_of::<MONITORINFO>() as u32;
    let mut r: RECT = std::mem::zeroed();
    if !owner.is_null() && GetWindowRect(owner, &mut r) != 0 && GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &mut mi) != 0 {
        let a = mi.rcWork;
        (width, height) = (width.min(a.right - a.left), height.min(a.bottom - a.top));
        x = ((r.left + r.right - width) / 2).clamp(a.left, a.right - width);
        y = ((r.top + r.bottom - height) / 2).clamp(a.top, a.bottom - height);
    }
    let style = (WS_OVERLAPPEDWINDOW & !WS_MINIMIZEBOX) | WS_CLIPCHILDREN; // minimized, it would leave its program locked behind
    let h = CreateWindowExW(0, cls.as_ptr(), w(title()).as_ptr(), style, x, y, width, height, owner, 0 as _, inst, ptr::null());
    if h.is_null() { return h; }
    // Whose dialog this is, for WuYou's windows at the screen's edge and Stage Manager: some programs name no window for it.
    if want().pid != 0 { SetPropW(h, w("WuYou.PickFor").as_ptr(), want().pid as usize as HANDLE); }
    ShowWindow(h, SW_SHOWNORMAL);
    if GetForegroundWindow() != h { wuyou_common::fg::force(h); }
    SetFocus(EDIT.get());
    let stem = if want().save { ui::stem_utf16_len(&want().name, false) as isize } else { -1 };
    SendMessageW(EDIT.get(), EM_SETSEL, 0, stem);
    h
}

fn size_file() -> PathBuf { setting_file("picker-size.txt") }

/// The strip below the list: name, type and the two buttons. Made with the window, before it shows its first folder.
pub(super) unsafe fn attach(h: HWND) {
    let inst = GetModuleHandleW(ptr::null());
    let panel = CreateWindowExW(WS_EX_CONTROLPARENT, w("RxPick").as_ptr(), ptr::null(), WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 0, 0, h, 0 as _, inst, ptr::null());
    PANEL.set(panel);
    let edit = CreateWindowExW(0, w("EDIT").as_ptr(), w(&want().name).as_ptr(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL as u32, 0, 0, 0, 0, panel, 0 as _, inst, ptr::null());
    SendMessageW(edit, EM_LIMITTEXT, 1 << 20, 0);
    EDIT.set(edit);
    let types = want().types.get(INDEX.load(Relaxed)).map(|t| t.0.clone());
    for (id, text) in [(TYPE, types.unwrap_or_default()), (OK, ok_label()), (CANCEL, cancel_label().to_string())] {
        if id == TYPE && (folders() || want().types.is_empty()) { continue; }
        let b = CreateWindowExW(0, w("BUTTON").as_ptr(), w(&text).as_ptr(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW as u32, 0, 0, 0, 0, panel, id as _, inst, ptr::null());
        SetWindowSubclass(b, Some(button_proc), 1, id as usize);
    }
    if want().options & MULTI == 0 {
        for list in ST.with_borrow(|st| [st.main_list, st.glist]) { SetWindowLongW(list, GWL_STYLE, GetWindowLongW(list, GWL_STYLE) | LVS_SINGLESEL as i32); }
    }
}

/// How much of the window's lower end the strip takes.
pub(super) fn height() -> i32 { if on() { sc(104) } else { 0 } }

struct Lay { label: RECT, pill: RECT, kind: RECT, ok: RECT, cancel: RECT }

fn lay(cw: i32, kind: bool) -> Lay {
    let (m, row, gap) = (sc(14), sc(32), sc(8));
    let label = RECT { left: m, top: sc(12), right: m + sc(104), bottom: sc(12) + row };
    let kw = if kind { sc(230).min((cw - label.right - m) * 2 / 5) } else { 0 };
    let kind = RECT { left: cw - m - kw, right: cw - m, ..label };
    let pill = RECT { left: label.right, right: if kw > 0 { kind.left - gap } else { cw - m }, ..label };
    let (bw, top) = (sc(130), label.bottom + sc(12));
    let cancel = RECT { left: cw - m - bw, top, right: cw - m, bottom: top + row };
    Lay { label, pill, kind, ok: RECT { left: cancel.left - gap - bw, right: cancel.left - gap, ..cancel }, cancel }
}

unsafe fn child(id: isize) -> HWND { GetDlgItem(PANEL.get(), id as i32) }

unsafe fn font() -> isize {
    let (px, old) = FONT.get();
    if px == sc(14) && old != 0 { return old; }
    let new = ui::font(14, 400, ui_face());
    FONT.set((sc(14), new));
    SendMessageW(EDIT.get(), WM_SETFONT, new as usize, 1);
    if old != 0 { DeleteObject(old as _); }
    new
}

/// Along the window's lower end, `cw` by `ch` in all.
pub(super) unsafe fn place(cw: i32, ch: i32) {
    if !on() { return; }
    let panel = PANEL.get();
    MoveWindow(panel, 0, ch - height(), cw, height(), 1);
    font();
    let l = lay(cw, !child(TYPE).is_null());
    let eh = sc(20);
    MoveWindow(EDIT.get(), l.pill.left + sc(10), (l.pill.top + l.pill.bottom - eh) / 2, (l.pill.right - l.pill.left - sc(20)).max(0), eh, 1);
    for (id, r) in [(TYPE, l.kind), (OK, l.ok), (CANCEL, l.cancel)] { MoveWindow(child(id), r.left, r.top, r.right - r.left, r.bottom - r.top, 1); }
    InvalidateRect(panel, ptr::null(), 0);
}

unsafe fn window_text(h: HWND) -> String {
    let mut buf = vec![0u16; GetWindowTextLengthW(h) as usize + 1];
    let n = GetWindowTextW(h, buf.as_mut_ptr(), buf.len() as i32).max(0) as usize;
    String::from_utf16_lossy(&buf[..n])
}

unsafe fn draw_button(d: &DRAWITEMSTRUCT) {
    let (dc, r, id) = (d.hDC, d.rcItem, d.CtlID as isize);
    ui::fill(dc, r, pal().bg, 0);
    let (down, hot, focus) = (d.itemState & 0x1 != 0, HOT.get() == id, d.itemState & 0x10 != 0); // ODS_SELECTED, ODS_FOCUS
    let base = if id == OK { pal().accent } else { ui::pill() };
    let face = ui::mix(base, pal().text, if down { 0.18 } else if hot { 0.08 } else { 0.0 });
    if focus {
        ui::fill(dc, r, pal().text, sc(8));
        let e = sc(2).max(1);
        ui::fill(dc, RECT { left: r.left + e, top: r.top + e, right: r.right - e, bottom: r.bottom - e }, face, sc(7));
    } else { ui::fill(dc, r, face, sc(8)); }
    SetBkMode(dc, TRANSPARENT as i32);
    let old = SelectObject(dc, font() as _);
    // white or black on the accent colour, whichever reads better
    let light = |c: u32| (c & 255) * 3 + (c >> 8 & 255) * 6 + (c >> 16 & 255) > 1500;
    let ink = if id != OK { pal().text } else if light(face) { 0x0000_0000 } else { 0x00FF_FFFF };
    let text = window_text(d.hwndItem);
    if id == TYPE {
        ui::text(dc, &text, RECT { left: r.left + sc(12), right: r.right - sc(30), ..r }, ink, DT_LEFT);
        let glyph = ui::font(10, 400, wuyou_common::style::icon_face());
        SelectObject(dc, glyph as _);
        ui::text(dc, "\u{E70D}", RECT { left: r.right - sc(30), right: r.right - sc(8), ..r }, pal().dim, DT_CENTER);
        SelectObject(dc, old);
        DeleteObject(glyph as _);
        return;
    }
    ui::text(dc, &text, RECT { left: r.left + sc(6), right: r.right - sc(6), ..r }, ink, DT_CENTER);
    SelectObject(dc, old);
}

unsafe extern "system" fn button_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM, _: usize, id: usize) -> LRESULT {
    match m {
        WM_MOUSEMOVE if HOT.get() != id as isize => {
            HOT.set(id as isize);
            TrackMouseEvent(&mut TRACKMOUSEEVENT { cbSize: size_of::<TRACKMOUSEEVENT>() as u32, dwFlags: TME_LEAVE, hwndTrack: h, dwHoverTime: 0 });
            InvalidateRect(h, ptr::null(), 0);
        }
        WM_MOUSELEAVE => { HOT.set(0); InvalidateRect(h, ptr::null(), 0); }
        WM_ERASEBKGND => return 1,
        _ => {}
    }
    DefSubclassProc(h, m, wp, lp)
}

unsafe extern "system" fn proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    match m {
        WM_PAINT => {
            let mut ps: PAINTSTRUCT = std::mem::zeroed();
            let dc = BeginPaint(h, &mut ps);
            let mut cr: RECT = std::mem::zeroed();
            GetClientRect(h, &mut cr);
            let l = lay(cr.right, !child(TYPE).is_null());
            ui::fill(dc, cr, pal().bg, 0);
            ui::fill(dc, RECT { bottom: 1, ..cr }, pal().line, 0);
            ui::fill(dc, l.pill, ui::pill(), sc(8));
            SetBkMode(dc, TRANSPARENT as i32);
            let old = SelectObject(dc, font() as _);
            ui::text(dc, &name_label(), RECT { right: l.label.right - sc(6), ..l.label }, pal().text, DT_LEFT);
            SelectObject(dc, old);
            EndPaint(h, &ps);
        }
        WM_ERASEBKGND => return 1,
        WM_CTLCOLOREDIT => {
            SetTextColor(wp as HDC, pal().text);
            SetBkColor(wp as HDC, ui::pill());
            let (c, old) = BRUSH.get();
            if old == 0 || c != ui::pill() {
                BRUSH.set((ui::pill(), CreateSolidBrush(ui::pill()) as isize));
                if old != 0 { DeleteObject(old as _); }
            }
            return BRUSH.get().1;
        }
        WM_DRAWITEM => { draw_button(&*(lp as *const DRAWITEMSTRUCT)); return 1; }
        WM_COMMAND if wp >> 16 == 0 => match (wp & 0xFFFF) as isize { // BN_CLICKED
            OK => accept(GetParent(h)),
            CANCEL => { PostMessageW(GetParent(h), WM_CLOSE, 0, 0); }
            TYPE => choose_type(GetParent(h)),
            _ => {}
        },
        WM_CHOSEN => { PENDING.store(false, Relaxed); follow_list(); }
        _ => return DefWindowProcW(h, m, wp, lp),
    }
    0
}

unsafe fn choose_type(h: HWND) {
    let b = child(TYPE);
    let menu = CreatePopupMenu();
    for (i, (name, _)) in want().types.iter().enumerate() {
        AppendMenuW(menu, MF_STRING | if i == INDEX.load(Relaxed) { MF_CHECKED } else { 0 }, i + 1, w(&name.replace('&', "&&")).as_ptr());
    }
    let mut r: RECT = std::mem::zeroed();
    GetWindowRect(b, &mut r);
    let picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_BOTTOMALIGN, r.right, r.top - sc(2), 0, h, ptr::null());
    DestroyMenu(menu);
    let Some(i) = (picked as usize).checked_sub(1).filter(|&i| i != INDEX.load(Relaxed)) else { return };
    let before = extensions(patterns()).first().map(|e| e.to_string());
    INDEX.store(i, Relaxed);
    SetWindowTextW(b, w(&want().types[i].0).as_ptr());
    InvalidateRect(b, ptr::null(), 0);
    // the name to save under follows the type
    let text = window_text(EDIT.get());
    if let (true, Some(old), Some(new)) = (want().save, before, extensions(patterns()).first()) {
        let cut = text.len().saturating_sub(old.len() + 1);
        if text.get(cut..).is_some_and(|e| e.eq_ignore_ascii_case(&format!(".{old}"))) { SetWindowTextW(EDIT.get(), w(&format!("{}.{new}", &text[..cut])).as_ptr()); }
    }
    reload(h);
}

// ---------- the list and the name box ----------

/// The selection changed: the name box follows, once for however many rows that was.
pub(super) unsafe fn selection_changed() {
    if on() && !PENDING.swap(true, Relaxed) { PostMessageW(PANEL.get(), WM_CHOSEN, 0, 0); }
}

/// What is selected and can be chosen here.
fn chosen_rows() -> Vec<PathBuf> {
    ST.with_borrow(|st| {
        let (mut v, mut i) = (vec![], -1isize);
        loop {
            i = put(st.list, LVM_GETNEXTITEM, i as usize, LVNI_SELECTED as isize);
            let Some(r) = usize::try_from(i).ok().and_then(|i| st.rows.get(i)) else { break };
            if !r.hdr && r.name != BIN && r.dir == folders() { v.push(st.dir.join(&r.name)); }
        }
        v
    })
}

unsafe fn follow_list() {
    let paths = chosen_rows();
    if paths.is_empty() { return; } // the name typed or given stays
    let text = listed(&paths);
    SetWindowTextW(EDIT.get(), w(&text).as_ptr());
    FROM_LIST.set((text, paths));
}

/// Another folder: what the list had put into the name box is gone, but a name to save under or one typed stays.
pub(super) unsafe fn moved() {
    if !on() { return; }
    let (text, _) = FROM_LIST.take();
    if !want().save && !text.is_empty() && window_text(EDIT.get()) == text { SetWindowTextW(EDIT.get(), w("").as_ptr()); }
}

/// A file or folder opened in the list. A file is the choice; a folder is gone into.
pub(super) unsafe fn activate(h: HWND, p: PathBuf, is_dir: bool) {
    if is_dir { return load(h, p); }
    if is_bin(&p) { return; }
    if want().save {
        let name = p.file_name().unwrap_or_default().to_string_lossy().into_owned();
        SetWindowTextW(EDIT.get(), w(&name).as_ptr());
        FROM_LIST.set((name, vec![p]));
        return accept(h);
    }
    finish_open(h, vec![p]);
}

/// The keys of a dialog. True: used here.
pub(super) unsafe fn key(msg: &MSG, h: HWND) -> bool {
    if msg.message != WM_KEYDOWN || IsWindowEnabled(h) == 0 || GetAncestor(msg.hwnd, GA_ROOT) != h { return false; }
    let (list, address) = ST.with_borrow(|st| (st.list, st.edit));
    // the address box and a name being changed have keys of their own
    if msg.hwnd == address || put(list, LVM_GETEDITCONTROL, 0, 0) != 0 { return false; }
    let vk = msg.wParam as u16;
    let mods = wuyou_common::shortcuts::current_mods();
    let shift = GetKeyState(VK_SHIFT as i32) < 0;
    match vk {
        VK_ESCAPE if !jobs::busy() => { PostMessageW(h, WM_CLOSE, 0, 0); }
        VK_TAB if mods == 0 || (shift && mods == wuyou_common::shortcuts::MOD_SHIFT) => {
            let stops: Vec<HWND> = [EDIT.get(), child(TYPE), child(OK), child(CANCEL), list].into_iter().filter(|c| !c.is_null()).collect();
            let at = stops.iter().position(|&c| c == msg.hwnd);
            let n = stops.len();
            let to = stops[at.map_or(0, |i| if shift { (i + n - 1) % n } else { (i + 1) % n })];
            SetFocus(to);
            if to == EDIT.get() { SendMessageW(to, EM_SETSEL, 0, -1); }
        }
        VK_DOWN if msg.hwnd == EDIT.get() => { SetFocus(list); }
        VK_F4 | VK_DOWN if msg.hwnd == child(TYPE) => choose_type(h),
        VK_RETURN if mods != 0 => return false,
        VK_RETURN if msg.hwnd == child(CANCEL) => { PostMessageW(h, WM_CLOSE, 0, 0); }
        VK_RETURN if msg.hwnd == child(TYPE) => choose_type(h),
        VK_RETURN if msg.hwnd == EDIT.get() || msg.hwnd == child(OK) => accept(h),
        VK_RETURN if msg.hwnd == list => {
            // several files at once; one alone, or a folder, is opened by the list itself
            if folders() || chosen_rows().len() < 2 { return false; }
            follow_list();
            accept(h);
        }
        _ => return false,
    }
    true
}

unsafe fn ask(h: HWND, text: &str) -> bool { MessageBoxW(h, w(text).as_ptr(), w(title()).as_ptr(), MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES }

unsafe fn no_file(h: HWND, p: &Path) {
    warn(h, &tf!("Файл не найден:\n{}", "File not found:\n{}", ja: "ファイルが見つかりません:\n{}", pt: "Arquivo não encontrado:\n{}", zh: "找不到文件:\n{}", es: "No se encontró el archivo:\n{}", de: "Datei nicht gefunden:\n{}", fr: "Fichier introuvable :\n{}", tr: "Dosya bulunamadı:\n{}", tw: "找不到檔案:\n{}", uk: "Файл не знайдено:\n{}", p.to_string_lossy()));
}

/// Whether Windows knows files of this type.
fn known_type(ext: &str) -> bool {
    use windows_sys::Win32::System::Registry::{HKEY_CLASSES_ROOT, KEY_READ, RegCloseKey, RegOpenKeyExW};
    let mut key = ptr::null_mut();
    unsafe { RegOpenKeyExW(HKEY_CLASSES_ROOT, w(&format!(".{ext}")).as_ptr(), 0, KEY_READ, &mut key) == 0 && RegCloseKey(key) == 0 }
}

/// Open, Save or Enter: takes what the name box says.
unsafe fn accept(h: HWND) {
    let text = window_text(EDIT.get());
    let dir = cur_dir();
    let real = !this_pc(&dir) && !sh::is_portable(&dir) && !in_zip();
    let picked = FROM_LIST.with_borrow(|(t, p)| if *t == text { p.clone() } else { vec![] });
    let mut paths = picked;
    if paths.is_empty() {
        let typed = names(&text);
        if typed.is_empty() {
            // no name: the folder one is in, where a folder is wanted
            if folders() && real { return done(h, vec![dir]); }
            // a folder selected in the list is gone into, as in Windows' dialog
            let (_, _, sel) = selected();
            if let [one] = &sel[..] { if one.is_dir() { return load(h, one.clone()); } }
            return;
        }
        for name in typed {
            let p = PathBuf::from(&name);
            if p.is_absolute() { paths.push(p); }
            else if real { paths.push(dir.join(p)); }
            else { return no_file(h, Path::new(&name)); }
        }
    }
    if folders() {
        return match paths.iter().find(|p| !p.is_dir()) { Some(p) => no_file(h, p), None => done(h, paths) };
    }
    // the name of a folder leads into it
    if let [one] = &paths[..] {
        if one.is_dir() {
            SetWindowTextW(EDIT.get(), w("").as_ptr());
            if want().save { SetWindowTextW(EDIT.get(), w(&want().name).as_ptr()); }
            return load(h, one.clone());
        }
    }
    if want().save { save(h, paths) } else { finish_open(h, paths) }
}

unsafe fn save(h: HWND, mut paths: Vec<PathBuf>) {
    paths.truncate(1);
    let Some(p) = paths.pop() else { return };
    let (Some(dir), Some(name)) = (p.parent().filter(|d| d.is_dir()), p.file_name()) else { return no_file(h, p.parent().unwrap_or(&p)) };
    let name = with_ext(name.to_string_lossy().trim_end_matches([' ', '.']), patterns(), &want().ext, known_type);
    if name.is_empty() || ui::has_invalid_name_chars(&name) {
        return warn(h, t!("Имя файла не может содержать знаки:\n\\ / : * ? \" < > |", "A file name cannot contain any of these characters:\n\\ / : * ? \" < > |", ja: "ファイル名に次の文字は使えません:\n\\ / : * ? \" < > |", pt: "O nome não pode conter estes caracteres:\n\\ / : * ? \" < > |", zh: "文件名不能包含以下字符:\n\\ / : * ? \" < > |", es: "El nombre no puede contener estos caracteres:\n\\ / : * ? \" < > |", de: "Ein Dateiname darf keines dieser Zeichen enthalten:\n\\ / : * ? \" < > |", fr: "Le nom ne peut pas contenir ces caractères :\n\\ / : * ? \" < > |", tr: "Dosya adı şu karakterleri içeremez:\n\\ / : * ? \" < > |", tw: "檔案名稱不能包含以下字元:\n\\ / : * ? \" < > |", uk: "Ім'я файлу не може містити знаки:\n\\ / : * ? \" < > |"));
    }
    let to = dir.join(&name);
    if to.is_dir() { return load(h, to); }
    if want().options & OVERWRITE_PROMPT != 0 && to.exists()
        && !ask(h, &tf!("Файл «{}» уже существует. Заменить его?", "\"{}\" already exists. Replace it?", ja: "「{}」は既に存在します。置き換えますか?", pt: "\"{}\" já existe. Substituir?", zh: "“{}”已存在。要替换它吗？", es: "\"{}\" ya existe. ¿Reemplazarlo?", de: "„{}“ ist bereits vorhanden. Ersetzen?", fr: "« {} » existe déjà. Le remplacer ?", tr: "\"{}\" zaten var. Değiştirilsin mi?", tw: "「{}」已存在。要取代它嗎？", uk: "Файл «{}» уже існує. Замінити?", name)) { return; }
    done(h, vec![to]);
}

unsafe fn finish_open(h: HWND, paths: Vec<PathBuf>) {
    let v = want();
    let mut out = vec![];
    for p in paths {
        // the extension may be left out
        let tries = std::iter::once(p.clone()).chain(extensions(patterns()).into_iter().chain([v.ext.as_str()]).filter(|e| !e.is_empty()).map(|e| PathBuf::from(format!("{}.{e}", p.to_string_lossy()))));
        let mut found = tries.into_iter().find(|p| p.is_file());
        if v.options & KEEP_LINKS == 0 {
            if let Some(to) = found.as_deref().and_then(link_target) {
                if to.is_dir() { return load(h, to); }
                found = Some(to);
            }
        }
        match found {
            Some(f) => out.push(f),
            None if v.options & (FILE_MUST_EXIST | CREATE_PROMPT) == 0 && (v.options & NO_VALIDATE != 0 || p.parent().is_some_and(Path::is_dir)) => out.push(p),
            None => return no_file(h, &p),
        }
    }
    if v.options & MULTI == 0 { out.truncate(1); }
    if !out.is_empty() { done(h, out); }
}

// ---------- the answer ----------

unsafe fn done(h: HWND, paths: Vec<PathBuf>) {
    let dir = if folders() { paths[0].clone() } else { paths[0].parent().map(Path::to_path_buf).unwrap_or_default() };
    let file = places_file();
    if let Some(d) = file.parent() { let _ = fs::create_dir_all(d); }
    let _ = fs::write(&file, remembered(&fs::read_to_string(&file).unwrap_or_default(), &want().app, &dir.to_string_lossy()));
    answer(h, &paths);
    DestroyWindow(h);
}

/// The window closes, with or without a choice. The program's own window takes input again first, or a third one would come
/// to the front.
unsafe fn answer(h: HWND, paths: &[PathBuf]) {
    static SENT: AtomicBool = AtomicBool::new(false);
    if SENT.swap(true, Relaxed) { return; }
    if IsZoomed(h) == 0 {
        let mut r: RECT = std::mem::zeroed();
        let one = ui::scale();
        if GetWindowRect(h, &mut r) != 0 && one > 0.0 {
            let _ = fs::write(size_file(), format!("{} {}", ((r.right - r.left) as f32 / one).round(), ((r.bottom - r.top) as f32 / one).round()));
        }
    }
    let owner = GetWindow(h, GW_OWNER);
    if !owner.is_null() { EnableWindow(owner, 1); SetForegroundWindow(owner); }
    let mut out = std::io::stdout().lock();
    let _ = out.write_all(&reply(paths, INDEX.load(Relaxed)));
    let _ = out.flush();
}

/// Closed without a choice. Nothing was said if a choice was made already.
pub(super) unsafe fn cancelled(h: HWND) { answer(h, &[]); }

#[cfg(test)]
mod tests {
    use super::*;

    fn said(items: &[&str]) -> Option<Want> { parse(&(items.join("\0") + "\0\0")) }

    #[test]
    fn a_request_is_read_with_its_types() {
        let v = said(&["mode=save", "owner=131844", "pid=4711", "options=2", "title=Save = as", "name=report.pdf", "ext=.pdf", r"folder=C:\Users\A", "type=PDF", "patterns=*.pdf", "type=All", "patterns=*.*", "index=2"]).unwrap();
        assert!(v.save && v.owner == 131844 && v.pid == 4711 && v.options == 2 && v.index == 1);
        assert_eq!((v.title.as_str(), v.name.as_str(), v.ext.as_str(), v.folder.as_str()), ("Save = as", "report.pdf", "pdf", r"C:\Users\A"));
        assert_eq!(v.types, [("PDF".to_string(), "*.pdf".to_string()), ("All".into(), "*.*".into())]);
        assert_eq!(said(&["mode=open", "index=7"]).unwrap().index, 0); // no such type
        assert!(said(&["owner=1"]).is_none() && said(&["mode=open", "junk"]).is_none());
        let whole = said(&["mode=save", r"name=D:\x\a.txt"]).unwrap();
        assert_eq!((whole.name.as_str(), whole.folder.as_str()), ("a.txt", r"D:\x"));
    }

    #[test]
    fn the_answer_names_every_file_or_says_cancel() {
        assert_eq!(reply(&[], 0), b"cancel\0type=1\0\0");
        assert_eq!(reply(&[r"C:\a.txt".into(), r"C:\\b.txt".into()], 1), "path=C:\\a.txt\0path=C:\\\\b.txt\0type=2\0\0".as_bytes());
    }

    #[test]
    fn a_type_takes_its_files_only() {
        assert!(matches("Photo.JPG", "*.png; *.jpg") && !matches("a.txt", "*.png;*.jpg"));
        assert!(matches("Makefile", "*.*") && matches("x", "*") && !matches("x", ""));
        assert_eq!(extensions("*.png;*.tar.gz;*.*;*"), ["png", "tar.gz"]);
    }

    #[test]
    fn names_in_quotes_are_several() {
        assert_eq!(names(r#" "a b.txt" "c.txt" "#), ["a b.txt", "c.txt"]);
        assert_eq!(names("a b.txt"), ["a b.txt"]);
        assert!(names("  ").is_empty());
        assert_eq!(listed(&[r"C:\a b.txt".into(), r"D:\c.txt".into()]), r#""a b.txt" "c.txt""#);
        assert_eq!(listed(&[r"C:\a b.txt".into()]), "a b.txt");
    }

    #[test]
    fn a_saved_file_gets_the_types_extension() {
        let knows = |e: &str| matches!(e.to_lowercase().as_str(), "txt" | "jpg" | "pdf");
        let ext = |name, patterns, default| with_ext(name, patterns, default, knows);
        assert_eq!(ext("report", "*.pdf", "pdf"), "report.pdf");
        assert_eq!(ext("report.PDF", "*.pdf", "pdf"), "report.PDF");
        assert_eq!(ext("v1.2 notes", "*.txt", "txt"), "v1.2 notes.txt"); // no extension Windows knows
        assert_eq!(ext("photo.jpg", "*.png", "png"), "photo.jpg"); // typed on purpose
        assert_eq!(ext("a", "*.png;*.gif", "jpg"), "a.png"); // the default is not of this type
        assert_eq!(ext("a", "*.*", "md"), "a.md");
        assert_eq!(ext("a", "*.*", ""), "a");
        assert_eq!(ext("a.tar.gz", "*.tar.gz", "gz"), "a.tar.gz");
    }

    #[test]
    fn each_program_has_its_last_folder() {
        let one = remembered("", "chrome.exe", r"C:\a");
        let two = remembered(&one, "code.exe", r"D:\b");
        let three = remembered(&two, "chrome.exe", r"E:\c");
        assert_eq!(last_place(&three, "chrome.exe"), Some(r"E:\c".into()));
        assert_eq!(last_place(&three, "code.exe"), Some(r"D:\b".into()));
        assert_eq!(three.lines().count(), 2);
        assert_eq!(last_place(&three, "other.exe"), None);
    }
}
