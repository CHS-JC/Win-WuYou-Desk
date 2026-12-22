//! What Atrium's Rust programs share: where their files are, the interface language, colours, keys, small Win32 helpers.
//! Most of it began as WinRust's `common` crate (see NOTICE.md); everything of it that installs, writes the registry or
//! changes Windows' settings was left out.
use std::{path::PathBuf, sync::OnceLock};

pub mod fg;
pub mod files;
pub mod find;
pub mod json;
pub mod motion;
pub mod place;
pub mod reg;
pub mod shortcuts;
pub mod style;
pub mod touch;
pub mod window_list;

/// Atrium's own data folder, %LOCALAPPDATA%\Atrium. Everything these programs keep is in it, so deleting it (what
/// Uninstall.ps1 does) leaves nothing behind.
pub fn atrium_dir() -> PathBuf {
    // tests and trials can use a folder of their own
    if let Some(d) = std::env::var_os("ATRIUM_DATA_DIR") {
        return PathBuf::from(d);
    }
    PathBuf::from(std::env::var_os("LOCALAPPDATA").unwrap_or_default()).join("Atrium")
}

/// The file manager's settings: %LOCALAPPDATA%\Atrium\files\`name`.
pub fn files_dir() -> PathBuf {
    atrium_dir().join("files")
}

pub const THIS_PC: &str = "shell:MyComputerFolder";

pub fn is_this_pc_address(address: &str) -> bool {
    [THIS_PC, "::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", "shell:::{20D04FE0-3AEA-1069-A2D8-08002B30309D}"]
        .iter().any(|known| address.eq_ignore_ascii_case(known))
}

/// The UI languages. The Windows display language by default (English if untranslated).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Lang {
    En,
    Ru,
    Ja,
    Pt,
    Zh,
    /// Czech: texts without `cs:` show the English one (#259).
    Cs,
    Es,
    De,
    Fr,
    Tr,
    ZhTw,
    Ko,
    Uk,
}

impl Lang {
    /// The language of a code or a lang.txt line (`en`, `ru`, `ja`, `pt`, `zh`, `uk`; `zh-CN` and `zh_CN` work too).
    pub fn parse(s: &str) -> Lang {
        let s = s.strip_prefix('\u{feff}').unwrap_or(s).trim().to_ascii_lowercase().replace('_', "-");
        if ["zh-tw", "zh-hk", "zh-mo", "zh-hant"].iter().any(|p| s.starts_with(p)) {
            return Lang::ZhTw;
        }
        match s.get(..2) {
            Some("ru") => Lang::Ru,
            Some("ja") => Lang::Ja,
            Some("pt") => Lang::Pt,
            Some("zh") => Lang::Zh,
            Some("cs") => Lang::Cs,
            Some("tr") => Lang::Tr,
            Some("fr") => Lang::Fr,
            Some("de") => Lang::De,
            Some("es") => Lang::Es,
            Some("ko") => Lang::Ko,
            Some("uk") => Lang::Uk,
            _ => Lang::En,
        }
    }
}

/// The interface language: Atrium's `language` setting, else Windows' display language. Read once, at the first text.
/// In code that has unit tests use `lang!()` instead: it is always Russian under `cargo test`.
pub fn lang() -> Lang {
    static LANG: OnceLock<Lang> = OnceLock::new();
    *LANG.get_or_init(|| {
        let set = std::fs::read_to_string(atrium_dir().join("settings.json")).ok().and_then(|s| json::text(&s, "language"));
        match set.as_deref() {
            None | Some("" | "auto") => lang_of_langid(unsafe { windows_sys::Win32::Globalization::GetUserDefaultUILanguage() }),
            Some(code) => Lang::parse(code),
        }
    })
}

/// The language of a Windows LANGID, by its primary language (the low 10 bits).
fn lang_of_langid(id: u16) -> Lang {
    match id & 0x3FF {
        0x19 => Lang::Ru,
        0x11 => Lang::Ja,
        0x16 => Lang::Pt,
        0x04 if matches!(id >> 10, 1 | 3 | 5) => Lang::ZhTw, // Taiwan, Hong Kong, Macau
        0x04 => Lang::Zh,
        0x05 => Lang::Cs,
        0x1F => Lang::Tr,
        0x0C => Lang::Fr,
        0x07 => Lang::De,
        0x0A => Lang::Es,
        0x12 => Lang::Ko,
        0x22 => Lang::Uk,
        _ => Lang::En,
    }
}

#[test]
fn language_file_accepts_utf8_bom_without_losing_chinese() {
    assert_eq!(Lang::parse(std::str::from_utf8(b"\xef\xbb\xbfzh").unwrap()), Lang::Zh);
    assert_eq!(Lang::parse(std::str::from_utf8(b"\xef\xbb\xbfzh-TW\r\n").unwrap()), Lang::ZhTw);
    assert_eq!(Lang::parse(" zh_CN\r\n"), Lang::Zh);
    assert_eq!(Lang::parse("zh-Hant"), Lang::ZhTw);
}

#[test]
fn langid_maps_to_ui_language() {
    assert_eq!(lang_of_langid(0x0419), Lang::Ru); // ru-RU
    assert_eq!(lang_of_langid(0x0411), Lang::Ja);
    assert_eq!(lang_of_langid(0x0416), Lang::Pt); // pt-BR
    assert_eq!(lang_of_langid(0x0816), Lang::Pt); // pt-PT
    assert_eq!(lang_of_langid(0x0804), Lang::Zh); // zh-CN
    assert_eq!(lang_of_langid(0x0409), Lang::En);
    assert_eq!(lang_of_langid(0x0405), Lang::Cs); // cs-CZ
    assert_eq!(lang_of_langid(0x0C0A), Lang::Es); // es-ES
    assert_eq!(lang_of_langid(0x0407), Lang::De); // de-DE
    assert_eq!(lang_of_langid(0x040C), Lang::Fr); // fr-FR
    assert_eq!(lang_of_langid(0x041F), Lang::Tr); // tr-TR
    assert_eq!(lang_of_langid(0x0404), Lang::ZhTw); // zh-TW
    assert_eq!(lang_of_langid(0x0C04), Lang::ZhTw); // zh-HK
    assert_eq!(lang_of_langid(0x0412), Lang::Ko); // ko-KR
    assert_eq!(lang_of_langid(0x0422), Lang::Uk); // uk-UA
}

/// `lang!()`: the current `Lang`. `cfg!(test)` is checked in the calling crate, so its unit tests keep their Russian expectations.
#[macro_export]
macro_rules! lang {
    () => {
        if cfg!(test) { $crate::Lang::Ru } else { $crate::lang() }
    };
}

/// `en!()`: true for English only.
#[macro_export]
macro_rules! en {
    () => {
        $crate::lang!() == $crate::Lang::En
    };
}

/// `dot!()`: true where the decimal separator is a dot (English, Japanese, Chinese); Russian and Portuguese use a comma.
#[macro_export]
macro_rules! dot {
    () => {
        matches!($crate::lang!(), $crate::Lang::En | $crate::Lang::Ja | $crate::Lang::Zh | $crate::Lang::ZhTw | $crate::Lang::Ko)
    };
}

/// `t!("русский", "english", ja: "日本語", pt: "português", ..)`: a text in the current language. The named arms are
/// optional, in any order; a language without its arm shows the English text.
#[macro_export]
macro_rules! t {
    ($ru:expr, $en:expr $(, $k:ident : $v:expr)* $(,)?) => {{
        let l = $crate::lang!();
        #[allow(clippy::never_loop)]
        'text: loop {
            $( if l == $crate::__lang!($k) { break 'text $v; } )*
            break 'text if l == $crate::Lang::Ru { $ru } else { $en };
        }
    }};
}

/// `tf!("русский {}", "english {}", ja: "日本語 {}", .., args...)`: format! in the current language (all templates are
/// checked at compile time). A language without its arm uses the English one.
#[macro_export]
macro_rules! tf {
    // collect the named arms one by one (a repetition cannot be followed by the format arguments)
    (@arms $ru:literal $en:literal [$($acc:tt)*] , $k:ident : $v:literal $($rest:tt)*) => {
        $crate::tf!(@arms $ru $en [$($acc)* ($k $v)] $($rest)*)
    };
    (@arms $ru:literal $en:literal $arms:tt $($args:tt)*) => {
        $crate::tf!(@pick $ru $en $arms [$($args)*])
    };
    // the arguments travel as one tree, so that each arm can repeat them
    (@pick $ru:literal $en:literal [$(($k:ident $v:literal))*] $args:tt) => {{
        let l = $crate::lang!();
        #[allow(clippy::never_loop)]
        'text: loop {
            $( if l == $crate::__lang!($k) { break 'text $crate::tf!(@fmt $v $args); } )*
            break 'text if l == $crate::Lang::Ru { $crate::tf!(@fmt $ru $args) } else { $crate::tf!(@fmt $en $args) };
        }
    }};
    (@fmt $f:literal [$(, $a:expr)* $(,)?]) => {
        format!($f $(, $a)*)
    };
    ($ru:literal, $en:literal $($rest:tt)*) => {
        $crate::tf!(@arms $ru $en [] $($rest)*)
    };
}

/// The language a `t!`/`tf!` arm is named after.
#[doc(hidden)]
#[macro_export]
macro_rules! __lang {
    (ja) => { $crate::Lang::Ja };
    (pt) => { $crate::Lang::Pt };
    (zh) => { $crate::Lang::Zh };
    (cs) => { $crate::Lang::Cs };
    (tw) => { $crate::Lang::ZhTw };
    (ko) => { $crate::Lang::Ko };
    (tr) => { $crate::Lang::Tr };
    (fr) => { $crate::Lang::Fr };
    (de) => { $crate::Lang::De };
    (es) => { $crate::Lang::Es };
    (uk) => { $crate::Lang::Uk };
}
