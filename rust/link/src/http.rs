//! Just enough of HTTP/1.1 for one page and its requests. Everything of weight is sealed (crypt.rs), so a stranger in the
//! network gets the page, which holds nothing, and "400" for the rest.
use std::{io::{BufRead, BufReader, Read, Write}, net::{TcpListener, TcpStream}, sync::{Arc, atomic::{AtomicBool, AtomicUsize, Ordering::SeqCst}}, time::Duration};

const HEAD: u64 = 16 << 10;
pub const BODY: usize = 4 << 20;
const CALLERS: usize = 24; // at once

pub struct Request { pub get: bool, pub path: String, pub body: Vec<u8> }
pub struct Answer { pub status: &'static str, pub kind: &'static str, pub body: Vec<u8> }

impl Answer {
    pub fn ok(kind: &'static str, body: impl Into<Vec<u8>>) -> Answer { Answer { status: "200 OK", kind, body: body.into() } }
    pub fn bad() -> Answer { Answer { status: "400 Bad Request", kind: "text/plain", body: Vec::new() } }
    pub fn none() -> Answer { Answer { status: "404 Not Found", kind: "text/plain", body: Vec::new() } }
}

/// Takes calls until `stop`; the one who sets it then calls once more, so the listener wakes (`wake`).
pub fn serve(listener: TcpListener, stop: Arc<AtomicBool>, answer: Arc<dyn Fn(Request) -> Answer + Send + Sync>) {
    let callers = Arc::new(AtomicUsize::new(0));
    for stream in listener.incoming() {
        if stop.load(SeqCst) { return; }
        let Ok(stream) = stream else { std::thread::sleep(Duration::from_millis(50)); continue };
        if callers.load(SeqCst) >= CALLERS { continue; }
        callers.fetch_add(1, SeqCst);
        let (answer, callers, stop) = (answer.clone(), callers.clone(), stop.clone());
        let begun = std::thread::Builder::new().stack_size(256 << 10).spawn({
            let callers = callers.clone();
            move || {
                let _ = converse(stream, &stop, &*answer);
                callers.fetch_sub(1, SeqCst);
            }
        });
        if begun.is_err() { callers.fetch_sub(1, SeqCst); }
    }
}

pub fn wake(at: std::net::SocketAddr) { let _ = TcpStream::connect_timeout(&at, Duration::from_millis(500)); }

fn converse(stream: TcpStream, stop: &AtomicBool, answer: &dyn Fn(Request) -> Answer) -> std::io::Result<()> {
    stream.set_read_timeout(Some(Duration::from_secs(30)))?;
    stream.set_write_timeout(Some(Duration::from_secs(30)))?;
    stream.set_nodelay(true)?;
    let mut out = stream.try_clone()?;
    let mut input = BufReader::new(stream);
    while !stop.load(SeqCst) {
        let Some(request) = read_request(&mut input)? else { return Ok(()) };
        let a = answer(request);
        let head = format!(
            "HTTP/1.1 {}\r\nContent-Type: {}\r\nContent-Length: {}\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n\
             Referrer-Policy: no-referrer\r\nContent-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; \
             img-src 'self' blob: data:; media-src blob:; connect-src 'self'; form-action 'none'; base-uri 'none'\r\n\r\n",
            a.status, a.kind, a.body.len());
        out.write_all(head.as_bytes())?;
        out.write_all(&a.body)?;
        out.flush()?;
        if a.status.starts_with('4') { return Ok(()); }
    }
    Ok(())
}

/// None: the other side closed, or sent what is no request.
fn read_request(input: &mut impl BufRead) -> std::io::Result<Option<Request>> {
    let mut head = input.take(HEAD);
    let mut line = String::new();
    if head.read_line(&mut line)? == 0 { return Ok(None); }
    let mut words = line.split_whitespace();
    let (Some(method), Some(path)) = (words.next(), words.next()) else { return Ok(None) };
    let (get, path) = (method == "GET", path.split('?').next().unwrap_or("").to_string());
    if !get && method != "POST" { return Ok(None); }
    let mut length = 0;
    loop {
        line.clear();
        if head.read_line(&mut line)? == 0 || !line.ends_with('\n') { return Ok(None); }
        let l = line.trim_end();
        if l.is_empty() { break; }
        if let Some((k, v)) = l.split_once(':') {
            if k.eq_ignore_ascii_case("content-length") {
                let Ok(n) = v.trim().parse() else { return Ok(None) };
                length = n;
            } else if k.eq_ignore_ascii_case("transfer-encoding") {
                return Ok(None);
            }
        }
    }
    if length > BODY { return Ok(None); }
    let mut body = vec![0; length];
    input.read_exact(&mut body)?;
    Ok(Some(Request { get, path, body }))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn read(s: &str) -> Option<Request> { read_request(&mut s.as_bytes()).ok().flatten() }

    #[test]
    fn reads_what_a_browser_sends() {
        let r = read("POST /x?y HTTP/1.1\r\nHost: a\r\ncontent-length: 3\r\n\r\nabcd").unwrap();
        assert!(!r.get && r.path == "/x" && r.body == b"abc");
        assert!(read("GET / HTTP/1.1\r\n\r\n").unwrap().get);
    }

    #[test]
    fn refuses_the_rest() {
        assert!(read("").is_none());
        assert!(read("PUT / HTTP/1.1\r\n\r\n").is_none());
        assert!(read("POST / HTTP/1.1\r\nContent-Length: 99999999999\r\n\r\n").is_none());
        assert!(read("POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n").is_none());
        assert!(read("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n").is_none());
        assert!(read("POST / HTTP/1.1\r\nContent-Length: 9\r\n\r\nabc").is_none());
        assert!(read(&format!("GET / HTTP/1.1\r\nA: {}\r\n\r\n", "x".repeat(20000))).is_none());
    }
}
