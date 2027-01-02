//! The one phone that is connected, and what it and the PC tell each other. Requests and answers are a line of the kind
//! `op=put&name=…` (form.rs) and, behind it, bytes; all of it sealed (crypt.rs).
//!
//! A phone first says hello and gets a token, by random numbers of this run; whatever else it asks names the token. So
//! what somebody recorded yesterday and sends again today is refused, and so is a request heard twice.
use crate::{crypt::{self, Key, Nonce}, desk::{self, Inbox, Put}, form::{Form, escape}, http::{Answer, Request}};
use std::{collections::{HashSet, VecDeque}, path::PathBuf, sync::{Condvar, Mutex, MutexGuard}, time::{Duration, Instant}};

pub const PART: usize = 2 << 20; // of a file, per request
const MOST_TEXT: usize = 1 << 20;
const POLL: Duration = Duration::from_secs(25);
const SILENT: Duration = Duration::from_secs(12); // no request for that long: its screen is off, or it left

pub type Say = Box<dyn Fn(&str, &[&str]) + Send + Sync>;

struct Phone { token: String, name: String, seen: Instant, polls: u32, here: bool, left: bool, nonces: HashSet<Nonce> }

struct State {
    key: Key,
    given: VecDeque<(String, String)>, // token and name of those who said hello
    replaced: VecDeque<String>,
    phone: Option<Phone>,
    clip: String,
    revision: u64,
    closing: bool,
}

pub struct Session {
    dir: PathBuf,
    pc: String,
    say: Say,
    state: Mutex<State>,
    news: Condvar,
    inbox: Mutex<Inbox>,
}

#[derive(Debug, PartialEq)]
pub enum Presence { Nobody, Here, Away(Duration) }

fn pack(head: Form, bytes: &[u8]) -> Vec<u8> {
    let head = head.to_string();
    let mut out = (head.len() as u32).to_le_bytes().to_vec();
    out.extend(head.as_bytes());
    out.extend(bytes);
    out
}

fn unpack(plain: &[u8]) -> Option<(Form, &[u8])> {
    let (n, rest) = plain.split_first_chunk::<4>()?;
    let (head, bytes) = rest.split_at_checked(u32::from_le_bytes(*n) as usize)?;
    Some((Form::parse(std::str::from_utf8(head).ok()?), bytes))
}

impl Session {
    pub fn new(dir: PathBuf, pc: String, key: Key, say: Say) -> Session {
        let state = State { key, given: VecDeque::new(), replaced: VecDeque::new(), phone: None, clip: String::new(), revision: 1, closing: false };
        Session { dir, pc, say, state: Mutex::new(state), news: Condvar::new(), inbox: Mutex::default() }
    }

    fn state(&self) -> MutexGuard<'_, State> { self.state.lock().unwrap_or_else(|e| e.into_inner()) }

    /// Something in the folder is new or gone.
    pub fn changed(&self) { self.state().revision += 1; self.news.notify_all(); }

    pub fn set_clip(&self, text: String) {
        let mut s = self.state();
        if s.clip != text { (s.clip, s.revision) = (text, s.revision + 1); self.news.notify_all(); }
    }

    /// From now on only who has `key` gets in: whoever was here is out.
    pub fn renew(&self, key: Key) {
        let mut s = self.state();
        s.key = key;
        s.given.clear();
        s.phone = None;
        self.news.notify_all();
        drop(s);
        self.inbox.lock().unwrap_or_else(|e| e.into_inner()).clear();
    }

    /// The server ends: no request may wait any longer.
    pub fn close(&self, on: bool) {
        let mut s = self.state();
        s.closing = on;
        if on { s.phone = None; s.given.clear(); s.clip.clear(); }
        self.news.notify_all();
        drop(s);
        self.inbox.lock().unwrap_or_else(|e| e.into_inner()).clear();
    }

    pub fn presence(&self) -> Presence {
        let mut s = self.state();
        let Some(p) = &mut s.phone else { return Presence::Nobody };
        let silent = p.seen.elapsed();
        if !p.left && (p.polls > 0 || silent < SILENT) { return Presence::Here; }
        if std::mem::take(&mut p.here) { (self.say)("away", &[&p.name]); }
        Presence::Away(silent)
    }

    pub fn answer(&self, page: &[u8], icon: &[u8], r: Request) -> Answer {
        match (r.get, r.path.as_str()) {
            (true, "/") => Answer::ok("text/html; charset=utf-8", page),
            (true, "/icon.png") => Answer::ok("image/png", icon),
            (false, "/x") => self.sealed(&r.body).map_or_else(Answer::bad, |b| Answer::ok("application/octet-stream", b)),
            _ => Answer::none(),
        }
    }

    fn sealed(&self, body: &[u8]) -> Option<Vec<u8>> {
        let key = self.state().key;
        let (nonce, plain) = crypt::open(&key, b"u", body)?;
        let (ask, bytes) = unpack(&plain)?;
        let (head, out) = self.handle(&ask, bytes, nonce)?;
        let bound = [b"d".as_slice(), &nonce].concat();
        Some(crypt::seal(&key, &bound, &pack(head, &out)))
    }

    fn handle(&self, ask: &Form, bytes: &[u8], nonce: Nonce) -> Option<(Form, Vec<u8>)> {
        let ok = || Form::default().add("ok", 1);
        if ask.get("op") == "hello" {
            let token = crypt::base64url(&crypt::random::<18>());
            let name: String = ask.get("name").chars().filter(|c| !c.is_control()).take(40).collect();
            let mut s = self.state();
            if s.closing { return None; }
            s.given.push_back((token.clone(), name));
            if s.given.len() > 8 { s.given.pop_front(); }
            return Some((ok().add("t", token).add("pc", &self.pc), Vec::new()));
        }
        if let Some(refusal) = self.admit(ask.get("t"), nonce)? { return Some((refusal, Vec::new())); }
        Some(match ask.get("op") {
            "wait" => (self.wait(ask.get("t"), ask.number("rev").unwrap_or(0)), Vec::new()),
            "put" => {
                let (size, at) = (ask.number("size")?, ask.number("at")?);
                let put = self.inbox.lock().unwrap_or_else(|e| e.into_inner()).put(&self.dir, ask.get("id"), ask.get("name"), size, at, bytes);
                (match put {
                    Put::More(n) => ok().add("at", n),
                    Put::Done(path) => { (self.say)("file", &[&path.to_string_lossy(), &self.name()]); ok().add("done", 1) }
                    Put::Again => ok().add("done", 1),
                    Put::Failed(why) => Form::default().add("fail", why),
                }, Vec::new())
            }
            "text" => {
                let text = std::str::from_utf8(bytes).ok().filter(|t| !t.is_empty() && t.len() <= MOST_TEXT && !t.contains('\0'))?;
                (self.say)("text", &[text, &self.name()]);
                (ok(), Vec::new())
            }
            "get" => match desk::read(&self.dir, ask.get("name"), ask.number("at").unwrap_or(0), PART) {
                Some((size, b)) => (ok().add("size", size), b),
                None => (Form::default().add("fail", "gone"), Vec::new()),
            },
            "bye" => {
                // a page that is only reloaded says it, too: it is away, not gone
                let mut s = self.state();
                if let Some(p) = &mut s.phone { p.left = true; }
                (ok(), Vec::new())
            }
            _ => return None,
        })
    }

    fn name(&self) -> String { self.state().phone.as_ref().map(|p| p.name.clone()).unwrap_or_default() }

    /// None: not to be answered at all. Some(Some): refused, and this is why.
    fn admit(&self, token: &str, nonce: Nonce) -> Option<Option<Form>> {
        let mut s = self.state();
        if s.closing { return None; }
        if s.phone.as_ref().is_none_or(|p| p.token != token) {
            if s.replaced.iter().any(|t| t == token) { return Some(Some(Form::default().add("fail", "elsewhere"))); }
            let Some(i) = s.given.iter().position(|g| g.0 == token) else { return Some(Some(Form::default().add("fail", "hello"))) };
            let (token, name) = s.given.remove(i)?;
            let before = s.phone.take();
            let same = before.as_ref().is_some_and(|p| p.name == name && p.here);
            if let Some(p) = before {
                s.replaced.push_back(p.token);
                if s.replaced.len() > 32 { s.replaced.pop_front(); }
                self.news.notify_all();
            }
            if !same { (self.say)("phone", &[&name]); }
            s.phone = Some(Phone { token, name, seen: Instant::now(), polls: 0, here: true, left: false, nonces: HashSet::new() });
        }
        let p = s.phone.as_mut()?;
        if !p.nonces.insert(nonce) { return None; }
        (p.seen, p.left) = (Instant::now(), false);
        if !std::mem::replace(&mut p.here, true) { (self.say)("phone", &[&p.name]); }
        Some(None)
    }

    /// Answers when there is something the phone has not seen, or nothing for a while.
    fn wait(&self, token: &str, seen: u64) -> Form {
        let until = Instant::now() + POLL;
        let mut s = self.state();
        if let Some(p) = &mut s.phone { p.polls += 1; }
        let mine = |s: &State| s.phone.as_ref().is_some_and(|p| p.token == token);
        while s.revision == seen && mine(&s) && !s.closing {
            let left = until.saturating_duration_since(Instant::now());
            if left.is_zero() { break; }
            s = self.news.wait_timeout(s, left).unwrap_or_else(|e| e.into_inner()).0;
        }
        if !mine(&s) { return Form::default().add("fail", if s.replaced.iter().any(|t| t == token) { "elsewhere" } else { "hello" }); }
        if let Some(p) = &mut s.phone {
            p.polls = p.polls.saturating_sub(1);
            if !p.left { p.seen = Instant::now(); } // this answer goes to a page that is closed
        }
        let answer = Form::default().add("ok", 1).add("rev", s.revision);
        if s.revision == seen { return answer; }
        let answer = answer.add("clip", &s.clip);
        drop(s);
        let items: Vec<String> = desk::list(&self.dir).iter().map(|i| format!("{}={}", i.size, escape(&i.name))).collect();
        answer.add("items", items.join("&"))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Arc;

    struct Rig { s: Arc<Session>, key: Key, said: Arc<Mutex<Vec<String>>>, dir: PathBuf }

    fn rig(name: &str) -> Rig {
        let dir = std::env::temp_dir().join(format!("wuyou-link-s-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        let (key, said) = (crypt::random(), Arc::new(Mutex::new(Vec::new())));
        let to = said.clone();
        let say: Say = Box::new(move |verb, args| to.lock().unwrap().push(format!("{verb} {}", args.join("|"))));
        Rig { s: Arc::new(Session::new(dir.clone(), "PC".into(), key, say)), key, said, dir }
    }

    impl Rig {
        fn raw(&self, body: Vec<u8>) -> Answer { self.s.answer(b"", b"", Request { get: false, path: "/x".into(), body }) }
        fn ask(&self, head: &str, bytes: &[u8]) -> (Form, Vec<u8>) {
            let sealed = crypt::seal(&self.key, b"u", &pack(Form::parse(head), bytes));
            let bound = [b"d".as_slice(), &sealed[..12]].concat();
            let a = self.raw(sealed);
            assert_eq!(a.status, "200 OK");
            let (_, plain) = crypt::open(&self.key, &bound, &a.body).unwrap();
            let (f, b) = unpack(&plain).unwrap();
            (f, b.to_vec())
        }
        fn hello(&self, name: &str) -> String { self.ask(&format!("op=hello&name={name}"), b"").0.get("t").to_string() }
        fn said(&self) -> Vec<String> { std::mem::take(&mut self.said.lock().unwrap()) }
    }

    #[test]
    fn a_phone_sends_and_gets() {
        let r = rig("flow");
        let t = r.hello("iPhone");
        assert!(r.said().is_empty(), "hello alone connects nobody");
        let (f, _) = r.ask(&format!("op=wait&t={t}&rev=0"), b"");
        assert_eq!((f.get("rev"), f.get("items")), ("1", ""));
        assert_eq!(r.said(), ["phone iPhone"]);
        assert_eq!(r.ask(&format!("op=text&t={t}"), "Grüße".as_bytes()).0.get("ok"), "1");
        assert_eq!(r.said(), ["text Grüße|iPhone"]);
        assert_eq!(r.ask(&format!("op=put&t={t}&id=1&name=a%20b.jpg&size=3&at=0"), b"abc").0.get("done"), "1");
        assert_eq!(r.said(), [format!("file {}|iPhone", r.dir.join("a b.jpg").display())]);
        r.s.set_clip("from the PC".into());
        let (f, _) = r.ask(&format!("op=wait&t={t}&rev=1"), b"");
        assert_eq!((f.get("clip"), f.get("items")), ("from the PC", "3=a%20b.jpg"));
        let (f, b) = r.ask(&format!("op=get&t={t}&name=a%20b.jpg&at=1"), b"");
        assert_eq!((f.get("size"), b.as_slice()), ("3", b"bc".as_slice()));
        assert_eq!(r.ask(&format!("op=get&t={t}&name=..%2Fx&at=0"), b"").0.get("fail"), "gone");
        assert_eq!(r.s.presence(), Presence::Here);
        r.ask(&format!("op=bye&t={t}"), b"");
        assert!(matches!(r.s.presence(), Presence::Away(_)));
        assert_eq!(r.said(), ["away iPhone"]);
        r.ask(&format!("op=text&t={t}"), b"x");
        assert_eq!(r.said(), ["phone iPhone", "text x|iPhone"]);
        let _ = std::fs::remove_dir_all(&r.dir);
    }

    #[test]
    fn strangers_and_echoes_are_refused() {
        let r = rig("foe");
        let t = r.hello("A");
        let sealed = crypt::seal(&r.key, b"u", &pack(Form::parse(&format!("op=text&t={t}")), b"once"));
        assert_eq!(r.raw(sealed.clone()).status, "200 OK");
        assert_eq!(r.raw(sealed).status, "400 Bad Request", "heard twice");
        assert_eq!(r.raw(crypt::seal(&crypt::random(), b"u", &pack(Form::parse("op=hello&name=x"), b""))).status, "400 Bad Request");
        assert_eq!(r.raw(vec![0; 9]).status, "400 Bad Request");
        assert_eq!(r.ask("op=text&t=made-up", b"x").0.get("fail"), "hello");
        assert_eq!(r.said(), ["phone A", "text once|A"]);
        r.s.renew(crypt::random());
        assert_eq!(r.raw(crypt::seal(&r.key, b"u", &pack(Form::parse("op=hello&name=x"), b""))).status, "400 Bad Request");
        assert_eq!(r.s.presence(), Presence::Nobody);
        let _ = std::fs::remove_dir_all(&r.dir);
    }

    #[test]
    fn the_last_phone_counts() {
        let r = rig("two");
        let a = r.hello("A");
        r.ask(&format!("op=text&t={a}"), b"x");
        let (s, key) = (r.s.clone(), r.key);
        let poll = std::thread::spawn({
            let a = a.clone();
            move || {
                let sealed = crypt::seal(&key, b"u", &pack(Form::parse(&format!("op=wait&t={a}&rev=1")), b""));
                let bound = [b"d".as_slice(), &sealed[..12]].concat();
                let body = s.answer(b"", b"", Request { get: false, path: "/x".into(), body: sealed }).body;
                unpack(&crypt::open(&key, &bound, &body).unwrap().1).unwrap().0
            }
        });
        let b = r.hello("B");
        r.ask(&format!("op=text&t={b}"), b"y");
        assert_eq!(poll.join().unwrap().get("fail"), "elsewhere", "its waiting request ends at once");
        assert_eq!(r.ask(&format!("op=text&t={a}"), b"z").0.get("fail"), "elsewhere");
        assert_eq!(r.said(), ["phone A", "text x|A", "phone B", "text y|B"]);
        let _ = std::fs::remove_dir_all(&r.dir);
    }
}
