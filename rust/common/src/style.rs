//! How Atrium's file manager looks: two quiet palettes that follow Windows' app theme, one accent, Segoe's variable face.
use std::sync::{OnceLock, atomic::{AtomicU8, Ordering::Relaxed}};
use crate::reg;

/// Colours as COLORREF (0x00BBGGRR), as GDI wants them.
#[derive(Clone, Copy)]
pub struct Pal {
    pub bg: u32,
    pub line: u32,
    pub hover: u32,
    pub active: u32,
    pub accent: u32,
    pub text: u32,
    pub dim: u32,
}

pub const fn rgb(r: u8, g: u8, b: u8) -> u32 {
    r as u32 | (g as u32) << 8 | (b as u32) << 16
}

/// Window grey under white content, hairlines instead of boxes.
pub const LIGHT: Pal = Pal { bg: rgb(246, 246, 248), line: rgb(226, 226, 231), hover: rgb(234, 234, 238), active: rgb(222, 223, 229), accent: rgb(0, 122, 255), text: rgb(29, 29, 31), dim: rgb(110, 110, 118) };
pub const DARK: Pal = Pal { bg: rgb(38, 38, 41), line: rgb(56, 56, 60), hover: rgb(52, 52, 56), active: rgb(66, 66, 71), accent: rgb(10, 132, 255), text: rgb(242, 242, 247), dim: rgb(158, 158, 166) };

pub const BAD: u32 = rgb(255, 69, 58);

static THEME: AtomicU8 = AtomicU8::new(0); // 0 not read yet, 1 light, 2 dark

fn read_theme() -> u8 {
    match reg::get_dword(r"HKCU\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "AppsUseLightTheme") {
        Some(0) => 2,
        _ => 1,
    }
}

pub fn light() -> bool {
    if THEME.load(Relaxed) == 0 { THEME.store(read_theme(), Relaxed); }
    THEME.load(Relaxed) == 1
}

/// Windows announced a change: true when its app theme is another one now.
pub fn refresh_windows_look() -> bool {
    let now = read_theme();
    THEME.swap(now, Relaxed) != now
}

pub fn pal() -> &'static Pal {
    if light() { &LIGHT } else { &DARK }
}

/// The surface the files lie on.
pub fn content() -> u32 {
    if light() { rgb(255, 255, 255) } else { rgb(30, 30, 32) }
}

/// `a` moved toward `b` by `t` (0..1), per channel.
pub fn mix(a: u32, b: u32, t: f32) -> u32 {
    let ch = |s: u32| {
        let (x, y) = (((a >> s) & 255) as f32, ((b >> s) & 255) as f32);
        (x + (y - x) * t.clamp(0.0, 1.0)).round() as u32
    };
    ch(0) | ch(8) << 8 | ch(16) << 16
}

fn font_file(name: &str) -> bool {
    let windir = std::env::var_os("SystemRoot").unwrap_or_else(|| r"C:\Windows".into());
    std::path::PathBuf::from(windir).join("Fonts").join(name).is_file()
}

pub fn ui_face() -> &'static str {
    static F: OnceLock<bool> = OnceLock::new();
    if *F.get_or_init(|| font_file("SegUIVar.ttf")) { "Segoe UI Variable Text" } else { "Segoe UI" }
}

/// Segoe Fluent Icons (Windows 11) or Segoe MDL2 Assets, with the same code points.
pub fn icon_face() -> &'static str {
    static F: OnceLock<bool> = OnceLock::new();
    if *F.get_or_init(|| font_file("SegoeIcons.ttf")) { "Segoe Fluent Icons" } else { "Segoe MDL2 Assets" }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn luminance(c: u32) -> f64 {
        let ch = |s: u32| {
            let v = ((c >> s) & 255) as f64 / 255.0;
            if v <= 0.03928 { v / 12.92 } else { ((v + 0.055) / 1.055).powf(2.4) }
        };
        0.2126 * ch(0) + 0.7152 * ch(8) + 0.0722 * ch(16)
    }

    #[test]
    fn text_is_readable_on_every_surface() {
        for (p, content) in [(LIGHT, rgb(255, 255, 255)), (DARK, rgb(30, 30, 32))] {
            for back in [p.bg, p.hover, p.active, content] {
                let contrast = |c: u32| {
                    let (a, b) = (luminance(c), luminance(back));
                    (a.max(b) + 0.05) / (a.min(b) + 0.05)
                };
                assert!(contrast(p.text) >= 7.0, "{}", contrast(p.text));
                assert!(contrast(p.dim) >= 3.0, "{}", contrast(p.dim));
            }
        }
    }
}
