//! One value of Atrium's settings.json (a flat object the core and the settings app write) without a JSON library.

/// Where the value of `key` starts: after the first `"key" :` that is a key, not text inside a value.
fn value<'a>(json: &'a str, key: &str) -> Option<&'a str> {
    let b = json.as_bytes();
    let (mut i, mut depth) = (0, 0);
    while i < b.len() {
        match b[i] {
            b'{' | b'[' => depth += 1,
            b'}' | b']' => depth -= 1,
            b'"' => {
                let start = i + 1;
                i = start;
                while i < b.len() && b[i] != b'"' {
                    i += if b[i] == b'\\' { 2 } else { 1 };
                }
                let rest = json.get(i + 1..)?.trim_start();
                if depth == 1 && json.get(start..i) == Some(key) {
                    if let Some(v) = rest.strip_prefix(':') {
                        return Some(v.trim_start());
                    }
                }
            }
            _ => {}
        }
        i += 1;
    }
    None
}

/// A text without escapes (all the settings read here are plain words).
pub fn text(json: &str, key: &str) -> Option<String> {
    let v = value(json, key)?.strip_prefix('"')?;
    let end = v.find('"')?;
    (!v[..end].contains('\\')).then(|| v[..end].to_string())
}

pub fn flag(json: &str, key: &str) -> Option<bool> {
    let v = value(json, key)?;
    if v.starts_with("true") { Some(true) } else if v.starts_with("false") { Some(false) } else { None }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn finds_top_level_values_only() {
        let j = r#"{ "a": "language", "pins": [{"language": "zh"}], "language" : "en", "fastSearch":false, "p": "C:\\x\"y" }"#;
        assert_eq!(text(j, "language").as_deref(), Some("en"));
        assert_eq!(flag(j, "fastSearch"), Some(false));
        assert_eq!(text(j, "p"), None);
        assert_eq!(flag(j, "missing"), None);
        assert_eq!(text("{", "language"), None);
        assert_eq!(text("{\"language\": \"zh", "language"), None);
    }
}
