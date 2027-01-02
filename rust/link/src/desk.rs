//! WorkDesk's folder as the phone sees it, and what comes from the phone on its way there.
use std::{collections::{HashMap, VecDeque}, fs::{self, File}, io::{Read, Seek, SeekFrom, Write}, path::{Path, PathBuf}};

pub const MOST: u64 = 8 << 30; // one file
const SHOWN: usize = 60;

#[derive(Debug, PartialEq, Clone)]
pub struct Item { pub name: String, pub size: u64 }

/// The files there, the newest first. Folders stay out: a browser cannot take one.
pub fn list(dir: &Path) -> Vec<Item> {
    let mut all: Vec<_> = fs::read_dir(dir).into_iter().flatten().flatten().filter_map(|e| {
        let (m, name) = (e.metadata().ok()?, e.file_name().into_string().ok()?);
        (m.is_file() && !name.ends_with(".part") && !name.starts_with('.')).then(|| (m.created().or_else(|_| m.modified()).ok(), Item { name, size: m.len() }))
    }).collect();
    all.sort_by(|a, b| b.0.cmp(&a.0).then_with(|| a.1.name.cmp(&b.1.name)));
    all.into_iter().take(SHOWN).map(|a| a.1).collect()
}

/// A part of one of them. Only what `list` shows can be asked for, so no name leads out of the folder.
pub fn read(dir: &Path, name: &str, at: u64, most: usize) -> Option<(u64, Vec<u8>)> {
    let size = list(dir).into_iter().find(|i| i.name == name)?.size;
    let mut f = File::open(dir.join(name)).ok()?;
    f.seek(SeekFrom::Start(at)).ok()?;
    let mut out = Vec::new();
    f.take(most as u64).read_to_end(&mut out).ok()?;
    Some((size, out))
}

/// The name a file from the phone gets: nothing Windows refuses, nothing that leads elsewhere.
pub fn clean_name(name: &str) -> String {
    let name: String = name.rsplit(['/', '\\']).next().unwrap_or("").chars().filter(|c| !c.is_control() && !"<>:\"|?*".contains(*c)).collect();
    let name = name.trim_matches(|c: char| c == '.' || c.is_whitespace());
    let (stem, ext) = name.rsplit_once('.').unwrap_or((name, ""));
    let stem: String = stem.chars().take(100).collect();
    let ext: String = ext.chars().take(12).collect();
    let device = stem.split('.').next().unwrap_or("").trim_end().to_ascii_uppercase();
    let taken = ["CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"].contains(&device.as_str())
        || (device.len() == 4 && (device.starts_with("COM") || device.starts_with("LPT")) && device.ends_with(|c: char| c.is_ascii_digit()));
    let stem = match stem.trim_end() { "" => "File".into(), _ if taken => format!("_{stem}"), s => s.to_string() };
    if ext.is_empty() || ext.eq_ignore_ascii_case("part") { stem } else { format!("{stem}.{ext}") }
}

pub fn free_path(dir: &Path, name: &str) -> PathBuf {
    let (stem, ext) = name.rsplit_once('.').map_or((name, String::new()), |(s, e)| (s, format!(".{e}")));
    (1..).map(|n| dir.join(if n == 1 { name.to_string() } else { format!("{stem} ({n}){ext}") })).find(|p| !p.exists()).unwrap()
}

/// A file under a name WorkDesk does not show, until it is whole.
pub fn part_file(dir: &Path) -> Option<(PathBuf, File)> {
    let part = dir.join(format!("{}.part", crate::crypt::base64url(&crate::crypt::random::<9>())));
    File::create(&part).ok().map(|f| (part, f))
}

struct Coming { file: File, part: PathBuf, name: String, size: u64, at: u64 }

/// Files under way. Each is written under a name WorkDesk does not show, and gets its own once it is whole.
#[derive(Default)]
pub struct Inbox { coming: HashMap<String, Coming>, done: VecDeque<String> }

#[derive(Debug, PartialEq)]
pub enum Put { More(u64), Done(PathBuf), Again, Failed(&'static str) }

impl Inbox {
    pub fn put(&mut self, dir: &Path, id: &str, name: &str, size: u64, at: u64, bytes: &[u8]) -> Put {
        if self.done.iter().any(|d| d == id) { return Put::Again; } // its last answer was lost
        if size > MOST || id.is_empty() || (self.coming.len() > 8 && !self.coming.contains_key(id)) { return Put::Failed("size"); }
        if !self.coming.contains_key(id) {
            if at != 0 { return Put::Failed("lost"); }
            let _ = fs::create_dir_all(dir);
            let Some((part, file)) = part_file(dir) else { return Put::Failed("disk") };
            self.coming.insert(id.into(), Coming { file, part, name: clean_name(name), size, at: 0 });
        }
        let c = self.coming.get_mut(id).unwrap();
        if at != c.at { return Put::More(c.at); } // sent twice, its answer was lost: on from where we are
        if c.at + bytes.len() as u64 > c.size || c.file.write_all(bytes).is_err() {
            self.drop_one(id);
            return Put::Failed("disk");
        }
        c.at += bytes.len() as u64;
        if c.at < c.size { return Put::More(c.at); }
        let Coming { file, part, name, .. } = self.coming.remove(id).unwrap();
        drop(file);
        let to = free_path(dir, &name);
        if fs::rename(&part, &to).is_err() {
            let _ = fs::remove_file(&part);
            return Put::Failed("disk");
        }
        self.done.push_back(id.into());
        if self.done.len() > 64 { self.done.pop_front(); }
        Put::Done(to)
    }

    fn drop_one(&mut self, id: &str) {
        if let Some(c) = self.coming.remove(id) {
            drop(c.file);
            let _ = fs::remove_file(c.part);
        }
    }

    /// The phone is gone: what it had begun is of no use.
    pub fn clear(&mut self) { for id in self.coming.keys().cloned().collect::<Vec<_>>() { self.drop_one(&id); } }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn dir(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("wuyou-link-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }

    #[test]
    fn names_are_harmless() {
        assert_eq!(clean_name("IMG_1.HEIC"), "IMG_1.HEIC");
        assert_eq!(clean_name("../../Windows/evil.dll"), "evil.dll");
        assert_eq!(clean_name("C:\\a\\b.txt"), "b.txt");
        assert_eq!(clean_name("a<b>:c?.png"), "abc.png");
        assert_eq!(clean_name("  ..  "), "File");
        assert_eq!(clean_name("con.txt"), "_con.txt");
        assert_eq!(clean_name("LPT1"), "_LPT1");
        assert_eq!(clean_name("x.part"), "x");
        assert_eq!(clean_name("a\n\tb.jpg"), "ab.jpg");
        assert!(clean_name(&("ü".repeat(500) + ".jpg")).chars().count() <= 104);
    }

    #[test]
    fn a_file_is_there_only_when_it_is_whole() {
        let d = dir("put");
        let mut inbox = Inbox::default();
        assert_eq!(inbox.put(&d, "a", "x.bin", 6, 0, b"abc"), Put::More(3));
        assert!(list(&d).is_empty());
        assert_eq!(inbox.put(&d, "a", "x.bin", 6, 0, b"abc"), Put::More(3), "the same part again changes nothing");
        assert_eq!(inbox.put(&d, "a", "x.bin", 6, 3, b"def"), Put::Done(d.join("x.bin")));
        assert_eq!(inbox.put(&d, "a", "x.bin", 6, 3, b"def"), Put::Again, "no second file");
        assert_eq!(read(&d, "x.bin", 2, 3), Some((6, b"cde".to_vec())));
        assert_eq!(inbox.put(&d, "b", "x.bin", 1, 0, b"z"), Put::Done(d.join("x (2).bin")));
        assert_eq!(inbox.put(&d, "c", "y", 0, 0, b""), Put::Done(d.join("y")), "an empty one, too");
        assert_eq!(inbox.put(&d, "d", "z", 2, 0, b"abc"), Put::Failed("disk"), "more than was said");
        assert_eq!(inbox.put(&d, "e", "z", 2, 1, b"a"), Put::Failed("lost"));
        assert_eq!(inbox.put(&d, "f", "z", MOST + 1, 0, b"a"), Put::Failed("size"));
        inbox.put(&d, "g", "z", 9, 0, b"a");
        inbox.clear();
        assert_eq!(fs::read_dir(&d).unwrap().count(), 3, "nothing half is left");
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn nothing_outside_can_be_read() {
        let d = dir("get");
        let inner = d.join("desk");
        fs::create_dir_all(inner.join("folder")).unwrap();
        fs::write(d.join("secret.txt"), "s").unwrap();
        fs::write(inner.join("a.txt"), "a").unwrap();
        fs::write(inner.join("b.part"), "b").unwrap();
        assert_eq!(list(&inner), [Item { name: "a.txt".into(), size: 1 }]);
        for n in ["../secret.txt", "..\\secret.txt", "b.part", "folder", "", ".", "/etc/passwd"] { assert_eq!(read(&inner, n, 0, 9), None, "{n}"); }
        let _ = fs::remove_dir_all(&d);
    }
}
