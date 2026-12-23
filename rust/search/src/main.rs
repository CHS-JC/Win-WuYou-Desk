//! WuYouSearch.exe: knows the name of every file on the PC's own drives and answers at once.
//!
//! No service, no administrator rights, nothing registered: WuYou starts it and it ends with WuYou (`--parent PID`). It
//! reads the drives as the user does, so it finds what the user may see. Its files: `%LOCALAPPDATA%\WuYou\search`.
//! `WuYouSearch.exe --find words` asks the running one and prints the answer.
#![windows_subsystem = "windows"]
#![allow(clippy::collapsible_if)]
mod index;
mod serve;
mod volume;

use std::{collections::HashMap, path::PathBuf, sync::{Arc, RwLock, atomic::Ordering::SeqCst}, time::{Duration, Instant}};
use windows_sys::Win32::{Storage::FileSystem::GetLogicalDrives, System::{Console::{ATTACH_PARENT_PROCESS, AttachConsole}, Memory::SetProcessWorkingSetSizeEx, Threading::*}};
use volume::Volume;

pub type Drives = Arc<RwLock<Vec<Arc<Volume>>>>;

/// The whole index is written each time (some ten MB for a million names), so rarely: it is kept in memory, written when
/// WuYou ends, and compared with the drive at every start anyway.
const SAVE_EVERY: Duration = Duration::from_secs(4 * 3600);
const ASK_AGAIN: Duration = Duration::from_secs(600);

fn data_dir() -> PathBuf { wuyou_common::wuyou_dir().join("search") }

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.first().is_some_and(|a| a == "--find") { return find(&args[1..].join(" ")); }
    let parent = args.iter().position(|a| a == "--parent").and_then(|i| args.get(i + 1)?.parse().ok());
    let drives: Drives = Default::default();
    let Some(first) = serve::claim() else { return }; // another one runs already
    let dir = data_dir();
    let _ = std::fs::create_dir_all(&dir);
    if let Some(pid) = parent { end_with(pid, drives.clone(), dir.clone()); }
    {
        let drives = drives.clone();
        std::thread::spawn(move || serve::run(first, drives));
    }
    let mut saved: HashMap<char, u64> = HashMap::new();
    let mut last_save = Instant::now();
    let mut asked = 0; // the drives looked at already: asking one that is not ours again and again would keep it awake
    let mut last_ask = Instant::now();
    loop {
        let mask = unsafe { GetLogicalDrives() };
        // a drive that went is asked again when it comes back; the rest now and then, for one may have been unlocked
        asked = if last_ask.elapsed() > ASK_AGAIN { last_ask = Instant::now(); 0 } else { asked & mask };
        drives.write().unwrap().retain(|v| !v.gone.load(SeqCst) && mask & (1 << (v.letter as u8 - b'A')) != 0 || { v.gone.store(true, SeqCst); false });
        let known: Vec<char> = drives.read().unwrap().iter().map(|v| v.letter).collect();
        for c in (0..26u8).filter(|i| mask & !asked & (1 << i) != 0).map(|i| (b'A' + i) as char).filter(|c| !known.contains(c)) {
            if let Some(serial) = volume::indexable(c) { start(&drives, c, serial, &dir); }
        }
        asked = mask;
        if last_save.elapsed() > SAVE_EVERY {
            last_save = Instant::now();
            save(&drives, &dir, &mut saved);
        }
        serve::rest_when_idle();
        std::thread::sleep(Duration::from_secs(5));
    }
}

fn start(drives: &Drives, letter: char, serial: u64, dir: &std::path::Path) {
    let v = Arc::new(Volume::new(letter, serial, dir));
    drives.write().unwrap().push(v.clone());
    let (a, b, c, dir) = (v.clone(), v.clone(), v, dir.to_path_buf());
    std::thread::spawn(move || a.watch());
    std::thread::spawn(move || b.apply());
    std::thread::spawn(move || {
        let known = c.complete.load(SeqCst);
        // what is known answers already; the look for changes made while nothing watched can wait until the PC has started
        if known { std::thread::sleep(Duration::from_secs(45)); }
        let threads = std::thread::available_parallelism().map_or(4, |n| n.get()).clamp(2, 8);
        c.rescan(if known { 2 } else { threads }, known);
        let _ = c.save(&dir);
        serve::rest();
    });
}

fn runs(pid: u32) -> bool {
    use windows_sys::Win32::{Foundation::{CloseHandle, INVALID_HANDLE_VALUE}, System::Diagnostics::ToolHelp::*};
    unsafe {
        let snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if snap == INVALID_HANDLE_VALUE { return true; }
        let mut p = PROCESSENTRY32W { dwSize: size_of::<PROCESSENTRY32W>() as u32, ..std::mem::zeroed() };
        let mut more = Process32FirstW(snap, &mut p) != 0;
        while more && p.th32ProcessID != pid { more = Process32NextW(snap, &mut p) != 0; }
        CloseHandle(snap);
        more
    }
}

#[cfg(test)]
mod tests {
    #[test]
    fn a_program_that_runs_is_found() {
        assert!(super::runs(std::process::id()));
        assert!(!super::runs(u32::MAX - 3));
    }
}

fn save(drives: &Drives, dir: &std::path::Path, saved: &mut HashMap<char, u64>) {
    for v in drives.read().unwrap().iter() {
        let now = v.changes.load(SeqCst);
        if saved.get(&v.letter) != Some(&now) && v.save(dir).is_ok() { saved.insert(v.letter, now); }
    }
}

fn end_with(pid: u32, drives: Drives, dir: PathBuf) {
    std::thread::spawn(move || unsafe {
        let h = OpenProcess(PROCESS_SYNCHRONIZE, 0, pid);
        // An WuYou that runs as administrator may not be waited for: it is looked for instead.
        if h.is_null() { while runs(pid) { std::thread::sleep(Duration::from_secs(5)); } } else { WaitForSingleObject(h, INFINITE); }
        save(&drives, &dir, &mut HashMap::new());
        std::process::exit(0);
    });
}

/// Gives the pages nobody touches back to Windows; they come back by themselves with the next question.
pub fn trim() {
    unsafe { SetProcessWorkingSetSizeEx(GetCurrentProcess(), usize::MAX, usize::MAX, 0) };
}

fn find(words: &str) {
    unsafe { AttachConsole(ATTACH_PARENT_PROCESS) };
    let t = Instant::now();
    match wuyou_common::find::ask(words, None, Default::default(), 50) {
        None => { println!("WuYouSearch is not running"); std::process::exit(1) }
        Some(r) => {
            let ms = t.elapsed().as_secs_f64() * 1000.0;
            for h in &r.hits { println!("{} {}", if h.dir { "D" } else { " " }, h.path); }
            println!("{} hits among {} names in {ms:.1} ms{}", r.total, r.files, if r.complete { "" } else { " (still reading the drives)" });
        }
    }
}
