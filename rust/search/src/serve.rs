//! The pipe the answers go through. Only this user may open it, and only from this PC.
use std::{ptr, sync::Mutex, time::{Duration, Instant}, sync::atomic::Ordering::SeqCst};
use atrium_common::find::{REQUEST_MAX, my_sid_text, pipe_name};
use windows_sys::Win32::{
    Foundation::*,
    Security::{Authorization::{ConvertStringSecurityDescriptorToSecurityDescriptorW, SDDL_REVISION_1}, SECURITY_ATTRIBUTES},
    Storage::FileSystem::{FILE_FLAG_FIRST_PIPE_INSTANCE, FlushFileBuffers, PIPE_ACCESS_DUPLEX, ReadFile, WriteFile},
    System::Pipes::*,
};
use crate::{Drives, index::{Hit, Only, Query}};

pub struct Pipe(HANDLE);
unsafe impl Send for Pipe {}

static LAST: Mutex<Option<Instant>> = Mutex::new(None);

fn wide(s: &str) -> Vec<u16> { s.encode_utf16().chain([0]).collect() }

fn instance(first: bool) -> Option<Pipe> {
    let me = my_sid_text()?;
    // owner and full access: this user, nobody else; not inherited from anywhere
    let sddl = wide(&format!("O:{me}D:P(A;;GA;;;{me})"));
    unsafe {
        let mut sd = ptr::null_mut();
        if ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.as_ptr(), SDDL_REVISION_1, &mut sd, ptr::null_mut()) == 0 { return None; }
        let sa = SECURITY_ATTRIBUTES { nLength: size_of::<SECURITY_ATTRIBUTES>() as u32, lpSecurityDescriptor: sd, bInheritHandle: 0 };
        let open = PIPE_ACCESS_DUPLEX | if first { FILE_FLAG_FIRST_PIPE_INSTANCE } else { 0 };
        let h = CreateNamedPipeW(wide(&pipe_name()).as_ptr(), open, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, PIPE_UNLIMITED_INSTANCES, 1 << 16, REQUEST_MAX as u32, 0, &sa);
        LocalFree(sd as _);
        (h != INVALID_HANDLE_VALUE).then_some(Pipe(h))
    }
}

/// None when a pipe of this name exists: another AtriumSearch serves this session.
pub fn claim() -> Option<Pipe> { instance(true) }

pub fn run(first: Pipe, drives: Drives) {
    let mut next = Some(first);
    loop {
        let Some(p) = next.take().or_else(|| instance(false)) else { std::thread::sleep(Duration::from_millis(200)); continue };
        let ok = unsafe { ConnectNamedPipe(p.0, ptr::null_mut()) != 0 || GetLastError() == ERROR_PIPE_CONNECTED };
        next = instance(false); // the next caller finds an open door while this one is served
        if !ok { unsafe { CloseHandle(p.0) }; continue; }
        let drives = drives.clone();
        std::thread::spawn(move || {
            let p = p;
            serve(&p, &drives);
            unsafe { FlushFileBuffers(p.0); DisconnectNamedPipe(p.0); CloseHandle(p.0) };
        });
    }
}

fn serve(p: &Pipe, drives: &Drives) {
    let mut buf = [0u8; REQUEST_MAX];
    let mut n = 0;
    if unsafe { ReadFile(p.0, buf.as_mut_ptr(), buf.len() as u32, &mut n, ptr::null_mut()) } == 0 { return; } // also a longer request
    let reply = answer(&String::from_utf8_lossy(&buf[..n as usize]), drives);
    *LAST.lock().unwrap() = Some(Instant::now());
    for part in reply.as_bytes().chunks(60_000) {
        if unsafe { WriteFile(p.0, part.as_ptr(), part.len() as u32, &mut n, ptr::null_mut()) } == 0 { return; }
    }
}

#[derive(Debug, PartialEq)]
struct Request<'a> { words: &'a str, limit: usize, within: Option<&'a str>, only: Only }

fn parse(text: &str) -> Request<'_> {
    let mut lines = text.lines();
    let mut r = Request { words: lines.next().unwrap_or("").trim(), limit: 100, within: None, only: Only::All };
    for l in lines {
        match l.split_once(' ') {
            Some(("limit", n)) => r.limit = n.trim().parse().unwrap_or(100).min(5000),
            Some(("in", d)) => r.within = Some(d.trim_end_matches('\\')).filter(|d| d.len() >= 2),
            Some(("only", "files")) => r.only = Only::Files,
            Some(("only", "folders")) => r.only = Only::Dirs,
            _ => {}
        }
    }
    r
}

fn answer(text: &str, drives: &Drives) -> String {
    let r = parse(text);
    let mut q = Query::parse(r.words);
    q.only = r.only;
    let (mut hits, mut total, mut files, mut complete): (Vec<Hit>, usize, usize, bool) = (vec![], 0, 0, true);
    let mut seen = false;
    for v in drives.read().unwrap().iter() {
        let ix = v.index.read().unwrap();
        files += ix.len();
        let within = match r.within {
            None => None,
            Some(d) if d.starts_with(|c: char| c.eq_ignore_ascii_case(&v.letter)) => match ix.lookup(d) { Some(id) => Some(id), None => continue },
            Some(_) => continue,
        };
        seen = true;
        complete &= v.complete.load(SeqCst);
        let (h, n) = ix.search(&q, within, r.limit);
        hits.extend(h);
        total += n;
    }
    hits.sort_by(|a, b| b.score.cmp(&a.score).then_with(|| a.path.cmp(&b.path)));
    hits.truncate(r.limit);
    let mut out = String::new();
    for h in &hits {
        out.push(if h.dir { 'D' } else { 'F' });
        out.push_str(&h.path);
        out.push('\n');
    }
    out + &format!("# {total} {files} {}\n", if complete && seen { "ready" } else { "building" })
}

pub fn rest() { crate::trim(); }

/// Once, half a minute after the last question.
pub fn rest_when_idle() {
    let mut last = LAST.lock().unwrap();
    if last.is_some_and(|t| t.elapsed() > Duration::from_secs(30)) {
        *last = None;
        rest();
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn requests_are_read_line_by_line() {
        assert_eq!(parse("foo bar\nlimit 7\nin C:\\Users\\me\\\nonly files\nrubbish"), Request { words: "foo bar", limit: 7, within: Some(r"C:\Users\me"), only: Only::Files });
        assert_eq!(parse(""), Request { words: "", limit: 100, within: None, only: Only::All });
        assert_eq!(parse("x\nlimit 99999999").limit, 5000);
    }

    #[test]
    fn no_drive_is_not_a_complete_answer() {
        assert_eq!(answer("x", &Default::default()), "# 0 0 building\n");
    }
}
