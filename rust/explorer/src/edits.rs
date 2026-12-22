//! rust-explorer: the subclassed edit boxes.
//! (split out of main.rs; shares its items through `super::*`).

use super::*;

/// F4 / Ctrl+L / Alt+D: the address box, its text selected.
pub(super) fn address_focus() {
    let edit = ST.with_borrow(|st| st.edit);
    unsafe {
        ShowWindow(edit, SW_SHOW);
        SetFocus(edit);
    }
    put(edit, EM_SETSEL, 0, -1);
}

/// Updates the address box's search cue text and width for the active search scope.
pub(super) fn update_search_hint() {
    let (edit, tab) = ST.with_borrow(|st| (st.edit, st.tab));
    let hint = w(&search_hint(ui::search_scope(), &cur_dir()));
    unsafe { SendMessageW(edit, 0x1501, 1, hint.as_ptr() as isize) }; // EM_SETCUEBANNER, shown while focused too
    ui::place_edit(tab);
    unsafe { InvalidateRect(tab, ptr::null(), 0) };
}

/// Address box in search mode: empty, a grey hint says what typing does (a "?" in front still works, for those used to it).
pub(super) fn search_focus() {
    let edit = ST.with_borrow(|st| st.edit);
    ui::set_asking(true);
    unsafe {
        SetWindowTextW(edit, w("").as_ptr());
        SetFocus(edit);
    }
    ui::set_asking(true); // SetFocus ran the focus handlers; the box is still taking a search
    update_search_hint();
}

/// Trace of the icon drags (%TEMP%\rx-drag.log), to find out where one stops working. Cheap: a few lines per drag.
pub(super) fn drag_log(s: &str) {
    use std::io::Write;
    let p = std::env::temp_dir().join("rx-drag.log");
    if let Ok(mut f) = fs::OpenOptions::new().create(true).append(true).open(p) { let _ = writeln!(f, "{s}"); }
}

/// Ctrl+Backspace in an edit box (it arrives as WM_CHAR 0x7F): deletes back to the start of the previous word.
pub(super) unsafe fn delete_word(h: HWND) {
    unsafe {
        let (mut a, mut b) = (0u32, 0u32);
        SendMessageW(h, EM_GETSEL, &mut a as *mut u32 as usize, &mut b as *mut u32 as isize);
        if a == b {
            let n = GetWindowTextLengthW(h) as usize;
            let mut buf = vec![0u16; n + 1];
            GetWindowTextW(h, buf.as_mut_ptr(), n as i32 + 1);
            let mut i = a as usize;
            while i > 0 && buf[i - 1] == b' ' as u16 { i -= 1; }
            while i > 0 && buf[i - 1] != b' ' as u16 { i -= 1; }
            SendMessageW(h, EM_SETSEL, i, a as isize);
        }
        SendMessageW(h, EM_REPLACESEL, 1, w("").as_ptr() as isize);
    }
}

/// Rename box subclass: Ctrl+Backspace plus layered-desktop refresh while typing.
pub(super) unsafe extern "system" fn label_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    unsafe {
        if m == WM_WINDOWPOSCHANGING && !desk() {
            ui::clamp_rename_pos(lp);
        }
        if m == WM_CHAR && wp == 0x7F {
            delete_word(h);
            if desk() { desk_alpha::request_render(ST.with_borrow(|st| st.list)); }
            return 0;
        }
        if m == WM_LABEL_FULL {
            // the thumbnail view shows a shortened label: replace what the list put in the box with the whole name
            let (name, sel) = wm::LABEL_FULL.take(wp);
            SetWindowTextW(h, name.as_ptr());
            SendMessageW(h, EM_SETSEL, 0, sel as isize);
            return 1;
        }
        let r = CallWindowProcW(std::mem::transmute::<isize, WNDPROC>(LABEL_OLD.load(std::sync::atomic::Ordering::Relaxed)), h, m, wp, lp);
        if desk() && matches!(m, WM_CHAR | WM_KEYDOWN | WM_KEYUP | WM_PASTE | WM_CUT) { desk_alpha::request_render(ST.with_borrow(|st| st.list)); }
        r
    }
}

pub(super) const TYPED_TIMER: usize = 13;

/// A short pause in typing a search: its hits are listed while the box stays open (Enter goes to the list).
pub(super) fn search_typed(h: HWND) {
    if !ui::asking() { return; }
    let (edit, tab) = ST.with_borrow(|st| (st.edit, st.tab));
    let mut buf = vec![0u16; unsafe { GetWindowTextLengthW(edit) } as usize + 1];
    let n = unsafe { GetWindowTextW(edit, buf.as_mut_ptr(), buf.len() as i32) } as usize;
    let text = String::from_utf16_lossy(&buf[..n]);
    let q = text.trim().trim_matches('"').trim_start_matches('?').trim();
    let now = ui::search_query();
    if now.as_deref().unwrap_or("") == q || q.chars().count() == 1 { return; } // one letter is in nearly every name
    if q.is_empty() {
        load(h, cur_dir());
        unsafe { SetWindowTextW(edit, w("").as_ptr()) }; // load wrote the folder's path into the box
        update_search_hint();
    } else {
        search(h, q);
    }
    if now.is_none() || q.is_empty() {
        // the folder's list and the hits have other tool buttons beside the box
        ui::place_edit(tab);
        unsafe {
            InvalidateRect(tab, ptr::null(), 0);
            if GetFocus() != edit {
                SetFocus(edit);
                ui::set_asking(true);
                put(edit, EM_SETSEL, usize::MAX, -1);
            }
        }
    }
}

/// Address bar subclass: Enter / Esc go to the main window, everything else is the normal edit control.
pub(super) unsafe extern "system" fn edit_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    unsafe {
        if matches!(wp, 13 | 27) && matches!(m, WM_KEYDOWN | WM_CHAR) {
            if m == WM_KEYDOWN { PostMessageW(GetAncestor(h, GA_ROOT), WM_GO, wp, 0); }
            return 0; // WM_CHAR swallowed so there is no beep
        }
        if m == WM_CHAR && wp == 0x7F { delete_word(h); return 0; }
        let r = CallWindowProcW(std::mem::transmute::<isize, WNDPROC>(EDIT_OLD.load(std::sync::atomic::Ordering::Relaxed)), h, m, wp, lp);
        if ui::asking() && matches!(m, WM_CHAR | WM_KEYDOWN | WM_PASTE | WM_CUT | WM_CLEAR | WM_UNDO) {
            SetTimer(GetAncestor(h, GA_ROOT), TYPED_TIMER, 140, None);
        }
        r
    }
}
