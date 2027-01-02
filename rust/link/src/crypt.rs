//! What goes between the phone and the PC is sealed with one key, which only the QR code carries: ChaCha20-Poly1305, a
//! fresh nonce each time. An answer is bound to the request it belongs to, a request is taken once (`Desk::fresh`).
//! The page (page.html) does the same in JavaScript, since browsers offer no cryptography to a page without https.
use chacha20poly1305::{ChaCha20Poly1305, KeyInit, aead::{Aead, Payload}};
use std::path::Path;

pub type Key = [u8; 32];
pub type Nonce = [u8; 12];

pub fn random<const N: usize>() -> [u8; N] {
    let mut b = [0; N];
    getrandom::fill(&mut b).expect("Windows gives random numbers");
    b
}

/// nonce, then the sealed text with its tag.
pub fn seal(key: &Key, bound: &[u8], plain: &[u8]) -> Vec<u8> {
    let nonce: Nonce = random();
    let mut out = nonce.to_vec();
    out.extend(ChaCha20Poly1305::new(key.into()).encrypt((&nonce).into(), Payload { msg: plain, aad: bound }).expect("short enough"));
    out
}

pub fn open(key: &Key, bound: &[u8], sealed: &[u8]) -> Option<(Nonce, Vec<u8>)> {
    let (nonce, rest) = sealed.split_first_chunk::<12>()?;
    let plain = ChaCha20Poly1305::new(key.into()).decrypt(nonce.into(), Payload { msg: rest, aad: bound }).ok()?;
    Some((*nonce, plain))
}

pub fn base64url(bytes: &[u8]) -> String {
    const ABC: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    let mut out = String::new();
    for c in bytes.chunks(3) {
        let n = u32::from(c[0]) << 16 | u32::from(*c.get(1).unwrap_or(&0)) << 8 | u32::from(*c.get(2).unwrap_or(&0));
        for i in 0..=c.len() {
            out.push(ABC[(n >> (18 - 6 * i) & 63) as usize] as char);
        }
    }
    out
}

/// The key of this PC and this user. Kept, so a phone that was here before finds its way back without a new code.
pub fn load_key(file: &Path) -> Key {
    std::fs::read(file).ok().and_then(|b| unprotect(&b)).and_then(|b| b.try_into().ok()).unwrap_or_else(|| new_key(file))
}

pub fn new_key(file: &Path) -> Key {
    let key: Key = random();
    if let Some(b) = protect(&key) {
        let _ = std::fs::write(file, b);
    }
    key
}

/// Sealed by Windows for this user alone: no other user of the PC, and nobody with the disk, can read it.
#[cfg(windows)]
fn data_protection(bytes: &[u8], seal: bool) -> Option<Vec<u8>> {
    use windows_sys::Win32::{Foundation::LocalFree, Security::Cryptography::*};
    let input = CRYPT_INTEGER_BLOB { cbData: bytes.len() as u32, pbData: bytes.as_ptr() as *mut u8 };
    let mut out = CRYPT_INTEGER_BLOB { cbData: 0, pbData: std::ptr::null_mut() };
    unsafe {
        let ok = if seal {
            CryptProtectData(&input, std::ptr::null(), std::ptr::null(), std::ptr::null(), std::ptr::null(), CRYPTPROTECT_UI_FORBIDDEN, &mut out)
        } else {
            CryptUnprotectData(&input, std::ptr::null_mut(), std::ptr::null(), std::ptr::null(), std::ptr::null(), CRYPTPROTECT_UI_FORBIDDEN, &mut out)
        };
        if ok == 0 || out.pbData.is_null() { return None; }
        let v = std::slice::from_raw_parts(out.pbData, out.cbData as usize).to_vec();
        LocalFree(out.pbData.cast());
        Some(v)
    }
}
#[cfg(windows)]
fn protect(b: &[u8]) -> Option<Vec<u8>> { data_protection(b, true) }
#[cfg(windows)]
fn unprotect(b: &[u8]) -> Option<Vec<u8>> { data_protection(b, false) }
#[cfg(not(windows))]
fn protect(b: &[u8]) -> Option<Vec<u8>> { Some(b.to_vec()) }
#[cfg(not(windows))]
fn unprotect(b: &[u8]) -> Option<Vec<u8>> { Some(b.to_vec()) }

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn opens_only_what_was_sealed_for_it() {
        let key: Key = random();
        let s = seal(&key, b"up", b"hello");
        assert_eq!(open(&key, b"up", &s).unwrap().1, b"hello");
        assert!(open(&key, b"down", &s).is_none());
        assert!(open(&random(), b"up", &s).is_none());
        let mut bent = s.clone();
        *bent.last_mut().unwrap() ^= 1;
        assert!(open(&key, b"up", &bent).is_none());
        assert!(open(&key, b"up", &s[..8]).is_none());
        assert_ne!(seal(&key, b"up", b"hello"), s);
    }

    #[test]
    fn writes_base64url() {
        assert_eq!(base64url(b"\xff\xef\x00"), "_-8A");
        assert_eq!(base64url(b"ab"), "YWI");
        assert_eq!(base64url(&[0; 32]).len(), 43);
    }

    #[test]
    fn keeps_the_key() {
        let f = std::env::temp_dir().join(format!("wuyou-link-key-{}", std::process::id()));
        let a = new_key(&f);
        assert_eq!(load_key(&f), a);
        std::fs::write(&f, b"broken").unwrap();
        assert_ne!(load_key(&f), a);
        let _ = std::fs::remove_file(&f);
    }
}
