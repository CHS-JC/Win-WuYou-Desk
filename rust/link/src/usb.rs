//! A phone on the cable. Windows shows its files to programs by WPD (as "This PC" does), no app needed: once the phone is
//! unlocked and was told to share them. What its camera adds from then on, photos, videos and screenshots, is copied into
//! WorkDesk; what was there before stays where it is. Nothing is ever written to the phone.
//!
//! Most phones tell when a file is added. Some do not, so the camera's folders are looked at as well, the more seldom the
//! longer a look takes.
use crate::desk;
use std::{collections::{HashMap, HashSet}, fs, io::Write, path::{Path, PathBuf}, sync::{Arc, atomic::{AtomicBool, Ordering::SeqCst}}, time::{Duration, Instant}};

const MOST: u64 = 300 << 20; // a long film is not what somebody wants at once
const STEADY: Duration = Duration::from_millis(500); // the size did not change for that long: it is written
const TRIES: u32 = 40;

#[derive(Clone, Debug, Default, PartialEq)]
pub struct Info { pub name: String, pub parent: String, pub size: u64 }

/// What of a phone is needed here (usb::wpd; the tests have one of their own).
pub trait Camera {
    fn children(&self, id: &str) -> Option<Vec<String>>;
    fn info(&self, id: &str) -> Option<Info>;
    fn read(&self, id: &str, to: &mut dyn Write, stop: &AtomicBool) -> Option<u64>;
}

fn kind(name: &str) -> Option<bool> { // Some(true): a film
    if name.starts_with('.') { return None; }
    let ext = name.rsplit_once('.')?.1.to_ascii_lowercase();
    if ["jpg", "jpeg", "png", "heic", "heif", "webp", "gif", "avif"].contains(&ext.as_str()) { return Some(false); }
    ["mp4", "mov", "3gp", "webm", "m4v"].contains(&ext.as_str()).then_some(true)
}

fn stem(name: &str) -> String { name.rsplit_once('.').map_or(name, |n| n.0).to_ascii_lowercase() }

struct Waiting { info: Info, since: Instant, tries: u32 }

/// One phone: what it had, and what has come since.
pub struct Roll<C: Camera> {
    pub camera: C,
    dcim: Vec<String>,                 // one for each storage
    folders: HashMap<String, HashSet<String>>, // the camera's, and what was seen in them
    ours: HashMap<String, bool>,       // whether a folder is one of the camera's
    before: HashSet<String>,           // what was there when the phone was plugged in
    met: HashSet<String>,              // what has come since
    done: HashSet<String>,
    pictures: HashSet<String>,         // by stem: a live photo's film is not wanted beside it
    waiting: HashMap<String, Waiting>,
    look: Instant,
    pause: Duration,
}

impl<C: Camera> Roll<C> {
    /// None: the phone shows no camera folder (yet): it is locked, or only charges.
    pub fn new(camera: C, root: &str) -> Option<Roll<C>> {
        let mut dcim = Vec::new();
        for storage in camera.children(root)? {
            for f in camera.children(&storage).unwrap_or_default() {
                if camera.info(&f).is_some_and(|i| i.name.eq_ignore_ascii_case("DCIM")) { dcim.push(f); }
            }
        }
        if dcim.is_empty() { return None; }
        let mut r = Roll { camera, dcim, folders: HashMap::new(), ours: HashMap::new(), before: HashSet::new(), met: HashSet::new(), done: HashSet::new(), pictures: HashSet::new(), waiting: HashMap::new(), look: Instant::now(), pause: Duration::ZERO };
        r.look(true);
        Some(r)
    }

    fn look(&mut self, first: bool) {
        let begun = Instant::now();
        let mut new = Vec::new();
        for d in &self.dcim {
            for f in self.camera.children(d).unwrap_or_default() {
                let fresh = !self.folders.contains_key(&f);
                if fresh && self.camera.info(&f).is_none_or(|i| i.name.starts_with('.') || kind(&i.name).is_some()) { continue; }
                let Some(now) = self.camera.children(&f) else { continue };
                let seen = self.folders.entry(f).or_default();
                for id in now { if seen.insert(id.clone()) { if first { self.before.insert(id); } else { new.push(id); } } }
            }
        }
        for id in new { self.hint(id, true); }
        let took = begun.elapsed();
        self.pause = (took * 25).max(Duration::from_secs(4));
        self.look = Instant::now() + self.pause;
    }

    /// The phone says, or a look showed, that this one is new; or else that it has changed, which only counts for one that
    /// came while we were here: an old photo that is looked at or edited is no new one.
    pub fn hint(&mut self, id: String, new: bool) {
        if self.before.contains(&id) || !(new || self.met.contains(&id)) { return; }
        self.met.insert(id.clone());
        if !self.done.contains(&id) && !self.folders.contains_key(&id) {
            self.waiting.entry(id).or_insert(Waiting { info: Info::default(), since: Instant::now(), tries: 0 });
        }
    }

    fn of_camera(&mut self, folder: &str) -> bool {
        let (mut at, mut way, mut yes) = (folder.to_string(), Vec::new(), false);
        for _ in 0..6 {
            if let Some(known) = self.ours.get(&at) { yes = *known; break; }
            if self.dcim.contains(&at) { yes = true; break; }
            let Some(i) = self.camera.info(&at) else { return false };
            way.push(at);
            if ["dcim", "camera", "screenshots"].contains(&i.name.to_lowercase().as_str()) { yes = true; break; }
            at = i.parent;
        }
        for w in way { self.ours.insert(w, yes); }
        yes
    }

    /// What is ready now: copied into `dir`. Returns the files' paths.
    pub fn step(&mut self, dir: &Path, stop: &AtomicBool) -> Vec<PathBuf> {
        if Instant::now() >= self.look { self.look(false); }
        let mut out = Vec::new();
        let due: Vec<String> = self.waiting.iter().filter(|(_, w)| w.tries == 0 || w.since.elapsed() >= STEADY).map(|(id, _)| id.clone()).collect();
        for id in due {
            let info = self.camera.info(&id);
            let w = self.waiting.get_mut(&id).unwrap();
            w.tries += 1;
            // under way, it has another name or no size; gone: it was only a name for a moment
            let ready = info.as_ref().is_some_and(|i| i.size > 0 && *i == w.info && kind(&i.name).is_some());
            if !ready {
                if w.tries > TRIES || (info.is_none() && w.tries > 4) || info.as_ref().is_some_and(|i| *i == w.info && i.size > 0) {
                    self.waiting.remove(&id);
                } else {
                    (w.info, w.since) = (info.unwrap_or_default(), Instant::now());
                }
                continue;
            }
            self.waiting.remove(&id);
            self.done.insert(id.clone());
            let info = info.unwrap();
            let film = kind(&info.name) == Some(true);
            if info.size > MOST || !self.of_camera(&info.parent) || (film && self.pictures.contains(&stem(&info.name))) { continue; }
            if !film { self.pictures.insert(stem(&info.name)); }
            if let Some(p) = self.fetch(&id, &info, dir, stop) { out.push(p); }
        }
        out
    }

    fn fetch(&self, id: &str, info: &Info, dir: &Path, stop: &AtomicBool) -> Option<PathBuf> {
        let _ = fs::create_dir_all(dir);
        let (part, mut file) = desk::part_file(dir)?;
        let whole = self.camera.read(id, &mut file, stop) == Some(info.size) && file.flush().is_ok();
        drop(file);
        let to = desk::free_path(dir, &desk::clean_name(&info.name));
        if whole && fs::rename(&part, &to).is_ok() { return Some(to); }
        let _ = fs::remove_file(part);
        None
    }

    pub fn busy(&self) -> bool { !self.waiting.is_empty() }
}

/// Looks after the phones on the cable, on a thread of its own, until it is dropped or none is left.
pub struct Watch { stop: Arc<AtomicBool>, over: Arc<AtomicBool> }

impl Watch {
    pub fn start(dir: PathBuf) -> Watch {
        let w = Watch { stop: Arc::default(), over: Arc::default() };
        let (stop, over) = (w.stop.clone(), w.over.clone());
        std::thread::spawn(move || {
            run(&dir, &stop);
            over.store(true, SeqCst);
        });
        w
    }
    pub fn over(&self) -> bool { self.over.load(SeqCst) }
}

impl Drop for Watch { fn drop(&mut self) { self.stop.store(true, SeqCst); } }

#[cfg(not(windows))]
fn run(_: &Path, _: &AtomicBool) {}

#[cfg(windows)]
fn run(dir: &Path, stop: &AtomicBool) { wpd::run(dir, stop) }

#[cfg(windows)]
mod wpd {
    use super::*;
    use crate::say;
    use std::sync::mpsc::{Receiver, Sender, channel};
    use windows::{Win32::{Devices::PortableDevices::*, Foundation::PROPERTYKEY, System::Com::*}, core::{HSTRING, PWSTR, Ref, implement}};

    const LOCKED: Duration = Duration::from_secs(5); // and then look again
    const NONE_LEFT: Duration = Duration::from_secs(8);

    enum News { Object(String, bool), Gone }

    #[implement(IPortableDeviceEventCallback)]
    struct Ear(std::sync::Mutex<Sender<News>>);

    impl IPortableDeviceEventCallback_Impl for Ear_Impl {
        fn OnEvent(&self, p: Ref<IPortableDeviceValues>) -> windows::core::Result<()> {
            let Ok(v) = p.ok() else { return Ok(()) };
            let Ok(event) = (unsafe { v.GetGuidValue(&WPD_EVENT_PARAMETER_EVENT_ID) }) else { return Ok(()) };
            let news = if event == WPD_EVENT_DEVICE_REMOVED { Some(News::Gone) }
                else if event == WPD_EVENT_OBJECT_ADDED || event == WPD_EVENT_OBJECT_UPDATED {
                    text(v, &WPD_OBJECT_ID).map(|id| News::Object(id, event == WPD_EVENT_OBJECT_ADDED))
                }
                else { None };
            if let (Some(n), Ok(to)) = (news, self.0.lock()) { let _ = to.send(n); }
            Ok(())
        }
    }

    fn own(p: PWSTR) -> Option<String> {
        if p.is_null() { return None; }
        let s = unsafe { p.to_string() }.ok();
        unsafe { CoTaskMemFree(Some(p.0 as _)) };
        s
    }
    fn text(v: &IPortableDeviceValues, key: &PROPERTYKEY) -> Option<String> { own(unsafe { v.GetStringValue(key) }.ok()?) }

    pub struct Phone { device: IPortableDevice, content: IPortableDeviceContent, properties: IPortableDeviceProperties, files: IPortableDeviceResources, keys: IPortableDeviceKeyCollection }

    impl Phone {
        fn open(id: &str) -> windows::core::Result<Phone> {
            unsafe {
                let me: IPortableDeviceValues = CoCreateInstance(&PortableDeviceValues, None, CLSCTX_INPROC_SERVER)?;
                me.SetStringValue(&WPD_CLIENT_NAME, &HSTRING::from("WuYou WorkDesk"))?;
                me.SetUnsignedIntegerValue(&WPD_CLIENT_DESIRED_ACCESS, 0x8000_0000)?; // GENERIC_READ
                me.SetUnsignedIntegerValue(&WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE, 0x0002_0000)?; // SECURITY_IMPERSONATION
                let device: IPortableDevice = CoCreateInstance(&PortableDeviceFTM, None, CLSCTX_INPROC_SERVER)?;
                device.Open(&HSTRING::from(id), &me)?;
                let content = device.Content()?;
                let keys: IPortableDeviceKeyCollection = CoCreateInstance(&PortableDeviceKeyCollection, None, CLSCTX_INPROC_SERVER)?;
                for k in [&WPD_OBJECT_ORIGINAL_FILE_NAME, &WPD_OBJECT_NAME, &WPD_OBJECT_PARENT_ID, &WPD_OBJECT_SIZE] { keys.Add(k)?; }
                Ok(Phone { properties: content.Properties()?, files: content.Transfer()?, device, content, keys })
            }
        }
    }

    impl Drop for Phone { fn drop(&mut self) { unsafe { let _ = self.device.Close(); } } }

    impl Camera for Phone {
        fn children(&self, id: &str) -> Option<Vec<String>> {
            unsafe {
                let e = self.content.EnumObjects(0, &HSTRING::from(id), None).ok()?;
                let mut out = Vec::new();
                loop {
                    let (mut some, mut n) = ([PWSTR::null(); 64], 0);
                    let r = e.Next(&mut some, &mut n);
                    out.extend(some.iter().take(n as usize).filter_map(|p| own(*p)));
                    if r.is_err() || n == 0 { return Some(out); }
                }
            }
        }
        fn info(&self, id: &str) -> Option<Info> {
            let v = unsafe { self.properties.GetValues(&HSTRING::from(id), &self.keys) }.ok()?;
            Some(Info {
                name: text(&v, &WPD_OBJECT_ORIGINAL_FILE_NAME).filter(|n| !n.is_empty()).or_else(|| text(&v, &WPD_OBJECT_NAME))?,
                parent: text(&v, &WPD_OBJECT_PARENT_ID).unwrap_or_default(),
                size: unsafe { v.GetUnsignedLargeIntegerValue(&WPD_OBJECT_SIZE) }.unwrap_or(0),
            })
        }
        fn read(&self, id: &str, to: &mut dyn Write, stop: &AtomicBool) -> Option<u64> {
            let (mut best, mut stream, mut all) = (0u32, None, 0u64);
            unsafe { self.files.GetStream(&HSTRING::from(id), &WPD_RESOURCE_DEFAULT, STGM_READ.0, &mut best, &mut stream) }.ok()?;
            let stream = stream?;
            let mut buffer = vec![0u8; (best as usize).clamp(64 << 10, 4 << 20)];
            loop {
                if stop.load(SeqCst) { return None; }
                let mut n = 0;
                if unsafe { stream.Read(buffer.as_mut_ptr().cast(), buffer.len() as u32, Some(&mut n)) }.is_err() { return None; }
                if n == 0 { return Some(all); }
                to.write_all(&buffer[..n as usize]).ok()?;
                all += u64::from(n);
            }
        }
    }

    /// Those with files of their own. A stick or a card reader is a drive already, and no phone.
    fn plugged(m: &IPortableDeviceManager) -> Vec<String> {
        unsafe {
            let _ = m.RefreshDeviceList();
            let mut n = 0;
            if m.GetDevices(std::ptr::null_mut(), &mut n).is_err() || n == 0 { return Vec::new(); }
            let mut ids = vec![PWSTR::null(); n as usize];
            if m.GetDevices(ids.as_mut_ptr(), &mut n).is_err() { return Vec::new(); }
            ids.into_iter().filter_map(own).filter(|id| !id.to_lowercase().contains("wpdbusenum")).collect()
        }
    }

    fn name(m: &IPortableDeviceManager, id: &str) -> String {
        let (mut b, mut n) = ([0u16; 128], 128);
        let ok = unsafe { m.GetDeviceFriendlyName(&HSTRING::from(id), PWSTR(b.as_mut_ptr()), &mut n) }.is_ok();
        let s = String::from_utf16_lossy(&b[..if ok { b.iter().position(|c| *c == 0).unwrap_or(0) } else { 0 }]);
        if s.trim().is_empty() { "Phone".into() } else { s.trim().to_string() }
    }

    struct On { name: String, roll: Option<(Roll<Phone>, Receiver<News>)>, again: Instant, told: bool }

    fn begin(id: &str) -> Option<(Roll<Phone>, Receiver<News>)> {
        let phone = Phone::open(id).ok()?;
        let (send, news) = channel();
        let ear: IPortableDeviceEventCallback = Ear(std::sync::Mutex::new(send)).into();
        let device = phone.device.clone();
        let roll = Roll::new(phone, "DEVICE")?; // WPD_DEVICE_OBJECT_ID
        let _ = unsafe { device.Advise(0, &ear, None) }.map(own); // until the device is closed; without it the looks are left
        Some((roll, news))
    }

    pub fn run(dir: &Path, stop: &AtomicBool) {
        unsafe { let _ = CoInitializeEx(None, COINIT_MULTITHREADED); }
        let Ok(manager) = (unsafe { CoCreateInstance::<_, IPortableDeviceManager>(&PortableDeviceManager, None, CLSCTX_INPROC_SERVER) }) else {
            return say("log", &["phone by cable: Windows has no WPD here"]);
        };
        let mut phones: HashMap<String, On> = HashMap::new();
        let (mut list, mut left) = (Instant::now(), Instant::now());
        while !stop.load(SeqCst) {
            if Instant::now() >= list {
                let now = plugged(&manager);
                phones.retain(|id, p| now.contains(id) || { if p.told { say("usbgone", &[&p.name]); } false });
                for id in now { phones.entry(id.clone()).or_insert_with(|| On { name: name(&manager, &id), roll: None, again: Instant::now(), told: false }); }
                list = Instant::now() + Duration::from_secs(3);
            }
            if !phones.is_empty() { left = Instant::now(); } else if left.elapsed() > NONE_LEFT { break; }
            let mut busy = false;
            for (id, p) in &mut phones {
                if p.roll.is_none() && Instant::now() >= p.again {
                    p.roll = begin(id);
                    p.again = Instant::now() + LOCKED;
                    if p.roll.is_some() { p.told = true; say("usb", &[&p.name]); } else if !p.told { p.told = true; say("locked", &[&p.name]); }
                }
                let Some((roll, news)) = &mut p.roll else { continue };
                let mut gone = false;
                for n in news.try_iter() { match n { News::Object(o, new) => roll.hint(o, new), News::Gone => gone = true } }
                if !gone { for path in roll.step(dir, stop) { say("file", &[&path.to_string_lossy(), &p.name]); } }
                busy |= roll.busy();
                if gone { p.roll = None; p.again = Instant::now() + LOCKED; list = Instant::now(); }
            }
            std::thread::sleep(Duration::from_millis(if busy { 120 } else { 400 }));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::{cell::RefCell, rc::Rc};

    #[derive(Clone, Default)]
    struct Fake(Rc<RefCell<HashMap<String, (Info, Vec<u8>)>>>);

    impl Fake {
        fn add(&self, id: &str, parent: &str, name: &str, bytes: &[u8]) {
            self.0.borrow_mut().insert(id.into(), (Info { name: name.into(), parent: parent.into(), size: bytes.len() as u64 }, bytes.into()));
        }
    }
    impl Camera for Fake {
        fn children(&self, id: &str) -> Option<Vec<String>> { Some(self.0.borrow().iter().filter(|(_, v)| v.0.parent == id).map(|(k, _)| k.clone()).collect()) }
        fn info(&self, id: &str) -> Option<Info> { self.0.borrow().get(id).map(|v| v.0.clone()) }
        fn read(&self, id: &str, to: &mut dyn Write, _: &AtomicBool) -> Option<u64> { let b = self.0.borrow().get(id)?.1.clone(); to.write_all(&b).ok()?; Some(b.len() as u64) }
    }

    fn phone() -> Fake {
        let f = Fake::default();
        f.add("s1", "DEVICE", "Internal storage", b"");
        f.add("d", "s1", "DCIM", b"");
        f.add("cam", "d", "Camera", b"");
        f.add("dl", "s1", "Download", b"");
        f.add("pics", "s1", "Pictures", b"");
        f.add("shots", "pics", "Screenshots", b"");
        f.add("old", "cam", "old.jpg", b"old");
        f
    }

    fn settle(r: &mut Roll<Fake>, dir: &Path) -> Vec<String> {
        let (stop, mut out, end) = (AtomicBool::new(false), Vec::new(), Instant::now() + STEADY * 3);
        while Instant::now() < end {
            out.extend(r.step(dir, &stop).iter().map(|p| p.file_name().unwrap().to_string_lossy().into_owned()));
            std::thread::sleep(Duration::from_millis(20));
        }
        out.sort();
        out
    }

    #[test]
    fn only_what_the_camera_adds_comes() {
        let dir = std::env::temp_dir().join(format!("wuyou-link-usb-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        let f = phone();
        let mut r = Roll::new(f.clone(), "DEVICE").unwrap();
        assert!(settle(&mut r, &dir).is_empty(), "nothing of before");
        // told by the phone
        f.add("n1", "cam", "IMG_1.HEIC", b"new");
        f.add("n2", "cam", "IMG_1.MOV", b"its film");
        f.add("n3", "dl", "chat.jpg", b"somebody sent it");
        f.add("n4", "shots", "Screen.png", b"shot");
        f.add("n5", "cam", ".pending-7-x.jpg", b"half");
        f.add("n6", "cam", "note.txt", b"text");
        for id in ["n1", "n1", "n3", "n4", "n5", "n6", "old", "cam", "missing"] { r.hint(id.into(), true); }
        r.hint("old".into(), false);
        assert_eq!(settle(&mut r, &dir), ["IMG_1.HEIC", "Screen.png"]);
        r.hint("n2".into(), true);
        f.add("n5", "cam", "x.jpg", b"whole now"); // the phone gives it its name once it is written
        r.hint("n5".into(), false);
        assert_eq!(settle(&mut r, &dir), ["x.jpg"]);
        assert_eq!(fs::read(dir.join("x.jpg")).unwrap(), b"whole now");
        // the phone says nothing: a look finds it, in a folder made since, too
        f.add("m1", "cam", "y.jpg", b"y");
        f.add("month", "d", "202702__", b"");
        f.add("m2", "month", "z.mp4", b"z");
        r.look = Instant::now();
        assert_eq!(settle(&mut r, &dir), ["y.jpg", "z.mp4"]);
        assert!(!r.busy());
        assert!(fs::read_dir(&dir).unwrap().flatten().all(|e| !e.file_name().to_string_lossy().ends_with(".part")));
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_locked_phone_shows_nothing() {
        let f = Fake::default();
        assert!(Roll::new(f.clone(), "DEVICE").is_none());
        f.add("s1", "DEVICE", "Internal storage", b"");
        assert!(Roll::new(f, "DEVICE").is_none());
    }
}
