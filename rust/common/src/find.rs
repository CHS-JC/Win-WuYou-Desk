//! Client of the search service (AtriumSearch.exe): one named pipe per user session, UTF-8 text both ways.
//!
//! Request: the typed words on the first line, then any of `limit N`, `in C:\folder`, `only files`, `only folders`, one per
//! line. Reply: one line per hit, `D` or `F` and the path, best first; the last line is `# total files state`.
use std::{fs::{File, OpenOptions}, io::{self, Read, Write}, os::windows::{fs::OpenOptionsExt, io::AsRawHandle}, time::Duration};
use windows_sys::Win32::{
    Foundation::{CloseHandle, HANDLE, LocalFree},
    Security::{Authorization::{ConvertSidToStringSidW, GetSecurityInfo, SE_KERNEL_OBJECT}, EqualSid, GetTokenInformation, OWNER_SECURITY_INFORMATION, TOKEN_QUERY, TOKEN_USER, TokenUser},
    Storage::FileSystem::SECURITY_IDENTIFICATION,
    System::{RemoteDesktop::ProcessIdToSessionId, Threading::{GetCurrentProcess, GetCurrentProcessId, OpenProcessToken}},
};

pub const REQUEST_MAX: usize = 4096;

#[derive(Debug, Default, PartialEq)]
pub struct Reply {
    pub hits: Vec<Found>,
    pub total: usize,
    /// Names known in all.
    pub files: usize,
    /// False while the first pass over the drives still runs, or when the folder asked for is not in the index.
    pub complete: bool,
}

#[derive(Debug, PartialEq)]
pub struct Found {
    pub path: String,
    pub dir: bool,
}

#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub enum Only { #[default] All, Files, Folders }

pub fn pipe_name() -> String {
    let mut session = 0;
    unsafe { ProcessIdToSessionId(GetCurrentProcessId(), &mut session) };
    format!(r"\\.\pipe\atrium-search-{session}")
}

/// The user this process runs as: the bytes that hold the SID.
fn my_token_user() -> Option<Vec<u64>> {
    unsafe {
        let mut token: HANDLE = std::ptr::null_mut();
        if OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &mut token) == 0 { return None; }
        let mut buf = vec![0u64; 32]; // TOKEN_USER plus the largest SID (68 bytes)
        let mut n = 0;
        let ok = GetTokenInformation(token, TokenUser, buf.as_mut_ptr() as _, (buf.len() * 8) as u32, &mut n) != 0;
        CloseHandle(token);
        ok.then_some(buf)
    }
}

pub fn my_sid_text() -> Option<String> {
    let me = my_token_user()?;
    unsafe {
        let mut s = std::ptr::null_mut();
        if ConvertSidToStringSidW((*(me.as_ptr() as *const TOKEN_USER)).User.Sid, &mut s) == 0 { return None; }
        let text = String::from_utf16_lossy(std::slice::from_raw_parts(s, (0..).take_while(|&i| *s.add(i) != 0).count()));
        LocalFree(s as _);
        Some(text)
    }
}

/// Anyone may create a pipe of this name; only one that belongs to this user is asked.
fn mine(p: &File) -> bool {
    let Some(me) = my_token_user() else { return false };
    unsafe {
        let (mut owner, mut sd) = (std::ptr::null_mut(), std::ptr::null_mut());
        if GetSecurityInfo(p.as_raw_handle() as _, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &mut owner, std::ptr::null_mut(), std::ptr::null_mut(), std::ptr::null_mut(), &mut sd) != 0 { return false; }
        let ok = EqualSid(owner, (*(me.as_ptr() as *const TOKEN_USER)).User.Sid) != 0;
        LocalFree(sd as _);
        ok
    }
}

/// None: the service does not run (or is busy starting).
pub fn ask(words: &str, within: Option<&str>, only: Only, limit: usize) -> Option<Reply> {
    let mut request = words.lines().next().unwrap_or("").to_string();
    request += &format!("\nlimit {limit}");
    if let Some(d) = within { request += &format!("\nin {d}"); }
    match only { Only::All => {} Only::Files => request += "\nonly files", Only::Folders => request += "\nonly folders" }
    if request.len() > REQUEST_MAX { return None; }
    let name = pipe_name();
    let mut tries = 0;
    let mut p = loop {
        match OpenOptions::new().read(true).write(true).security_qos_flags(SECURITY_IDENTIFICATION).open(&name) {
            Ok(p) => break p,
            Err(e) if e.raw_os_error() == Some(231) && tries < 40 => { tries += 1; std::thread::sleep(Duration::from_millis(5)); } // all instances busy
            Err(_) => return None,
        }
    };
    if !mine(&p) { return None; }
    p.write_all(request.as_bytes()).ok()?;
    let mut out = vec![];
    match p.read_to_end(&mut out) {
        Err(e) if e.kind() != io::ErrorKind::BrokenPipe && !matches!(e.raw_os_error(), Some(109 | 233)) => return None,
        _ => {}
    }
    parse_reply(&String::from_utf8_lossy(&out))
}

fn parse_reply(text: &str) -> Option<Reply> {
    let mut r = Reply::default();
    let mut ended = false;
    for l in text.lines() {
        if let Some(rest) = l.strip_prefix("# ") {
            let mut f = rest.split(' ');
            r.total = f.next()?.parse().ok()?;
            r.files = f.next()?.parse().ok()?;
            r.complete = f.next()? == "ready";
            ended = true;
        } else if let (Some(dir), Some(path)) = (l.chars().next().map(|c| c == 'D'), l.get(1..)) {
            r.hits.push(Found { path: path.to_string(), dir });
        }
    }
    ended.then_some(r) // a reply without its last line was cut off
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn replies_are_read_whole_or_not_at_all() {
        let r = parse_reply("DC:\\a\nFC:\\a\\Größe.txt\n# 7 1200 ready\n").unwrap();
        assert_eq!((r.total, r.files, r.complete, r.hits.len()), (7, 1200, true, 2));
        assert!(r.hits[0].dir && r.hits[1] == Found { path: r"C:\a\Größe.txt".into(), dir: false });
        assert_eq!(parse_reply("DC:\\a\nFC:\\a\\Gr"), None);
        assert!(!parse_reply("# 0 5 building").unwrap().complete);
    }

    #[test]
    fn the_own_sid_reads_like_one() {
        assert!(my_sid_text().unwrap().starts_with("S-1-5-"));
    }
}
