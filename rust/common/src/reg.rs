//! Reading the registry. There is no function here that writes it: WuYou leaves Windows' own settings alone.
use windows_sys::Win32::System::Registry::{HKEY, HKEY_CLASSES_ROOT, HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE, KEY_READ, REG_EXPAND_SZ, REG_SZ, RegCloseKey, RegOpenKeyExW, RegQueryValueExW};

fn w(s: &str) -> Vec<u16> {
    s.encode_utf16().chain([0]).collect()
}

/// `HKLM\x` -> (HKEY_LOCAL_MACHINE, "x" as UTF-16). None for an unknown root.
fn split(path: &str) -> Option<(HKEY, Vec<u16>)> {
    let (root, sub) = path.split_once('\\').unwrap_or((path, ""));
    let root = match root.to_ascii_uppercase().as_str() {
        "HKLM" => HKEY_LOCAL_MACHINE,
        "HKCU" => HKEY_CURRENT_USER,
        "HKCR" => HKEY_CLASSES_ROOT,
        _ => return None,
    };
    Some((root, w(sub)))
}

pub fn raw(path: &str, name: &str) -> Option<(u32, Vec<u8>)> {
    let (root, sub) = split(path)?;
    let name = w(name);
    unsafe {
        let mut k = std::ptr::null_mut();
        if RegOpenKeyExW(root, sub.as_ptr(), 0, KEY_READ, &mut k) != 0 {
            return None;
        }
        let (mut ty, mut len) = (0u32, 0u32);
        let mut found = None;
        if RegQueryValueExW(k, name.as_ptr(), std::ptr::null(), &mut ty, std::ptr::null_mut(), &mut len) == 0 {
            let mut b = vec![0u8; len as usize];
            if RegQueryValueExW(k, name.as_ptr(), std::ptr::null(), &mut ty, b.as_mut_ptr(), &mut len) == 0 {
                b.truncate(len as usize);
                found = Some((ty, b));
            }
        }
        RegCloseKey(k);
        found
    }
}

pub fn exists(path: &str) -> bool {
    let Some((root, sub)) = split(path) else { return false };
    let mut k = std::ptr::null_mut();
    let ok = unsafe { RegOpenKeyExW(root, sub.as_ptr(), 0, KEY_READ, &mut k) } == 0;
    if ok { unsafe { RegCloseKey(k) }; }
    ok
}

/// The names of a key's subkeys, read natively (empty when it has none or cannot be opened).
pub fn subkeys(path: &str) -> Vec<String> {
    use windows_sys::Win32::System::Registry::*;
    let Some((root, sub)) = split(path) else { return vec![] };
    let mut out = vec![];
    let mut name = [0u16; 256]; // key names are at most 255 characters
    unsafe {
        let mut k = std::ptr::null_mut();
        if RegOpenKeyExW(root, sub.as_ptr(), 0, KEY_READ, &mut k) != 0 {
            return out;
        }
        for i in 0.. {
            let mut len = name.len() as u32;
            if RegEnumKeyExW(k, i, name.as_mut_ptr(), &mut len, std::ptr::null(), std::ptr::null_mut(), std::ptr::null_mut(), std::ptr::null_mut()) != 0 {
                break;
            }
            out.push(String::from_utf16_lossy(&name[..len as usize]));
        }
        RegCloseKey(k);
    }
    out
}

/// Every value of a key as (name, type, data); empty when the key is missing.
pub fn values(path: &str) -> Vec<(String, u32, Vec<u8>)> {
    use windows_sys::Win32::{Foundation::ERROR_MORE_DATA, System::Registry::*};
    let mut v = vec![];
    let Some((root, sub)) = split(path) else { return v };
    unsafe {
        let mut k = std::ptr::null_mut();
        if RegOpenKeyExW(root, sub.as_ptr(), 0, KEY_READ, &mut k) != 0 {
            return v;
        }
        let (mut name, mut data) = (vec![0u16; 16384], vec![0u8; 4096]); // 16383 chars = the longest value name
        let mut i = 0;
        loop {
            let (mut nl, mut dl, mut ty) = (name.len() as u32, data.len() as u32, 0u32);
            let rc = RegEnumValueW(k, i, name.as_mut_ptr(), &mut nl, std::ptr::null(), &mut ty, data.as_mut_ptr(), &mut dl);
            if rc == ERROR_MORE_DATA {
                data.resize(dl as usize + 2, 0); // a big value: grow and read this index again
                continue;
            }
            if rc != 0 {
                break; // ERROR_NO_MORE_ITEMS
            }
            v.push((String::from_utf16_lossy(&name[..nl as usize]), ty, data[..dl as usize].to_vec()));
            i += 1;
        }
        RegCloseKey(k);
    }
    v
}

/// REG_SZ / REG_EXPAND_SZ data as text (as stored: %VARS% not expanded); None for other types.
pub fn text(ty: u32, b: &[u8]) -> Option<String> {
    (ty == REG_SZ || ty == REG_EXPAND_SZ).then(|| {
        let u: Vec<u16> = b.as_chunks::<2>().0.iter().map(|c| u16::from_le_bytes(*c)).collect();
        String::from_utf16_lossy(&u).trim_end_matches('\0').to_string()
    })
}

/// A REG_SZ / REG_EXPAND_SZ (as stored: %VARS% not expanded); None when missing or of another type.
pub fn get_text(path: &str, name: &str) -> Option<String> {
    raw(path, name).and_then(|(ty, b)| text(ty, &b))
}

/// A REG_DWORD; None when missing or of another type.
pub fn get_dword(path: &str, name: &str) -> Option<u32> {
    raw(path, name).and_then(|(ty, b)| (ty == 4 && b.len() >= 4).then(|| u32::from_le_bytes([b[0], b[1], b[2], b[3]])))
}
