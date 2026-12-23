//! One drive: read once with several threads, then kept true by Windows' change notifications.
use std::{
    collections::HashSet,
    fs, io,
    os::windows::{ffi::OsStringExt, fs::MetadataExt},
    path::{Path, PathBuf},
    ptr,
    sync::{Condvar, Mutex, RwLock, atomic::{AtomicBool, AtomicU64, AtomicUsize, Ordering::*}},
    time::{Duration, Instant},
};
use windows_sys::Win32::{Foundation::*, Storage::FileSystem::*, System::{IO::DeviceIoControl, Ioctl::*, Threading::*}};
use crate::index::{Index, ROOT};

/// Never read: nobody's files, and a lot of them.
const SKIP: [&str; 7] = [r"$recycle.bin", r"system volume information", r"windows\winsxs", r"windows\servicing", r"windows\softwaredistribution", r"$winreagent", r"config.msi"];
const TOUCHED_MAX: usize = 20_000;

pub struct Volume {
    pub letter: char,
    pub index: RwLock<Index>,
    /// The index has seen the whole drive at least once (now or in an earlier session).
    pub complete: AtomicBool,
    pub gone: AtomicBool,
    pub changes: AtomicU64,
    serial: u64,
    touched: Mutex<Touched>,
    wake: Condvar,
}

#[derive(Default)]
struct Touched {
    paths: HashSet<PathBuf>,
    /// More happened than was told (buffer overrun): only a new pass over the drive helps.
    lost: bool,
    /// While a pass runs, what changed meanwhile is applied to its result again.
    replay: Option<HashSet<PathBuf>>,
}

fn wide(s: &str) -> Vec<u16> { s.encode_utf16().chain([0]).collect() }

fn skipped(below_root: &str) -> bool {
    let l = below_root.to_ascii_lowercase();
    SKIP.iter().any(|s| l.strip_prefix(s).is_some_and(|r| r.is_empty() || r.starts_with('\\')))
}

/// The first pass over a drive: people's own files first, Windows' last.
fn turn(top: &str) -> u8 {
    match top.to_ascii_lowercase().as_str() { "users" => 0, "windows" => 2, _ => 1 }
}

/// Fixed drives inside the PC. A USB disk calls itself fixed too, but an open watch would keep it from being ejected.
pub fn indexable(letter: char) -> Option<u64> {
    unsafe {
        let root = wide(&format!("{letter}:\\"));
        if GetDriveTypeW(root.as_ptr()) != 3 { return None; } // DRIVE_FIXED
        if on_usb(letter) { return None; }
        let mut serial = 0;
        if GetVolumeInformationW(root.as_ptr(), ptr::null_mut(), 0, &mut serial, ptr::null_mut(), ptr::null_mut(), ptr::null_mut(), 0) == 0 { return None; } // locked, unformatted
        Some(u64::from(serial))
    }
}

unsafe fn on_usb(letter: char) -> bool {
    unsafe {
        let name = wide(&format!(r"\\.\{letter}:"));
        let h = CreateFileW(name.as_ptr(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, ptr::null(), OPEN_EXISTING, 0, ptr::null_mut());
        if h == INVALID_HANDLE_VALUE { return false; }
        let query = STORAGE_PROPERTY_QUERY { PropertyId: StorageDeviceProperty, QueryType: PropertyStandardQuery, AdditionalParameters: [0] };
        let mut out = [0u64; 128];
        let mut n = 0;
        let ok = DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &query as *const _ as _, size_of_val(&query) as u32, out.as_mut_ptr() as _, 1024, &mut n, ptr::null_mut());
        CloseHandle(h);
        let bus = (*(out.as_ptr() as *const STORAGE_DEVICE_DESCRIPTOR)).BusType;
        ok != 0 && (bus == 7 || bus == 4 || bus == 12 || bus == 13) // USB, 1394, SD, MMC
    }
}

struct Item { name: String, dir: bool, hidden: bool, enter: bool }

/// The entries of one folder. A link to elsewhere is listed but not entered.
fn list(dir: &str) -> Vec<Item> {
    let mut out = vec![];
    let pattern = wide(&format!(r"\\?\{}\*", dir.trim_end_matches('\\')));
    unsafe {
        let mut d: WIN32_FIND_DATAW = std::mem::zeroed();
        let h = FindFirstFileExW(pattern.as_ptr(), FindExInfoBasic, &mut d as *mut _ as _, FindExSearchNameMatch, ptr::null(), FIND_FIRST_EX_LARGE_FETCH);
        if h == INVALID_HANDLE_VALUE { return out; }
        loop {
            let name = &d.cFileName[..d.cFileName.iter().position(|&c| c == 0).unwrap_or(d.cFileName.len())];
            if name != [46] && name != [46, 46] && !name.is_empty() {
                let a = d.dwFileAttributes;
                let dir = a & FILE_ATTRIBUTE_DIRECTORY != 0;
                let link = a & FILE_ATTRIBUTE_REPARSE_POINT != 0 && matches!(d.dwReserved0, 0xA000_0003 | 0xA000_000C); // junction, symbolic link; a cloud folder is a folder
                out.push(Item { name: String::from_utf16_lossy(name), dir, hidden: a & FILE_ATTRIBUTE_HIDDEN != 0, enter: dir && !link });
            }
            if FindNextFileW(h, &mut d) == 0 { break; }
        }
        FindClose(h);
    }
    out
}

/// How much of the PC a pass over the drive may take: people wait for it, they do something else, or nobody waits.
#[derive(Clone, Copy, PartialEq)]
enum Pace { Full, Beside, Quiet }

/// Adds everything below `top` (an entry of `ix` for the folder `path`), several folders at a time.
fn walk(ix: &Mutex<&mut Index>, top: u32, path: String, threads: usize, pace: Pace, stop: &AtomicBool) {
    let queue = Mutex::new(vec![(top, path)]);
    let busy = AtomicUsize::new(0);
    let more = Condvar::new();
    std::thread::scope(|s| {
        for _ in 0..threads {
            s.spawn(|| {
                match pace {
                    Pace::Full => {}
                    Pace::Beside => unsafe { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); },
                    Pace::Quiet => unsafe { SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN); }, // also lowers its disk priority
                }
                loop {
                    let (id, dir) = {
                        let mut q = queue.lock().unwrap();
                        loop {
                            if stop.load(Relaxed) { more.notify_all(); return; }
                            if let Some(job) = q.pop() { busy.fetch_add(1, SeqCst); break job; }
                            if busy.load(SeqCst) == 0 { more.notify_all(); return; }
                            q = more.wait(q).unwrap();
                        }
                    };
                    let items = list(&dir);
                    let mut next = vec![];
                    if !items.is_empty() {
                        let mut ix = ix.lock().unwrap();
                        for it in &items {
                            let child = format!("{}\\{}", dir.trim_end_matches('\\'), it.name);
                            if it.dir && skipped(&child[3.min(child.len())..]) { continue; }
                            if let Some(new) = ix.insert(id, &it.name, it.dir, it.hidden) {
                                if it.enter { next.push((new, child)); }
                            }
                        }
                    }
                    let mut q = queue.lock().unwrap();
                    q.append(&mut next);
                    busy.fetch_sub(1, SeqCst);
                    more.notify_all();
                }
            });
        }
    });
}

impl Volume {
    pub fn new(letter: char, serial: u64, dir: &Path) -> Self {
        let known = fs::read(snapshot(dir, letter)).ok().and_then(|b| Index::from_bytes(&b, serial));
        Self {
            letter,
            complete: AtomicBool::new(known.is_some()),
            index: RwLock::new(known.unwrap_or_else(|| Index::new(&format!("{letter}:")))),
            gone: AtomicBool::new(false),
            changes: AtomicU64::new(0),
            serial,
            touched: Mutex::default(),
            wake: Condvar::new(),
        }
    }

    /// Reads the whole drive into a fresh index and swaps it in. The old one answers meanwhile.
    pub fn rescan(&self, threads: usize, quiet: bool) {
        self.touched.lock().unwrap().replay = Some(HashSet::new());
        let first = !self.complete.load(SeqCst);
        if first {
            // nothing to answer with yet: fill the visible index folder by folder, so early searches find what is there
            let mut fresh = Index::new(&format!("{}:", self.letter));
            let mut tops = list(&format!("{}:", self.letter));
            tops.sort_by_key(|it| turn(&it.name));
            for it in tops {
                if it.dir && skipped(&it.name) { continue; }
                let Some(id) = fresh.insert(ROOT, &it.name, it.dir, it.hidden) else { continue };
                let (threads, pace) = if turn(&it.name) == 0 { (threads, Pace::Full) } else { (threads.div_ceil(2), Pace::Beside) };
                if it.enter { walk(&Mutex::new(&mut fresh), id, format!("{}:\\{}", self.letter, it.name), threads, pace, &self.gone); }
                if fresh.len() > 50_000 || turn(&it.name) == 0 { self.index.write().unwrap().clone_from(&fresh); }
            }
            fresh.shrink();
            *self.index.write().unwrap() = fresh;
        } else {
            let mut fresh = Index::new(&format!("{}:", self.letter));
            walk(&Mutex::new(&mut fresh), ROOT, format!("{}:\\", self.letter), threads, if quiet { Pace::Quiet } else { Pace::Beside }, &self.gone);
            // a drive that vanished half way reads as nearly empty: keep what is known then
            if self.gone.load(SeqCst) || fresh.len() == 0 { return; }
            fresh.shrink();
            *self.index.write().unwrap() = fresh;
        }
        self.complete.store(true, SeqCst);
        self.changes.fetch_add(1, SeqCst);
        let mut t = self.touched.lock().unwrap();
        let again = t.replay.take().unwrap_or_default();
        t.paths.extend(again);
        self.wake.notify_all();
    }

    /// Tells `apply` what changes, until the drive goes. Runs on a thread of its own.
    pub fn watch(&self) {
        unsafe {
            let root = wide(&format!("{}:\\", self.letter));
            let h = CreateFileW(root.as_ptr(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, ptr::null(), OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, ptr::null_mut());
            if h == INVALID_HANDLE_VALUE { return; }
            let mut buf = vec![0u32; 16 * 1024]; // 64 KB, the most a notification may use
            loop {
                let mut n = 0;
                if ReadDirectoryChangesW(h, buf.as_mut_ptr() as _, (buf.len() * 4) as u32, 1, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME, &mut n, ptr::null_mut(), None) == 0 {
                    if GetLastError() != ERROR_NOTIFY_ENUM_DIR { break; }
                    n = 0;
                }
                let bytes = std::slice::from_raw_parts(buf.as_ptr() as *const u8, (n as usize).min(buf.len() * 4));
                self.note(changed_names(bytes));
            }
            CloseHandle(h);
        }
        self.gone.store(true, SeqCst);
        self.wake.notify_all();
    }

    fn note(&self, names: Vec<String>) {
        let mut t = self.touched.lock().unwrap();
        if names.is_empty() { t.lost = true; }
        for name in names.into_iter().filter(|n| !skipped(n)) {
            let p = PathBuf::from(format!("{}:\\{name}", self.letter));
            if let Some(r) = &mut t.replay { r.insert(p.clone()); }
            t.paths.insert(p);
        }
        if t.paths.len() > TOUCHED_MAX || t.replay.as_ref().is_some_and(|r| r.len() > TOUCHED_MAX) { t.lost = true; t.paths.clear(); }
        self.wake.notify_all();
    }

    /// Brings the index in line with the drive for every path that was touched. Runs on a thread of its own.
    pub fn apply(&self) {
        let mut read: Option<Instant> = None; // the whole drive, because changes were lost
        while !self.gone.load(SeqCst) {
            let (paths, lost) = {
                let mut t = self.touched.lock().unwrap();
                while t.paths.is_empty() && !t.lost && !self.gone.load(SeqCst) { t = self.wake.wait(t).unwrap(); }
                drop(t);
                std::thread::sleep(Duration::from_millis(250)); // one save is several changes
                let mut t = self.touched.lock().unwrap();
                (std::mem::take(&mut t.paths), std::mem::take(&mut t.lost))
            };
            for p in paths { self.settle(&p); }
            if lost && self.complete.load(SeqCst) && !self.gone.load(SeqCst) {
                // Whatever makes that many files should finish first; a long build must not have the drive read over and over.
                let wait = if read.is_some_and(|t| t.elapsed() < Duration::from_secs(900)) { 300 } else { 20 };
                for _ in 0..wait { if self.gone.load(SeqCst) { return; } std::thread::sleep(Duration::from_secs(1)); }
                self.rescan(2, true);
                read = Some(Instant::now());
            }
        }
    }

    /// Looks at the drive, not at what the notification said: right in any order, and when repeated.
    pub fn settle(&self, path: &Path) {
        let (Some(parent), Some(name)) = (path.parent().and_then(Path::to_str), path.file_name().and_then(|n| n.to_str())) else { return };
        let now = fs::symlink_metadata(path).ok();
        let (dir_entry, old) = {
            let ix = self.index.read().unwrap();
            let Some(d) = ix.lookup(parent) else { return }; // not indexed (skipped, unreadable) or gone itself
            let old = ix.child(d, name);
            // the same name in another case: read the case the drive has
            (d, old.map(|o| (o, ix.is_dir(o), ix.stored_name(o) == name)))
        };
        let (is_dir, attrs) = now.as_ref().map_or((false, 0), |m| (m.file_attributes() & FILE_ATTRIBUTE_DIRECTORY != 0, m.file_attributes()));
        match (&now, old) {
            (Some(_), Some((_, was_dir, true))) if was_dir == is_dir => return,
            (None, None) => return,
            _ => {}
        }
        // a folder that came with contents is read before the index is locked: searches go on meanwhile
        let mut inside = Index::new(name);
        if is_dir && !now.as_ref().is_some_and(|m| m.file_type().is_symlink()) { walk(&Mutex::new(&mut inside), ROOT, path.to_string_lossy().into_owned(), 1, Pace::Full, &self.gone); }
        let mut ix = self.index.write().unwrap();
        if ix.lookup(parent) != Some(dir_entry) { return; } // replaced meanwhile: the replay does it
        if let Some((o, ..)) = old { ix.remove(o); }
        if now.is_some() {
            if let Some(id) = ix.insert(dir_entry, name, is_dir, attrs & FILE_ATTRIBUTE_HIDDEN != 0) {
                ix.graft(id, &inside);
            }
        }
        if ix.wants_compacting() { let c = ix.compacted(); *ix = c; }
        self.changes.fetch_add(1, SeqCst);
    }

    pub fn save(&self, dir: &Path) -> io::Result<()> {
        if !self.complete.load(SeqCst) { return Ok(()); }
        let bytes = self.index.read().unwrap().to_bytes(self.serial);
        let (to, tmp) = (snapshot(dir, self.letter), dir.join(format!("{}.tmp", self.letter)));
        fs::write(&tmp, bytes)?;
        fs::rename(tmp, to)
    }
}

fn snapshot(dir: &Path, letter: char) -> PathBuf { dir.join(format!("{letter}.idx")) }

/// The names in a FILE_NOTIFY_INFORMATION list; stops at anything that does not fit.
fn changed_names(b: &[u8]) -> Vec<String> {
    let mut out = vec![];
    let mut at = 0;
    while let Some(head) = b.get(at..at + 12) {
        let u = |i: usize| u32::from_le_bytes([head[i], head[i + 1], head[i + 2], head[i + 3]]) as usize;
        let (next, len) = (u(0), u(8));
        let Some(name) = b.get(at + 12..at + 12 + len) else { break };
        let units: Vec<u16> = name.chunks_exact(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect();
        out.push(std::ffi::OsString::from_wide(&units).to_string_lossy().into_owned());
        if next == 0 { break; }
        at += next;
    }
    out
}


#[cfg(test)]
mod tests {
    use super::*;
    use crate::index::Query;

    fn count(v: &Volume, q: &str) -> usize { v.index.read().unwrap().search(&Query::parse(q), None, 10).1 }

    #[test]
    fn skipped_folders_are_whole_names() {
        assert!(skipped(r"Windows\WinSxS\amd64") && skipped("$Recycle.Bin") && !skipped(r"Windows\WinSxSome") && !skipped(r"Users\Windows\WinSxS"));
    }

    #[test]
    fn change_lists_are_read_and_damaged_ones_end() {
        let mut b = vec![];
        for (next, name) in [(20u32, "ab"), (0, "Größe")] {
            let n: Vec<u8> = name.encode_utf16().flat_map(u16::to_le_bytes).collect();
            b.extend(next.to_le_bytes()); b.extend(1u32.to_le_bytes()); b.extend((n.len() as u32).to_le_bytes()); b.extend(n);
            b.resize(b.len().next_multiple_of(4), 0);
            if next != 0 { b.resize(20, 0); }
        }
        assert_eq!(changed_names(&b), ["ab", "Größe"]);
        assert_eq!(changed_names(&b[..15]), Vec::<String>::new());
        assert!(changed_names(&[]).is_empty());
    }

    /// A real folder on the real drive: new, renamed, moved and deleted things are found by looking.
    #[test]
    fn settling_follows_the_drive() {
        let base = fs::canonicalize(std::env::temp_dir()).unwrap().join(format!("wuyou-ix-{}", std::process::id()));
        let base = PathBuf::from(base.to_string_lossy().trim_start_matches(r"\\?\"));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(base.join("eins")).unwrap();
        fs::write(base.join(r"eins\qwx-alt.txt"), "x").unwrap();
        let letter = base.to_str().unwrap().chars().next().unwrap();
        let v = Volume::new(letter, 1, Path::new("Z:\\nowhere"));
        {
            let mut ix = v.index.write().unwrap();
            let mut at = ROOT;
            for p in base.parent().unwrap().to_str().unwrap().split('\\').skip(1) { at = ix.insert(at, p, true, false).unwrap(); }
        }
        v.settle(&base);
        assert_eq!(count(&v, "qwx-alt"), 1, "a new folder comes with what is in it");
        fs::rename(base.join("eins"), base.join("zwei")).unwrap();
        fs::write(base.join("QWX-neu.txt"), "x").unwrap();
        for p in ["eins", "zwei", "QWX-neu.txt", "nie-da.txt"] { v.settle(&base.join(p)); }
        assert_eq!(count(&v, "qwx"), 2);
        assert!(v.index.read().unwrap().lookup(base.join(r"zwei\qwx-alt.txt").to_str().unwrap()).is_some());
        fs::remove_dir_all(base.join("zwei")).unwrap();
        v.settle(&base.join("zwei"));
        v.settle(&base.join("zwei"));
        assert_eq!(count(&v, "qwx"), 1);
        fs::remove_dir_all(&base).unwrap();
        v.settle(&base);
        assert_eq!(count(&v, "qwx"), 0);
    }
}
