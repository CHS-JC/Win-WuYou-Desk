//! WuYouLink.exe: a phone and WuYou's WorkDesk. Started by WuYou.exe only while it is needed (core: shell/phone_link.h).
//!
//! By Wi-Fi: after "Connect a phone", a page for the phone's own browser, at an address only the code on the screen tells
//! (http.rs, session.rs, page.html). No app, no account, nothing leaves the network. It ends when no phone came or the
//! phone has been gone for a while.
//! By cable: while a phone is plugged in and lets Windows see its files, what its camera adds is copied over (usb.rs).
//!
//! WuYou.exe and this program talk in lines over stdin and stdout, a word and its values, tabs between them, the values
//! escaped as in an address (form.rs). When stdin ends, so does this.
//!   in:  lan on|off, usb on|off, renew, changed, clip TEXT
//!   out: ready URL SIDE MODULES, phone NAME, away NAME, gone, text TEXT NAME, file PATH NAME, usb NAME, locked NAME, usbgone NAME, fail CODE, log TEXT
#![cfg_attr(windows, windows_subsystem = "windows")]

mod crypt;
mod desk;
mod form;
mod http;
mod net;
mod session;
mod usb;

use session::{Presence, Session};
use std::{io::{BufRead, Write}, net::{Ipv4Addr, SocketAddr}, path::PathBuf, sync::{Arc, atomic::{AtomicBool, Ordering::SeqCst}, mpsc::{self, RecvTimeoutError}}, time::{Duration, Instant}};

const PAGE: &str = include_str!("page.html");
const ICON: &[u8] = include_bytes!("../../../assets/wuyou-256.png");
const NOBODY_CAME: Duration = Duration::from_secs(5 * 60);
const LONG_GONE: Duration = Duration::from_secs(15 * 60);
const LOOK: Duration = Duration::from_secs(3);

fn say(verb: &str, args: &[&str]) {
    let line = args.iter().fold(verb.to_string(), |l, a| l + "\t" + &form::escape(a));
    let mut out = std::io::stdout().lock();
    let _ = writeln!(out, "{line}").and_then(|_| out.flush());
}

/// The server on one address, as long as it is that of the PC.
struct Server { ip: Ipv4Addr, at: SocketAddr, stop: Arc<AtomicBool>, since: Instant }

impl Server {
    fn start(session: &Arc<Session>) -> Result<Server, &'static str> {
        let ip = net::address().ok_or("network")?;
        let listener = net::listen(ip).ok_or("port")?;
        let at = listener.local_addr().map_err(|_| "port")?;
        let stop = Arc::new(AtomicBool::new(false));
        session.close(false);
        std::thread::spawn({
            let (stop, session) = (stop.clone(), session.clone());
            move || http::serve(listener, stop, Arc::new(move |r| session.answer(PAGE.as_bytes(), ICON, r)))
        });
        Ok(Server { ip, at, stop, since: Instant::now() })
    }

    fn show_code(&self, key: &crypt::Key) {
        let url = format!("http://{}/#{}", self.at, crypt::base64url(key));
        let Ok(qr) = qrcodegen::QrCode::encode_text(&url, qrcodegen::QrCodeEcc::Medium) else { return say("fail", &["code"]) };
        let n = qr.size();
        let modules: String = (0..n * n).map(|i| if qr.get_module(i % n, i / n) { '1' } else { '0' }).collect();
        say("ready", &[&url, &n.to_string(), &modules]);
    }

    fn stop(self, session: &Session) {
        self.stop.store(true, SeqCst);
        session.close(true);
        http::wake(self.at);
    }
}

fn main() {
    let (send, orders) = mpsc::channel::<Vec<String>>();
    std::thread::spawn(move || {
        for line in std::io::stdin().lock().lines() {
            let Ok(line) = line else { return };
            if send.send(line.split('\t').map(form::unescape).collect()).is_err() { return; }
        }
    });
    // as in the other programs (common: wuyou_dir), and where WuYou.exe keeps WorkDesk
    let home = std::env::var_os("WUYOU_DATA_DIR").map(PathBuf::from).unwrap_or_else(|| PathBuf::from(std::env::var_os("LOCALAPPDATA").unwrap_or_default()).join("WuYou"));
    let (folder, key_file) = (home.join("WorkDesk"), home.join("link.key"));
    let mut key = crypt::load_key(&key_file);
    let pc = std::env::var("COMPUTERNAME").unwrap_or_else(|_| "PC".into());
    let session = Arc::new(Session::new(folder.clone(), pc, key, Box::new(say)));
    let (mut server, mut usb): (Option<Server>, Option<usb::Watch>) = (None, None);
    let mut begun = false;
    loop {
        match orders.recv_timeout(if server.is_some() || usb.is_some() { LOOK } else { Duration::from_secs(3600) }) {
            Err(RecvTimeoutError::Disconnected) => break,
            Err(RecvTimeoutError::Timeout) => {}
            Ok(order) => {
                let value = order.get(1).map_or("", String::as_str);
                match (order[0].as_str(), value) {
                    ("lan", "on") if server.is_none() => match Server::start(&session) {
                        Ok(s) => { s.show_code(&key); server = Some(s); }
                        Err(why) => say("fail", &[why]),
                    },
                    ("lan", "off") => if let Some(s) = server.take() { s.stop(&session); say("gone", &[]) },
                    ("renew", _) => {
                        key = crypt::new_key(&key_file);
                        session.renew(key);
                        if let Some(s) = &mut server { s.since = Instant::now(); s.show_code(&key) }
                    }
                    ("usb", "on") if usb.is_none() => usb = Some(usb::Watch::start(folder.clone())),
                    ("usb", "off") => usb = None,
                    ("changed", _) => session.changed(),
                    ("clip", text) => session.set_clip(text.to_string()),
                    _ => {}
                }
                begun |= matches!(order[0].as_str(), "lan" | "usb");
            }
        }
        if let Some(s) = &server {
            let over = match session.presence() {
                Presence::Nobody => s.since.elapsed() > NOBODY_CAME,
                Presence::Away(t) => t > LONG_GONE,
                Presence::Here => false,
            };
            if over {
                if let Some(s) = server.take() { s.stop(&session); }
                say("gone", &[]);
            } else if net::address().is_some_and(|a| a != s.ip) {
                // another network, or a new address in this one: the old one reaches nobody
                if let Some(s) = server.take() { s.stop(&session); }
                match Server::start(&session) {
                    Ok(s) => { s.show_code(&key); server = Some(s); }
                    Err(why) => say("fail", &[why]),
                }
            }
        }
        if usb.as_ref().is_some_and(usb::Watch::over) { usb = None; }
        if begun && server.is_none() && usb.is_none() { break; }
    }
    if let Some(s) = server { s.stop(&session); }
}
