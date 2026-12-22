//! rust-explorer: the "New" submenu of the background menu — a folder plus the file types Windows registers under
//! `ShellNew` (per extension or under its ProgID), each with the icon Windows shows for that type.
//! (split out of main.rs; shares its items through `super::*`).
#![allow(unsafe_op_in_unsafe_fn)]

use super::*;
use std::sync::Mutex;
use windows_sys::Win32::Graphics::Gdi::*;
use atrium_common::reg;

/// What making a new entry of a kind does.
#[derive(Clone, Debug, PartialEq, Eq)]
pub(super) enum Action {
    Empty,
    Directory,
    /// Copy this template file (under `%SystemRoot%\ShellNew` unless absolute).
    Template(String),
    /// Write these bytes (the `ShellNew\Data` value).
    Data(Vec<u8>),
}

/// One row of the "New" submenu.
#[derive(Clone, Debug)]
pub(super) struct Kind {
    pub ext: String,
    pub label: String,
    pub base: String,
    pub action: Action,
}

impl Kind {
    pub fn is_folder(&self) -> bool { matches!(self.action, Action::Directory) }
}

/// Registry-owned part: independent of the UI language, read once.
#[derive(Clone)]
struct RawKind {
    ext: String,
    label: String,
    action: Action,
}

static CACHE: Mutex<Option<Vec<RawKind>>> = Mutex::new(None);

fn raw_kinds() -> Vec<RawKind> {
    let mut cache = CACHE.lock().unwrap();
    if cache.is_none() { *cache = Some(scan_registry()); }
    cache.as_ref().unwrap().clone()
}

/// Every registered "New" type, sorted by its display name, behind the built-in New folder.
pub(super) fn kinds() -> Vec<Kind> {
    let mut out = vec![Kind { ext: String::new(), label: new_folder_label().into(), base: new_folder_label().into(), action: Action::Directory }];
    let new_word = t!("Новый", "New", ja: "新しい", pt: "Novo", zh: "新建", es: "Nuevo", de: "Neu", fr: "Nouveau", tr: "Yeni", tw: "新增", uk: "Новий");
    let raw = raw_kinds();
    let has_txt = raw.iter().any(|r| r.ext.eq_ignore_ascii_case(".txt"));
    let mut files: Vec<Kind> = raw.iter().map(|r| Kind {
        ext: r.ext.clone(),
        label: r.label.clone(),
        base: format!("{new_word} {}{}", r.label, r.ext),
        action: r.action.clone(),
    }).collect();
    if !has_txt {
        // Windows always offers a plain text document, even when no ShellNew key registers .txt
        files.push(Kind {
            ext: ".txt".into(),
            label: new_text_label().into(),
            base: new_text_name().into(),
            action: Action::Empty,
        });
    }
    files.sort_by_cached_key(|k| listing::name_key(&k.label));
    out.extend(files);
    out
}

/// The 32-bit icon bitmap for a "New" row (the type's shell icon, or the folder icon); null when none. The caller deletes it.
pub(super) unsafe fn icon_bitmap(kind: &Kind) -> HBITMAP {
    let (probe, attr) = if kind.is_folder() { ("Folder".to_string(), 0x10u32) } else { (format!("new{}", kind.ext), 0x80u32) }; // DIRECTORY / NORMAL
    let mut fi: SHFILEINFOW = std::mem::zeroed();
    let flags = SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES;
    if SHGetFileInfoW(w(&probe).as_ptr(), attr, &mut fi, size_of::<SHFILEINFOW>() as u32, flags) == 0 || fi.hIcon.is_null() {
        return ptr::null_mut();
    }
    let bmp = openwith::hicon_bitmap(fi.hIcon);
    DestroyIcon(fi.hIcon);
    bmp
}

// IDs high above the other menu items (layouts use 1000+) so the two ranges never overlap.
const NEW_ID: i32 = 5000; // New folder, the registry's ShellNew types and the text file fallback

fn menu_label_for(kind: &Kind, key: atrium_common::shortcuts::Shortcut) -> String {
    if kind.is_folder() && !key.is_none() { format!("{}\t{}", kind.label, key.format()) } else { kind.label.clone() }
}

/// Keep each command tied to the exact ShellNew snapshot and bitmaps used to draw this popup.
pub(super) struct Choices {
    kinds: Vec<Kind>,
    icons: Vec<HBITMAP>,
}

pub(super) unsafe fn populate(new: HMENU) -> Choices {
    let new_kinds = kinds();
    let key = atrium_common::shortcuts::get(atrium_common::shortcuts::Action::ExplorerNewFolder);
    let mut new_icons = Vec::new();
    for (i, k) in new_kinds.iter().enumerate() {
        let label = menu_label_for(k, key);
        let bmp = icon_bitmap(k);
        let id = NEW_ID as usize + i;
        if bmp.is_null() {
            menu::item(new, id, if k.is_folder() { "\u{E8F4}" } else { "\u{E8A5}" }, &label, false);
        } else {
            menu::item_icon(new, id, &label, bmp);
            new_icons.push(bmp);
        }
    }
    Choices { kinds: new_kinds, icons: new_icons }
}

impl Drop for Choices {
    fn drop(&mut self) {
        for b in self.icons.drain(..) { unsafe { DeleteObject(b as _); } }
    }
}

impl Choices {
    /// Called after track_at destroys the menu. Leave unrelated background commands to the caller.
    pub(super) fn run(self, h: HWND, id: i32) -> bool {
        let Some(k) = self.kinds.get((id - NEW_ID) as usize) else { return false };
        let dir = cur_dir();
        if !can_create(&dir) { return true; }
        let made = create_kind(&dir, k);
        if made.is_some() { reload(h); rename_new(made); }
        true
    }
}

/// Creates the entry in `dir` (with a free name if one is taken) and returns its name, as `new_entry` does.
pub(super) fn create_kind(dir: &PathBuf, kind: &Kind) -> Option<String> {
    if !can_create(dir) { return None; }
    match try_create_kind(dir, kind) {
        Ok(name) => Some(name),
        Err(e) => {
            let list = ST.with_borrow(|st| st.list);
            warn(unsafe { GetParent(list) }, &e);
            None
        }
    }
}

fn try_create_kind(dir: &PathBuf, kind: &Kind) -> Result<String, String> {
    use std::io::Write;
    match &kind.action {
        Action::Directory | Action::Empty => new_entry(dir, &kind.base, kind.is_folder()),
        Action::Data(bytes) => new_entry_with(dir, &kind.base, false, |f| f.write_all(bytes)),
        Action::Template(name) => {
            let path = template_path(name);
            let mut src = fs::File::open(&path).map_err(|e| creation_error(dir, &kind.base, &e))?;
            new_entry_with(dir, &kind.base, false, |f| std::io::copy(&mut src, f).map(drop))
        }
    }
}

fn template_path(name: &str) -> PathBuf {
    let expanded = expand_env(name.trim().trim_matches('"'));
    let p = PathBuf::from(&expanded);
    if p.is_absolute() || p.has_root() {
        p
    } else {
        PathBuf::from(env::var_os("SystemRoot").unwrap_or_else(|| r"C:\Windows".into())).join("ShellNew").join(p)
    }
}

fn scan_registry() -> Vec<RawKind> {
    let mut out: Vec<RawKind> = Vec::new();
    let mut exts: Vec<String> = reg::subkeys("HKCR").into_iter().filter(|k| k.starts_with('.') && k.len() > 1).collect();
    exts.sort();
    for ext in exts {
        let ext_key = format!("HKCR\\{ext}");
        let progid = reg::get_text(&ext_key, "").map(|s| s.trim().trim_matches('"').to_string()).filter(|s| !s.is_empty() && !s.starts_with('.'));
        let mut candidates = Vec::new();
        if let Some(p) = &progid {
            // Office and WPS put ShellNew under the extension's ProgID, not directly under the extension
            candidates.push(format!("{ext_key}\\{p}\\ShellNew"));
            candidates.push(format!("HKCR\\{p}\\ShellNew"));
        }
        candidates.push(format!("{ext_key}\\ShellNew"));
        for sub in reg::subkeys(&ext_key) {
            if ["ShellNew", "OpenWithProgids", "PersistentHandler", "ShellEx"].iter().any(|n| sub.eq_ignore_ascii_case(n)) { continue; }
            candidates.push(format!("{ext_key}\\{sub}\\ShellNew"));
        }
        let Some(sn_key) = candidates.into_iter().find(|p| reg::exists(p)) else { continue };
        let vals = reg::values(&sn_key);
        let Some(action) = parse_action(&vals) else { continue };
        let label = menu_label(&vals).or_else(|| type_label(&ext, progid.as_deref())).unwrap_or_else(|| fallback_label(&ext));
        out.push(RawKind { ext, label, action });
    }
    out.sort_by_cached_key(|k| listing::name_key(&k.label));
    out.dedup_by(|a, b| a.ext.eq_ignore_ascii_case(&b.ext));
    out
}

fn parse_action(vals: &[(String, u32, Vec<u8>)]) -> Option<Action> {
    let has = |name: &str| vals.iter().any(|(n, _, _)| n.eq_ignore_ascii_case(name));
    // a Handler/Command entry is made by a shell extension (shortcuts, libraries): we cannot make that ourselves
    if has("Handler") { return None; }
    if has("Directory") { return Some(Action::Directory); }
    if let Some(name) = str_value(vals, "FileName").map(|s| s.trim().to_string()).filter(|s| !s.is_empty()) {
        return Some(Action::Template(name));
    }
    if let Some((_, _, bytes)) = vals.iter().find(|(n, ty, _)| n.eq_ignore_ascii_case("Data") && *ty == 3) {
        return Some(Action::Data(bytes.clone()));
    }
    if has("NullFile") { return Some(Action::Empty); }
    None
}

fn str_value(vals: &[(String, u32, Vec<u8>)], name: &str) -> Option<String> {
    vals.iter().find(|(n, ty, _)| n.eq_ignore_ascii_case(name) && (*ty == 1 || *ty == 2)).and_then(|(_, ty, b)| reg::text(*ty, b))
}

fn menu_label(vals: &[(String, u32, Vec<u8>)]) -> Option<String> {
    let s = str_value(vals, "MenuText")?;
    let r = clean(&resolve_string(&s));
    (!r.is_empty()).then_some(r)
}

fn type_label(ext: &str, progid: Option<&str>) -> Option<String> {
    let ext_key = format!("HKCR\\{ext}");
    // a name the user gave this extension (our "Add new file type" dialog) wins over the ProgID's own text
    let s = reg::get_text(&ext_key, "FriendlyTypeName").unwrap_or_default();
    let r = clean(&resolve_string(&s));
    if !r.is_empty() { return Some(r); }
    if let Some(p) = progid {
        for key in [format!("HKCR\\{p}"), format!("{ext_key}\\{p}")] {
            if !reg::exists(&key) { continue; }
            let mut s = reg::get_text(&key, "").unwrap_or_default();
            if s.trim().is_empty() { s = reg::get_text(&key, "FriendlyTypeName").unwrap_or_default(); }
            let r = clean(&resolve_string(&s));
            if !r.is_empty() { return Some(r); }
        }
    }
    // an extension key may hold a friendly name itself when it has no ProgID key
    if let Some(d) = reg::get_text(&ext_key, "") {
        let d = d.trim();
        if !d.is_empty() && !d.starts_with('.') && !reg::exists(&format!("HKCR\\{d}")) && (d.starts_with('@') || d.contains(' ') || !d.is_ascii()) {
            let r = clean(&resolve_string(d));
            if !r.is_empty() { return Some(r); }
        }
    }
    None
}

fn fallback_label(ext: &str) -> String {
    tf!("Файл {}", "{} file", ja: "{} ファイル", pt: "Arquivo {}", zh: "{} 文件", es: "Archivo {}", de: "{}-Datei", fr: "{} fichier", tr: "{} dosyası", tw: "{} 檔案", uk: "Файл {}", ext.trim_start_matches('.').to_uppercase())
}

/// `@dll,-id` resource strings (and `%VARS%`) as the text Windows shows; plain strings pass through.
fn resolve_string(s: &str) -> String {
    let s = expand_env(s.trim());
    if !s.starts_with('@') { return s; }
    let src = w(&s);
    let mut buf = vec![0u16; 1024];
    let hr = unsafe { windows_sys::Win32::UI::Shell::SHLoadIndirectString(src.as_ptr(), buf.as_mut_ptr(), buf.len() as u32, ptr::null()) };
    if hr >= 0 {
        let n = buf.iter().position(|&c| c == 0).unwrap_or(buf.len());
        let out = String::from_utf16_lossy(&buf[..n]);
        if !out.is_empty() && !out.starts_with('@') { return out; }
    }
    String::new()
}

/// Menu text without stray resource ampersands and outer whitespace.
fn clean(s: &str) -> String {
    let s = s.replace("&&", "\u{1}").replace('&', "").replace('\u{1}', "&");
    s.trim().to_string()
}

fn expand_env(s: &str) -> String {
    let mut out = String::new();
    let mut rest = s;
    while let Some(i) = rest.find('%') {
        out.push_str(&rest[..i]);
        let after = &rest[i + 1..];
        let Some(j) = after.find('%') else { out.push('%'); out.push_str(after); return out };
        let var = &after[..j];
        if !var.is_empty() && var.chars().all(|c| c.is_ascii_alphanumeric() || matches!(c, '_' | '(' | ')')) {
            match env::var_os(var) {
                Some(v) => out.push_str(&v.to_string_lossy()),
                None => { out.push('%'); out.push_str(var); out.push('%'); }
            }
        } else {
            out.push('%'); out.push_str(var); out.push('%');
        }
        rest = &after[j + 1..];
    }
    out.push_str(rest);
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn registered_files_keep_contents_and_never_overwrite() {
        let d = env::temp_dir().join(format!("rx-new-{}-{}", std::process::id(), std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap().as_nanos()));
        fs::create_dir(&d).unwrap();
        let mut k = Kind { label: "Test".into(), ext: ".bin".into(), base: "Test.bin".into(), action: Action::Data(vec![1, 0, 2]) };
        let original = d.join("Test.bin");
        fs::write(&original, b"original").unwrap();
        let data = try_create_kind(&d, &k).unwrap();
        assert_eq!(data, "Test (2).bin");
        assert_eq!(fs::read(d.join(data)).unwrap(), [1, 0, 2]);
        k.action = Action::Template(original.to_string_lossy().into_owned());
        let copy = try_create_kind(&d, &k).unwrap();
        assert_eq!(copy, "Test (3).bin");
        assert_eq!(fs::read(d.join(copy)).unwrap(), b"original");
        assert_eq!(fs::read(&original).unwrap(), b"original");
        k.action = Action::Template(d.join("missing").to_string_lossy().into_owned());
        assert!(try_create_kind(&d, &k).is_err());
        assert!(!d.join("Test (4).bin").exists());
        fs::remove_dir_all(d).unwrap();
    }

    fn sz(vals: &mut Vec<(String, u32, Vec<u8>)>, name: &str, s: &str) {
        let b: Vec<u8> = s.encode_utf16().flat_map(|c| c.to_le_bytes()).chain([0, 0]).collect();
        vals.push((name.into(), 1, b));
    }

    #[test]
    fn parses_the_creation_methods_shellnew_uses() {
        let mut v = vec![];
        sz(&mut v, "NullFile", "");
        assert_eq!(parse_action(&v), Some(Action::Empty));

        let mut v = vec![];
        sz(&mut v, "FileName", "excel12.xlsx");
        assert_eq!(parse_action(&v), Some(Action::Template("excel12.xlsx".into())));

        let v = vec![("Data".to_string(), 3, vec![1, 2, 3])];
        assert_eq!(parse_action(&v), Some(Action::Data(vec![1, 2, 3])));

        let mut v = vec![];
        sz(&mut v, "NullFile", "");
        sz(&mut v, "Handler", "{ceefea1b-3e29-4ef1-b34c-fec79c4f70af}");
        assert_eq!(parse_action(&v), None, "shell extension handlers cannot be made by us");

        let mut v = vec![];
        sz(&mut v, "Command", "x.exe %1");
        assert_eq!(parse_action(&v), None);
    }

    #[test]
    fn only_folder_shows_the_active_binding() {
        use atrium_common::shortcuts::{Action::ExplorerNewFolder, MOD_ALT, MOD_CONTROL, NONE, Shortcut};
        let mut k = Kind { label: "Folder".into(), ext: String::new(), base: String::new(), action: Action::Directory };
        assert_eq!(menu_label_for(&k, atrium_common::shortcuts::defaults()[ExplorerNewFolder as usize]), "Folder\tCtrl+Shift+N");
        let key = Shortcut::new(MOD_CONTROL | MOD_ALT, 0x4A);
        assert_eq!(menu_label_for(&k, key), "Folder\tCtrl+Alt+J");
        assert_eq!(menu_label_for(&k, NONE), "Folder");
        k.action = Action::Empty;
        assert_eq!(menu_label_for(&k, key), "Folder");
    }


    #[test]
    fn names_and_template_paths() {
        assert_eq!(expand_env(r"%SystemRoot%\ShellNew\x.txt"), format!(r"{}\ShellNew\x.txt", env::var("SystemRoot").unwrap_or_else(|_| r"C:\Windows".into())));
        assert_eq!(expand_env("no vars"), "no vars");
        assert_eq!(format!("{}{}", "New ", ".txt"), "New .txt");
        #[cfg(test)]
        assert!(kinds().iter().any(|k| k.is_folder()));
    }
}
