//! `a=1&b=x%20y`: how the phone's page and this program name what they send, and, for the lines to and from WuYou.exe,
//! the same escapes.

#[derive(Default, Debug, Clone, PartialEq)]
pub struct Form(Vec<(String, String)>);

impl Form {
    pub fn parse(s: &str) -> Form {
        Form(s.split('&').filter_map(|p| p.split_once('=')).map(|(k, v)| (unescape(k), unescape(v))).collect())
    }
    pub fn add(mut self, key: &str, value: impl ToString) -> Form {
        self.0.push((key.into(), value.to_string()));
        self
    }
    pub fn get(&self, key: &str) -> &str { self.0.iter().find(|(k, _)| k == key).map_or("", |(_, v)| v) }
    pub fn number(&self, key: &str) -> Option<u64> { self.get(key).parse().ok() }
}

impl std::fmt::Display for Form {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        for (i, (k, v)) in self.0.iter().enumerate() {
            write!(f, "{}{}={}", if i > 0 { "&" } else { "" }, escape(k), escape(v))?;
        }
        Ok(())
    }
}

pub fn escape(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || b"-_.~".contains(&b) { out.push(b as char) } else { out += &format!("%{b:02X}") }
    }
    out
}

pub fn unescape(s: &str) -> String {
    let b = s.as_bytes();
    let (mut out, mut i) = (Vec::with_capacity(b.len()), 0);
    while i < b.len() {
        let hex = (b[i] == b'%').then(|| b.get(i + 1..i + 3)).flatten().and_then(|h| std::str::from_utf8(h).ok()).and_then(|h| u8::from_str_radix(h, 16).ok());
        match hex {
            Some(c) => { out.push(c); i += 3 }
            None => { out.push(if b[i] == b'+' { b' ' } else { b[i] }); i += 1 }
        }
    }
    String::from_utf8_lossy(&out).into_owned()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn goes_there_and_back() {
        let f = Form::default().add("name", "Grüße & 100% = ok.txt").add("t", "a\tb\nc+d").add("n", 42);
        assert_eq!(Form::parse(&f.to_string()), f);
        assert_eq!(f.number("n"), Some(42));
        assert_eq!(f.get("missing"), "");
        assert_eq!(Form::parse("a=b+c&x&d=%zz%4").get("a"), "b c");
        assert_eq!(unescape("%zz%4"), "%zz%4");
    }
}
