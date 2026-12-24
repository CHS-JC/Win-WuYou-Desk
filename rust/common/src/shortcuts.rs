//! The keys of the file manager's and the task manager's own windows. They are those of Windows' programs, so nothing has to be learned again.
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{GetKeyState, VK_CONTROL, VK_LWIN, VK_MENU, VK_RWIN, VK_SHIFT};

pub const MOD_ALT: u32 = 1;
pub const MOD_CONTROL: u32 = 2;
pub const MOD_SHIFT: u32 = 4;
pub const MOD_WIN: u32 = 8;

#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Shortcut {
    pub mods: u32,
    pub vk: u32,
}

/// A disabled shortcut.
pub const NONE: Shortcut = Shortcut { mods: 0, vk: 0 };

impl Shortcut {
    pub const fn new(mods: u32, vk: u32) -> Self {
        Shortcut { mods, vk }
    }
    pub const fn is_none(self) -> bool {
        self.vk == 0
    }
    pub fn matches(self, mods: u32, vk: u32) -> bool {
        !self.is_none() && self.mods == (mods & 0xF) && self.vk == vk
    }
    /// As menus show it: "Ctrl+Shift+N". Letters, digits and function keys only; other keys have no text.
    pub fn format(self) -> String {
        let key = match self.vk {
            0x30..=0x39 | 0x41..=0x5A => (self.vk as u8 as char).to_string(),
            0x70..=0x87 => format!("F{}", self.vk - 0x6F),
            _ => return String::new(),
        };
        let held = [(MOD_WIN, "Win+"), (MOD_CONTROL, "Ctrl+"), (MOD_ALT, "Alt+"), (MOD_SHIFT, "Shift+")];
        held.iter().filter(|(m, _)| self.mods & m != 0).map(|(_, n)| *n).chain([key.as_str()]).collect()
    }
}

pub fn is_modifier_vk(vk: u32) -> bool {
    matches!(vk, 0x10 | 0x11 | 0x12 | 0xA0..=0xA5 | 0x5B | 0x5C)
}

macro_rules! actions {
    ($( $v:ident = ($m:expr, $k:expr), )*) => {
        #[derive(Clone, Copy, PartialEq, Eq, Debug)]
        #[repr(usize)]
        pub enum Action { $($v),* }
        pub const ALL: [Action; [$(Action::$v),*].len()] = [$(Action::$v),*];
        const KEYS: Table = [$(Shortcut::new($m, $k)),*];
    };
}

actions! {
    ExplorerNewTab = (MOD_CONTROL, 0x54),
    ExplorerCloseTab = (MOD_CONTROL, 0x57),
    ExplorerNextTab = (MOD_CONTROL, 0x09),
    ExplorerNewFolder = (MOD_CONTROL | MOD_SHIFT, 0x4E),
    ExplorerSearch = (MOD_CONTROL, 0x46),
    ExplorerAddress = (MOD_CONTROL, 0x4C),
    ExplorerToggleHidden = (MOD_CONTROL, 0x48),
    ExplorerToggleView = (MOD_CONTROL, 0x4D),
    ExplorerRename = (0, 0x71),
    ExplorerDelete = (0, 0x2E),
    ExplorerUndo = (MOD_CONTROL, 0x5A),
    ExplorerRedo = (MOD_CONTROL, 0x59),
    ExplorerCopyPath = (MOD_CONTROL | MOD_SHIFT, 0x43),
    ExplorerPasteShortcut = (MOD_CONTROL | MOD_SHIFT, 0x56),
    ExplorerRefresh = (0, 0x74),
    ExplorerQuickLook = (0, 0x20),
    ExplorerParent = (0, 0x08),
    ExplorerBack = (MOD_ALT, 0x25),
    ExplorerForward = (MOD_ALT, 0x27),
    ExplorerProperties = (MOD_ALT, 0x0D),
    ExplorerFullscreen = (0, 0x7A),
    TaskmgrSearch = (MOD_CONTROL, 0x46),
    TaskmgrEndTask = (0, 0x2E),
    TaskmgrRefresh = (0, 0x74),
}

pub type Table = [Shortcut; ALL.len()];

pub fn defaults() -> Table {
    KEYS
}

pub fn snapshot() -> Table {
    KEYS
}

pub fn get(a: Action) -> Shortcut {
    KEYS[a as usize]
}

/// The MOD_* bits of the modifier keys held as the message being handled was posted.
pub fn current_mods() -> u32 {
    let down = |k: u16| unsafe { GetKeyState(k as i32) } < 0;
    let mut m = 0;
    if down(VK_MENU) { m |= MOD_ALT; }
    if down(VK_CONTROL) { m |= MOD_CONTROL; }
    if down(VK_SHIFT) { m |= MOD_SHIFT; }
    if down(VK_LWIN) || down(VK_RWIN) { m |= MOD_WIN; }
    m
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn no_two_actions_of_a_program_share_a_key() {
        let of_tasks = |i: usize| format!("{:?}", ALL[i]).starts_with("Taskmgr");
        for (i, a) in KEYS.iter().enumerate() {
            let clash = (i + 1..KEYS.len()).any(|j| of_tasks(i) == of_tasks(j) && !a.is_none() && *a == KEYS[j]);
            assert!(!clash, "{:?}", ALL[i]);
        }
    }
}
