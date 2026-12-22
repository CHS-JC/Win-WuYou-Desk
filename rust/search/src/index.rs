//! The names of one drive, packed for scanning: 20 bytes per file plus its name, so a million files take about 45 MB and a
//! search is one pass over a flat byte buffer. No Windows calls in here.
use std::{cmp::Reverse, collections::BinaryHeap};

pub const NONE: u32 = u32::MAX;
pub const ROOT: u32 = 0;

pub const DIR: u8 = 1;
pub const DEAD: u8 = 2;
/// Inside a folder people rarely look for things in (Windows, AppData, node_modules ...). Found, but ranked last.
pub const JUNK: u8 = 4;
/// Inside a Start menu folder: a shortcut here is an installed program.
pub const APPS: u8 = 8;
/// Below `Users`: somebody's own files.
pub const USER: u8 = 16;
pub const HIDDEN: u8 = 32;
const INHERITED: u8 = JUNK | APPS | USER | HIDDEN;

#[derive(Clone, Copy, Debug, PartialEq)]
struct Entry {
    parent: u32,
    next: u32,  // the next entry of the same folder
    child: u32, // the first entry of this folder
    off: u32,
    len: u16,
    flags: u8,
    depth: u8,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Index {
    entries: Vec<Entry>,
    names: Vec<u8>, // every name once, each followed by a 0
    dead: usize,
}

/// One search hit.
#[derive(Clone, Debug, PartialEq)]
pub struct Hit {
    pub path: String,
    pub dir: bool,
    pub score: i32,
}

fn same_name(a: &[u8], b: &str) -> bool {
    a.eq_ignore_ascii_case(b.as_bytes()) || (!b.is_ascii() && std::str::from_utf8(a).is_ok_and(|a| a.to_lowercase() == b.to_lowercase()))
}

/// What a name inside a folder with `up` flags at `depth` inherits or changes.
fn classify(up: u8, depth: u8, name: &str, dir: bool, hidden: bool) -> u8 {
    let mut f = up & INHERITED;
    if hidden { f |= HIDDEN; }
    if !dir { return f; }
    f |= DIR;
    let is = |list: &[&str]| list.iter().any(|x| name.eq_ignore_ascii_case(x));
    if depth == 1 {
        if is(&["Windows", "ProgramData", "Recovery", "PerfLogs", "MSOCache", "Windows.old", "$Windows.~BT", "$Windows.~WS"]) { f |= JUNK; }
        if is(&["Users"]) { f |= USER; }
    }
    if is(&["AppData", "node_modules", ".git", ".svn", "__pycache__", ".cache", ".nuget", ".cargo", ".rustup", ".gradle"]) { f = f & !USER | JUNK; }
    if is(&["Start Menu"]) { f = f & !(JUNK | HIDDEN | USER) | APPS; } // lies inside ProgramData and AppData
    f
}

impl Index {
    /// `root`: the drive as "C:".
    pub fn new(root: &str) -> Self {
        let mut names = root.as_bytes().to_vec();
        names.push(0);
        Self { entries: vec![Entry { parent: NONE, next: NONE, child: NONE, off: 0, len: root.len() as u16, flags: DIR, depth: 0 }], names, dead: 0 }
    }

    /// Files and folders in it, without the root.
    pub fn len(&self) -> usize { self.entries.len() - 1 - self.dead }

    pub fn bytes(&self) -> usize { self.entries.capacity() * size_of::<Entry>() + self.names.capacity() }

    fn name(&self, i: u32) -> &[u8] {
        let e = &self.entries[i as usize];
        &self.names[e.off as usize..e.off as usize + e.len as usize]
    }

    pub fn is_dir(&self, i: u32) -> bool { self.entries[i as usize].flags & DIR != 0 }

    /// None when the index is full (4 GB of names) or the name cannot be one.
    pub fn insert(&mut self, parent: u32, name: &str, dir: bool, hidden: bool) -> Option<u32> {
        let id = u32::try_from(self.entries.len()).ok().filter(|&i| i != NONE)?;
        let off = u32::try_from(self.names.len()).ok()?;
        let len = u16::try_from(name.len()).ok().filter(|&n| n > 0)?;
        if name.contains(['\0', '\\', '\n']) { return None; }
        let up = self.entries[parent as usize];
        let depth = up.depth.saturating_add(1);
        self.names.extend_from_slice(name.as_bytes());
        self.names.push(0);
        self.entries.push(Entry { parent, next: up.child, child: NONE, off, len, flags: classify(up.flags, depth, name, dir, hidden), depth });
        self.entries[parent as usize].child = id;
        Some(id)
    }

    fn children(&self, dir: u32) -> impl Iterator<Item = u32> + '_ {
        let mut at = self.entries[dir as usize].child;
        std::iter::from_fn(move || {
            let i = at;
            (i != NONE).then(|| { at = self.entries[i as usize].next; i })
        })
    }

    pub fn child(&self, dir: u32, name: &str) -> Option<u32> {
        self.children(dir).find(|&i| same_name(self.name(i), name))
    }

    /// The entry of a path as Windows writes it ("C:\Users\me").
    pub fn lookup(&self, path: &str) -> Option<u32> {
        let mut parts = path.split('\\').filter(|p| !p.is_empty());
        if !same_name(self.name(ROOT), parts.next()?) { return None; }
        parts.try_fold(ROOT, |at, p| self.child(at, p))
    }

    /// The name exactly as stored, to notice a rename that only changes case.
    pub fn stored_name(&self, i: u32) -> &str { std::str::from_utf8(self.name(i)).unwrap_or("") }

    /// Takes out the entry with everything below it. The space comes back with `compacted`.
    pub fn remove(&mut self, id: u32) {
        if id == ROOT || self.entries[id as usize].flags & DEAD != 0 { return; }
        let Entry { parent, next, .. } = self.entries[id as usize];
        if self.entries[parent as usize].child == id {
            self.entries[parent as usize].child = next;
        } else {
            let before = self.children(parent).find(|&i| self.entries[i as usize].next == id);
            if let Some(i) = before { self.entries[i as usize].next = next; }
        }
        let mut stack = vec![id];
        while let Some(i) = stack.pop() {
            stack.extend(self.children(i));
            let e = &mut self.entries[i as usize];
            e.flags |= DEAD;
            e.child = NONE;
            self.dead += 1;
        }
    }

    pub fn wants_compacting(&self) -> bool { self.dead > 10_000 && self.dead * 5 > self.entries.len() }

    /// A copy without the removed entries.
    pub fn compacted(&self) -> Self {
        let mut out = Self::new(self.stored_name(ROOT));
        out.entries.reserve(self.len());
        out.graft(ROOT, self);
        out
    }

    /// Copies everything below the root of `other` into the folder `at`.
    pub fn graft(&mut self, at: u32, other: &Self) {
        let mut stack = vec![(ROOT, at)];
        while let Some((from, to)) = stack.pop() {
            for c in other.children(from) {
                let e = other.entries[c as usize];
                if let Some(n) = self.insert(to, other.stored_name(c), e.flags & DIR != 0, e.flags & HIDDEN != 0) {
                    if e.child != NONE { stack.push((c, n)); }
                }
            }
        }
    }

    pub fn shrink(&mut self) {
        self.entries.shrink_to_fit();
        self.names.shrink_to_fit();
    }

    pub fn path(&self, id: u32) -> String {
        let mut parts = vec![];
        let mut at = id;
        while at != NONE {
            parts.push(self.stored_name(at));
            at = self.entries[at as usize].parent;
        }
        let mut s = parts.iter().rev().copied().collect::<Vec<_>>().join("\\");
        if id == ROOT { s.push('\\'); }
        s
    }

    fn below(&self, mut id: u32, dir: u32) -> bool {
        while id != NONE {
            id = self.entries[id as usize].parent;
            if id == dir { return true; }
        }
        false
    }

    // ---------- searching ----------

    /// The best `limit` hits, best first, and how many there are in all.
    pub fn search(&self, q: &Query, within: Option<u32>, limit: usize) -> (Vec<Hit>, usize) {
        let mut best: BinaryHeap<Reverse<(i32, Reverse<u32>)>> = BinaryHeap::with_capacity(limit + 1);
        let mut total = 0;
        if q.terms.is_empty() || limit == 0 { return (vec![], 0); }
        self.candidates(q, |id| {
            let e = &self.entries[id as usize];
            if e.flags & DEAD != 0 || id == ROOT { return; }
            if q.only == Only::Dirs && e.flags & DIR == 0 || q.only == Only::Files && e.flags & DIR != 0 { return; }
            let name = self.name(id);
            if !q.terms.iter().all(|t| self.fits(t, id, name)) { return; }
            if within.is_some_and(|d| !self.below(id, d)) { return; }
            total += 1;
            let key = Reverse((score(q, name, e.flags, e.depth), Reverse(id)));
            if best.len() < limit {
                best.push(key);
            } else if best.peek().is_some_and(|worst| key < *worst) {
                best.pop();
                best.push(key);
            }
        });
        let hits = best.into_sorted_vec().into_iter().map(|Reverse((score, Reverse(id)))| Hit { path: self.path(id), dir: self.is_dir(id), score }).collect();
        (hits, total)
    }

    /// Every entry whose name may fit: those that hold the query's longest fixed piece, found in the flat buffer.
    fn candidates(&self, q: &Query, mut each: impl FnMut(u32)) {
        let Some(run) = q.run.as_deref().filter(|r| !r.is_empty()) else {
            return (0..self.entries.len() as u32).for_each(each);
        };
        let at = rarest(run);
        let (lo, up) = (run[at], run[at].to_ascii_uppercase());
        let (mut from, mut entry) = (0usize, 0usize);
        while let Some(p) = memchr::memchr2(lo, up, &self.names[from..]) {
            let hit = from + p;
            from = hit + 1;
            let Some(start) = hit.checked_sub(at) else { continue };
            if self.names.get(start..start + run.len()).is_none_or(|s| !s.eq_ignore_ascii_case(run)) { continue; }
            // offsets only grow: the entry is the last one that starts at or before the hit
            entry += self.entries[entry..].partition_point(|e| e.off as usize <= start) - 1;
            each(entry as u32);
            let e = &self.entries[entry];
            from = e.off as usize + e.len as usize + 1; // one visit per name
        }
    }

    fn fits(&self, t: &Term, id: u32, name: &[u8]) -> bool {
        if t.path { return self.path(id).to_lowercase().contains(&t.text); }
        if t.text.is_ascii() && !t.wild { return find_fold(name, t.text.as_bytes()).is_some(); }
        if !t.text.is_ascii() && name.is_ascii() { return false; }
        let low = String::from_utf8_lossy(name).to_lowercase();
        if t.wild { wildcard(&low, &t.text) } else { low.contains(&t.text) }
    }

    // ---------- snapshot ----------

    /// `tag` ties the file to one volume (its serial number).
    pub fn to_bytes(&self, tag: u64) -> Vec<u8> {
        let mut out = Vec::with_capacity(40 + self.entries.len() * 20 + self.names.len());
        out.extend_from_slice(MAGIC);
        out.extend_from_slice(&tag.to_le_bytes());
        out.extend_from_slice(&(self.entries.len() as u64).to_le_bytes());
        out.extend_from_slice(&(self.names.len() as u64).to_le_bytes());
        for e in &self.entries {
            for v in [e.parent, e.next, e.child, e.off] { out.extend_from_slice(&v.to_le_bytes()); }
            out.extend_from_slice(&e.len.to_le_bytes());
            out.extend_from_slice(&[e.flags, e.depth]);
        }
        out.extend_from_slice(&self.names);
        let sum = checksum(&out);
        out.extend_from_slice(&sum.to_le_bytes());
        out
    }

    /// None for a file of another version or volume, or a damaged one. Every number in it is checked before it is used.
    pub fn from_bytes(b: &[u8], tag: u64) -> Option<Self> {
        let (body, sum) = b.split_at_checked(b.len().checked_sub(8)?)?;
        if !body.starts_with(MAGIC) || checksum(body).to_le_bytes() != *sum { return None; }
        let num = |at: usize| Some(u64::from_le_bytes(body.get(at..at + 8)?.try_into().ok()?));
        if num(8)? != tag { return None; }
        let (n, m) = (usize::try_from(num(16)?).ok()?, usize::try_from(num(24)?).ok()?);
        let table = body.get(32..32usize.checked_add(n.checked_mul(20)?)?)?;
        let names = &body[32 + table.len()..];
        if n == 0 || names.len() != m || std::str::from_utf8(names).is_err() { return None; }
        let mut dead = 0;
        let entries: Vec<Entry> = table.chunks_exact(20).map(|c| {
            let u = |i: usize| u32::from_le_bytes([c[i], c[i + 1], c[i + 2], c[i + 3]]);
            Entry { parent: u(0), next: u(4), child: u(8), off: u(12), len: u16::from_le_bytes([c[16], c[17]]), flags: c[18], depth: c[19] }
        }).collect();
        let mut end = 0;
        for (i, e) in entries.iter().enumerate() {
            let link = |l: u32| l == NONE || (l as usize) < n;
            // a parent comes before its children and offsets follow each other: no cycles, no reading outside
            let parent = if i == 0 { e.parent == NONE } else { (e.parent as usize) < i };
            let stop = e.off as usize + e.len as usize;
            if !parent || !link(e.next) || !link(e.child) || (e.next != NONE && e.next as usize >= i) || (e.child != NONE && e.child as usize <= i) || e.off as usize != end || names.get(stop) != Some(&0) { return None; }
            end = stop + 1;
            dead += usize::from(e.flags & DEAD != 0);
        }
        Some(Self { entries, names: names.to_vec(), dead })
    }
}

const MAGIC: &[u8; 8] = b"ATRIDX01";

fn checksum(b: &[u8]) -> u64 {
    let mut h = 0xcbf2_9ce4_8422_2325u64;
    let (chunks, rest) = b.as_chunks::<8>();
    for c in chunks { h = (h ^ u64::from_le_bytes(*c)).wrapping_mul(0x0000_0100_0000_01b3).rotate_left(23); }
    for &c in rest { h = (h ^ u64::from(c)).wrapping_mul(0x0000_0100_0000_01b3); }
    h
}

/// Case-insensitive for ASCII; `needle` is lower case.
fn find_fold(hay: &[u8], needle: &[u8]) -> Option<usize> {
    if needle.is_empty() { return Some(0); }
    let (lo, up) = (needle[0], needle[0].to_ascii_uppercase());
    let mut from = 0;
    while let Some(p) = memchr::memchr2(lo, up, hay.get(from..)?) {
        let at = from + p;
        if hay.get(at..at + needle.len())?.eq_ignore_ascii_case(needle) { return Some(at); }
        from = at + 1;
    }
    None
}

/// The place in `run` of the byte seen least often in file names: fewer false starts for the scan.
fn rarest(run: &[u8]) -> usize {
    const COMMON: &[u8] = b"etaonisrldcmpu_.0gh1-2fbvyx3w45k8697 jqz";
    (0..run.len()).max_by_key(|&i| COMMON.iter().position(|&c| c == run[i]).unwrap_or(COMMON.len())).unwrap_or(0)
}

/// `*` any run of characters, `?` one character; both sides lower case.
pub fn wildcard(name: &str, pattern: &str) -> bool {
    let (n, p): (Vec<char>, Vec<char>) = (name.chars().collect(), pattern.chars().collect());
    let (mut i, mut j) = (0, 0);
    let mut retry: Option<(usize, usize)> = None;
    while i < n.len() {
        if j < p.len() && p[j] == '*' {
            retry = Some((i, j));
            j += 1;
        } else if j < p.len() && (p[j] == '?' || p[j] == n[i]) {
            i += 1;
            j += 1;
        } else if let Some((ri, rj)) = retry {
            retry = Some((ri + 1, rj));
            (i, j) = (ri + 1, rj + 1);
        } else {
            return false;
        }
    }
    p[j..].iter().all(|&c| c == '*')
}

fn stem(name: &[u8]) -> &[u8] {
    match name.iter().rposition(|&c| c == b'.') {
        Some(i) if i > 0 && name.len() - i <= 6 => &name[..i],
        _ => name,
    }
}

/// Higher is better: how well the name fits first, then where it lies.
fn score(q: &Query, name: &[u8], flags: u8, depth: u8) -> i32 {
    let ascii = q.full.is_ascii();
    let low;
    let hay: &[u8] = if ascii { name } else { low = String::from_utf8_lossy(name).to_lowercase(); low.as_bytes() };
    let class = |want: &str| -> i32 {
        let want = want.as_bytes();
        if want.is_empty() { return 1000; }
        if hay.eq_ignore_ascii_case(want) || stem(hay).eq_ignore_ascii_case(want) { return 6000; }
        let mut from = 0;
        let mut found = false;
        while let Some(p) = hay.get(from..).and_then(|h| find_fold(h, want)) {
            let at = from + p;
            if at == 0 { return 4000; }
            let (before, here) = (hay[at - 1], hay[at]);
            if !before.is_ascii_alphanumeric() && before < 0x80 || before.is_ascii_lowercase() && here.is_ascii_uppercase() { return 2500; }
            found = true;
            from = at + 1;
        }
        if found { 1000 } else { 0 }
    };
    let mut s = class(&q.full);
    if s == 0 { s = q.terms.iter().filter(|t| !t.wild && !t.path).map(|t| class(&t.text)).min().unwrap_or(1000) - 300; }
    let ends = |e: &[u8]| name.len() > e.len() && name[name.len() - e.len()..].eq_ignore_ascii_case(e);
    if flags & APPS != 0 && ends(b".lnk") { s += 3000; } else if flags & JUNK == 0 && ends(b".exe") { s += 300; }
    if flags & USER != 0 { s += 900; }
    if flags & JUNK != 0 { s -= 2200; }
    if flags & HIDDEN != 0 { s -= 700; }
    if flags & DIR != 0 { s += 250; }
    s - 4 * (name.len() as i32).min(120) - 25 * i32::from(depth).min(40)
}

#[derive(Clone, Copy, Debug, PartialEq, Default)]
pub enum Only { #[default] All, Files, Dirs }

#[derive(Debug, PartialEq)]
struct Term {
    text: String, // lower case
    wild: bool,
    path: bool, // holds a backslash: looked for in the whole path
}

#[derive(Debug, PartialEq, Default)]
pub struct Query {
    terms: Vec<Term>,
    full: String,
    run: Option<Vec<u8>>,
    pub only: Only,
}

impl Query {
    /// Words apart must all be in the name, in any order; "words in quotes" stay together; * and ? are wildcards.
    pub fn parse(text: &str) -> Self {
        let mut words: Vec<String> = vec![];
        for (i, part) in text.split('"').enumerate() {
            if i % 2 == 1 { words.push(part.trim().to_string()); } else { words.extend(part.split_whitespace().map(String::from)); }
        }
        let terms: Vec<Term> = words.iter().map(|w| w.to_lowercase().replace('/', "\\")).filter(|w| !w.is_empty()).map(|w| Term { wild: w.contains(['*', '?']) && !w.contains('\\'), path: w.contains('\\'), text: w }).collect();
        let full = terms.iter().filter(|t| !t.wild && !t.path).map(|t| t.text.as_str()).collect::<Vec<_>>().join(" ");
        // the longest piece without wildcards and without letters that have two forms outside ASCII
        let run = terms.iter().filter(|t| !t.path)
            .flat_map(|t| t.text.split(|c: char| c == '*' || c == '?' || (!c.is_ascii() && (c.to_uppercase().ne([c]) || c.to_lowercase().ne([c])))))
            .max_by_key(|r| r.len()).filter(|r| !r.is_empty()).map(|r| r.as_bytes().to_vec());
        Self { terms, full, run, only: Only::All }
    }

    pub fn is_empty(&self) -> bool { self.terms.is_empty() }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn add(ix: &mut Index, path: &str, dir: bool) -> u32 {
        let mut at = ROOT;
        let parts: Vec<&str> = path.split('\\').skip(1).collect();
        for (i, p) in parts.iter().enumerate() {
            at = ix.child(at, p).unwrap_or_else(|| ix.insert(at, p, dir || i + 1 < parts.len(), false).unwrap());
        }
        at
    }

    fn sample() -> Index {
        let mut ix = Index::new("C:");
        for f in [
            r"C:\Users\me\Documents\Rechnung 2024.pdf", r"C:\Users\me\Documents\Steuer\rechnung.xlsx", r"C:\Windows\System32\notepad.exe",
            r"C:\ProgramData\Microsoft\Windows\Start Menu\Programs\Notepad.lnk", r"C:\Users\me\AppData\Local\notepad.log", r"C:\Users\me\Bilder\Größe ÄNDERN.png",
            r"C:\Users\me\文件\报告.docx", r"C:\Projekte\MyNotepadClone\main.rs",
        ] { add(&mut ix, f, false); }
        ix
    }

    fn names(ix: &Index, q: &str) -> Vec<String> {
        ix.search(&Query::parse(q), None, 100).0.into_iter().map(|h| h.path).collect()
    }

    #[test]
    fn finds_in_any_case_and_order() {
        let ix = sample();
        assert_eq!(names(&ix, "RECHNUNG"), [r"C:\Users\me\Documents\Steuer\rechnung.xlsx", r"C:\Users\me\Documents\Rechnung 2024.pdf"]);
        assert_eq!(names(&ix, "2024 rech"), [r"C:\Users\me\Documents\Rechnung 2024.pdf"]);
        assert_eq!(names(&ix, "größe"), [r"C:\Users\me\Bilder\Größe ÄNDERN.png"]);
        assert_eq!(names(&ix, "ändern"), [r"C:\Users\me\Bilder\Größe ÄNDERN.png"]);
        assert_eq!(names(&ix, "报告"), [r"C:\Users\me\文件\报告.docx"]);
        assert_eq!(names(&ix, "\"rechnung 2024\""), [r"C:\Users\me\Documents\Rechnung 2024.pdf"]);
        assert!(names(&ix, "gibtsnicht").is_empty() && names(&ix, "").is_empty());
    }

    #[test]
    fn programs_come_first_and_system_folders_last() {
        assert_eq!(names(&sample(), "notepad"), [
            r"C:\ProgramData\Microsoft\Windows\Start Menu\Programs\Notepad.lnk", r"C:\Windows\System32\notepad.exe", r"C:\Users\me\AppData\Local\notepad.log", r"C:\Projekte\MyNotepadClone",
        ]);
    }

    #[test]
    fn wildcards_paths_and_kinds() {
        let ix = sample();
        assert_eq!(names(&ix, "*.pdf"), [r"C:\Users\me\Documents\Rechnung 2024.pdf"]);
        assert_eq!(names(&ix, "re*.xls?"), [r"C:\Users\me\Documents\Steuer\rechnung.xlsx"]);
        assert_eq!(names(&ix, r"steuer\re"), [r"C:\Users\me\Documents\Steuer\rechnung.xlsx"]);
        let mut q = Query::parse("s");
        q.only = Only::Dirs;
        assert!(ix.search(&q, None, 100).0.iter().all(|h| h.dir));
        let docs = ix.lookup(r"c:\users\ME\documents\steuer").unwrap();
        assert_eq!(ix.search(&Query::parse("rechnung"), Some(docs), 9).1, 1);
        assert!(wildcard("abc", "a*c") && wildcard("aXbXc", "a*x*c") == false && wildcard("", "*") && !wildcard("ab", "a"));
    }

    #[test]
    fn the_limit_keeps_the_best_and_counts_all() {
        let mut ix = Index::new("D:");
        for i in 0..500 { add(&mut ix, &format!(r"D:\a\xx bericht {i}.txt"), false); }
        add(&mut ix, r"D:\a\bericht", true);
        let (hits, total) = ix.search(&Query::parse("bericht"), None, 5);
        assert_eq!((hits.len(), total), (5, 501));
        assert_eq!(hits[0].path, r"D:\a\bericht");
        assert!(hits.windows(2).all(|w| w[0].score >= w[1].score));
    }

    #[test]
    fn removing_takes_the_whole_folder() {
        let mut ix = sample();
        let before = ix.len();
        let docs = ix.lookup(r"C:\Users\me\Documents").unwrap();
        ix.remove(docs);
        ix.remove(docs);
        assert_eq!(ix.len(), before - 4);
        assert!(names(&ix, "rechnung").is_empty() && ix.lookup(r"C:\Users\me\Documents").is_none());
        assert!(ix.lookup(r"C:\Users\me\Bilder").is_some());
        add(&mut ix, r"C:\Users\me\Documents\neu.txt", false);
        let c = ix.compacted();
        assert_eq!((c.len(), c.dead), (ix.len(), 0));
        assert_eq!(names(&c, "neu"), names(&ix, "neu"));
        assert_eq!(names(&c, "notepad"), names(&ix, "notepad"));
    }

    #[test]
    fn a_snapshot_comes_back_and_a_damaged_one_does_not() {
        let mut ix = sample();
        ix.remove(ix.lookup(r"C:\Projekte").unwrap());
        let b = ix.to_bytes(7);
        assert_eq!(Index::from_bytes(&b, 7).as_ref(), Some(&ix));
        assert_eq!(Index::from_bytes(&b, 8), None);
        for cut in [0, 7, 8, 31, 40, b.len() - 1] { assert_eq!(Index::from_bytes(&b[..cut], 7), None); }
        // damage with a checksum that fits: must be refused or harmless, never crash
        for at in 16..b.len() - 8 {
            let mut d = b.clone();
            d[at] ^= 0x41;
            let end = d.len() - 8;
            let sum = checksum(&d[..end]).to_le_bytes();
            d[end..].copy_from_slice(&sum);
            if let Some(x) = Index::from_bytes(&d, 7) { x.search(&Query::parse("e"), Some(1), 50); let _ = x.compacted(); }
        }
    }

    #[test]
    fn a_million_files_answer_quickly() {
        let mut ix = Index::new("C:");
        let words = ["report", "image", "setup", "data", "Kernel", "index", "config", "Module", "lib", "test"];
        let mut n = 0u32;
        for a in 0..100 {
            let d = ix.insert(ROOT, &format!("folder{a}"), true, false).unwrap();
            for b in 0..100 {
                let e = ix.insert(d, &format!("{}_{b}", words[b % 10]), true, false).unwrap();
                for c in 0..100u32 {
                    n = n.wrapping_mul(1_103_515_245).wrapping_add(12_345);
                    ix.insert(e, &format!("{}-{:x}.{}", words[(n >> 16) as usize % 10], n, ["dll", "txt", "png"][c as usize % 3]), false, false).unwrap();
                }
            }
        }
        ix.shrink();
        assert!(ix.len() > 1_000_000 && ix.bytes() < 60_000_000, "{} files, {} bytes", ix.len(), ix.bytes());
        for q in ["report", "e", "zzz", "kernel ff png", "*.txt"] {
            let t = std::time::Instant::now();
            let (_, total) = ix.search(&Query::parse(q), None, 100);
            let ms = t.elapsed().as_millis();
            println!("{q:>14}: {total:>7} hits in {ms} ms");
            assert!(cfg!(debug_assertions) || ms < 400, "{q}: {ms} ms");
        }
    }
}
