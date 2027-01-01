//! Every change an artist makes, as one line of text. The list is in
//! docs/3D.md. A script is applied as a whole or not at all.

mod elements;
pub mod objects;
mod scene;

use crate::args::Args;
use crate::model::Space;

pub const MAX_SCRIPT: usize = 16 << 20;

/// Applies the lines of `script`. Empty lines and lines that begin with `#`
/// are skipped. On an error nothing changes.
pub fn apply(space: &mut Space, script: &str) -> Result<(), String> {
    if script.len() > MAX_SCRIPT {
        return Err("the script is too long".into());
    }
    let mut next = space.clone();
    let mut any = false;
    for (number, line) in script.lines().enumerate() {
        let line = line.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        one(&mut next, line).map_err(|e| format!("line {}: {e}", number + 1))?;
        any = true;
    }
    if any {
        next.touch();
        *space = next;
    }
    Ok(())
}

fn one(space: &mut Space, line: &str) -> Result<(), String> {
    let a = Args::new(line);
    let verb = a.need(0, "an operation")?;
    match verb {
        "obj" | "xf" => objects::apply(space, &a)?,
        "mat" | "lt" | "cam" | "env" | "line" => scene::apply(space, &a)?,
        "set" => scene::set(space, a.need(1, "the path")?, a.need(2, "the value")?)?,
        "sel" => elements::select(space, &a)?,
        _ => elements::apply(space, &a)?,
    }
    a.finish()
}

/// A copy of the space with values set by their paths, one `path value` per
/// line (see `ops::scene::set`). Used for animation: what no longer exists is
/// passed over.
pub fn with_values(space: &Space, values: &str) -> Space {
    let mut next = space.clone();
    let mut any = false;
    for line in values.lines() {
        if let Some((path, value)) = line.trim().rsplit_once(' ') {
            any |= scene::set(&mut next, path.trim(), value).is_ok();
        }
    }
    if any {
        next.touch();
    }
    next
}

/// An object given by its number or its name.
pub fn object_ref(space: &Space, s: &str) -> Result<u32, String> {
    let s = crate::args::unquote(s);
    if let Ok(id) = s.parse::<u32>()
        && space.state.objects.contains_key(&id)
    {
        return Ok(id);
    }
    space
        .state
        .objects
        .iter()
        .find(|(_, o)| o.name == s)
        .map(|(&id, _)| id)
        .ok_or(format!("there is no object {s}"))
}

/// The current object.
pub fn current(space: &Space) -> Result<u32, String> {
    let id = space.state.sel.obj;
    space.state.objects.contains_key(&id).then_some(id).ok_or("no object is chosen".into())
}
