//! One line of an operation: a verb, plain words and `key=value` words.

use crate::math::{V2, V3};

pub struct Args<'a> {
    pub words: Vec<&'a str>,
    keys: Vec<(&'a str, &'a str)>,
    used: std::cell::RefCell<Vec<bool>>,
}

/// Splits at blanks; "double quotes" keep blanks together.
fn tokens(line: &str) -> Vec<&str> {
    let mut out = Vec::new();
    let mut start = None;
    let mut quoted = false;
    for (i, c) in line.char_indices() {
        if c == '"' {
            quoted = !quoted;
        }
        if c.is_whitespace() && !quoted {
            if let Some(s) = start.take() {
                out.push(&line[s..i]);
            }
        } else if start.is_none() {
            start = Some(i);
        }
    }
    if let Some(s) = start {
        out.push(&line[s..]);
    }
    out
}

pub fn unquote(s: &str) -> &str {
    s.strip_prefix('"').and_then(|s| s.strip_suffix('"')).unwrap_or(s)
}

pub fn number(s: &str) -> Result<f64, String> {
    s.parse::<f64>()
        .ok()
        .filter(|v| v.is_finite() && v.abs() <= 1e9)
        .ok_or(format!("not a number: {s}"))
}

pub fn id(s: &str) -> Result<u32, String> {
    s.parse().map_err(|_| format!("not a number of a thing: {s}"))
}

pub fn colour(s: &str) -> Result<u32, String> {
    let hex = s.strip_prefix('#').unwrap_or(s);
    (hex.len() == 6)
        .then(|| u32::from_str_radix(hex, 16).ok())
        .flatten()
        .ok_or(format!("not a colour like #a0c0ff: {s}"))
}

pub fn flag(s: &str) -> Result<bool, String> {
    match s {
        "1" | "on" | "true" | "yes" => Ok(true),
        "0" | "off" | "false" | "no" => Ok(false),
        _ => Err(format!("on or off, not {s}")),
    }
}

pub fn axis(s: &str) -> Result<usize, String> {
    match s {
        "x" => Ok(0),
        "y" => Ok(1),
        "z" => Ok(2),
        _ => Err(format!("an axis is x, y or z, not {s}")),
    }
}

pub fn numbers(s: &str) -> Result<Vec<f64>, String> {
    s.split(',').filter(|p| !p.is_empty()).map(number).collect()
}

pub fn vec3(s: &str) -> Result<V3, String> {
    match numbers(s)?.as_slice() {
        [a, b, c] => Ok([*a, *b, *c]),
        _ => Err(format!("three numbers like 1,2,3: {s}")),
    }
}

pub fn points2(s: &str) -> Result<Vec<V2>, String> {
    s.split(';')
        .filter(|p| !p.is_empty())
        .map(|p| match numbers(p)?.as_slice() {
            [a, b] => Ok([*a, *b]),
            _ => Err(format!("points like 0,0;1,0;1,1: {p}")),
        })
        .collect()
}

/// "0,2-5" -> 0, 2, 3, 4, 5.
pub fn indices(s: &str) -> Result<Vec<u32>, String> {
    let mut out = Vec::new();
    for part in s.split(',').filter(|p| !p.is_empty()) {
        match part.split_once('-') {
            Some((a, b)) => {
                let (a, b) = (id(a)?, id(b)?);
                if b < a || (b - a) as usize + out.len() > 4_000_000 {
                    return Err(format!("not a range: {part}"));
                }
                out.extend(a..=b);
            }
            None => out.push(id(part)?),
        }
        if out.len() > 4_000_000 {
            return Err("too many numbers".into());
        }
    }
    Ok(out)
}

impl<'a> Args<'a> {
    pub fn new(line: &'a str) -> Args<'a> {
        let mut words = Vec::new();
        let mut keys = Vec::new();
        for t in tokens(line) {
            match t.split_once('=') {
                Some((k, v)) if !k.is_empty() && !k.starts_with('"') => keys.push((k, unquote(v))),
                _ => words.push(t),
            }
        }
        let used = std::cell::RefCell::new(vec![false; keys.len()]);
        Args { words, keys, used }
    }
    pub fn word(&self, i: usize) -> Option<&'a str> {
        self.words.get(i).copied()
    }
    pub fn need(&self, i: usize, what: &str) -> Result<&'a str, String> {
        self.word(i).ok_or(format!("{what} is missing"))
    }
    pub fn num(&self, i: usize, what: &str) -> Result<f64, String> {
        number(self.need(i, what)?)
    }
    pub fn num_or(&self, i: usize, default: f64) -> Result<f64, String> {
        self.word(i).map_or(Ok(default), number)
    }
    pub fn get(&self, key: &str) -> Option<&'a str> {
        let i = self.keys.iter().position(|k| k.0 == key)?;
        self.used.borrow_mut()[i] = true;
        Some(self.keys[i].1)
    }
    pub fn f(&self, key: &str, default: f64) -> Result<f64, String> {
        self.get(key).map_or(Ok(default), number)
    }
    pub fn n(&self, key: &str, default: u32) -> Result<u32, String> {
        Ok(self.f(key, f64::from(default))?.clamp(0.0, 1e7) as u32)
    }
    pub fn b(&self, key: &str, default: bool) -> Result<bool, String> {
        self.get(key).map_or(Ok(default), flag)
    }
    pub fn v(&self, key: &str, default: V3) -> Result<V3, String> {
        self.get(key).map_or(Ok(default), vec3)
    }
    /// Refuses keys nobody asked for, so that a typing mistake is seen.
    pub fn finish(&self) -> Result<(), String> {
        match self.used.borrow().iter().position(|u| !u) {
            Some(i) => Err(format!("unknown setting {}=", self.keys[i].0)),
            None => Ok(()),
        }
    }
}
