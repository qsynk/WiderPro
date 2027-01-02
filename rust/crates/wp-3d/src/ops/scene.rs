//! Materials, lights, camera, surroundings, and setting one value by its path.

use super::{current, object_ref};
use crate::args::{Args, colour, flag, id, number, unquote};
use crate::math::*;
use crate::model::*;

fn material(m: &mut Material, a: &Args) -> Result<(), String> {
    if let Some(n) = a.get("name") {
        m.name = n.into();
    }
    if let Some(c) = a.get("color") {
        m.color = colour(c)?;
    }
    if let Some(c) = a.get("shade") {
        m.shade = if c == "auto" { None } else { Some(colour(c)?) };
    }
    if let Some(mode) = a.get("mode") {
        m.mode = match mode {
            "toon" => ShadeMode::Toon,
            "flat" => ShadeMode::Flat,
            "smooth" => ShadeMode::Smooth,
            "metal" => ShadeMode::Metal,
            "glass" => ShadeMode::Glass,
            _ => return Err(format!("mode is toon, flat, smooth, metal or glass, not {mode}")),
        };
    }
    m.alpha = a.f("alpha", m.alpha)?.clamp(0.0, 1.0);
    m.steps = a.n("steps", u32::from(m.steps))?.clamp(1, 4) as u8;
    m.soft = a.f("soft", m.soft)?.clamp(0.0, 1.0);
    m.bias = a.f("bias", m.bias)?.clamp(-1.0, 1.0);
    m.line = a.b("line", m.line)?;
    m.two_sided = a.b("two", m.two_sided)?;
    m.emit = a.b("emit", m.emit)?;
    m.picture = a.n("picture", m.picture)?;
    Ok(())
}

fn light(l: &mut Light, a: &Args) -> Result<(), String> {
    if let Some(n) = a.get("name") {
        l.name = n.into();
    }
    l.az = a.f("az", l.az)?;
    l.el = a.f("el", l.el)?.clamp(-90.0, 90.0);
    l.pos = a.v("pos", l.pos)?;
    l.range = a.f("range", l.range)?.max(0.01);
    if let Some(c) = a.get("color") {
        l.color = colour(c)?;
    }
    l.strength = a.f("strength", l.strength)?.clamp(0.0, 10.0);
    l.shadow = a.b("shadow", l.shadow)?;
    l.cone = a.f("cone", l.cone)?.clamp(0.0, 170.0);
    l.aim = a.v("aim", l.aim)?;
    let w = a.f("w", l.window[0])?.clamp(0.0, 100.0);
    l.window = [w, a.f("h", l.window[1])?.clamp(0.0, 100.0)];
    if let Some(c) = a.get("dark") {
        l.dark = if c == "auto" { None } else { Some(colour(c)?) };
    }
    Ok(())
}

/// `only=a,b`: the objects a lamp lights; `only=all`.
fn only(space: &Space, a: &Args) -> Result<Option<Vec<u32>>, String> {
    match a.get("only") {
        None => Ok(None),
        Some("all") => Ok(Some(Vec::new())),
        Some(list) => {
            list.split(',').map(|n| object_ref(space, n)).collect::<Result<_, _>>().map(Some)
        }
    }
}

fn camera(c: &mut Camera, a: &Args) -> Result<(), String> {
    c.eye = a.v("eye", c.eye)?;
    c.target = a.v("target", c.target)?;
    c.roll = a.f("roll", c.roll)?;
    c.lens = a.f("lens", c.lens)?.clamp(1.0, 2000.0);
    if let Some(v) = a.get("fov") {
        c.lens = lens_of(number(v)?);
    }
    c.ortho = a.f("ortho", c.ortho)?.max(0.0);
    if let Some(s) = a.get("shift") {
        let v = crate::args::numbers(s)?;
        let [x, y] = v[..] else { return Err("shift=x,y".into()) };
        c.shift = [x, y];
    }
    c.upright = a.b("upright", c.upright)?;
    // Looking round the target: az, el in degrees and the distance.
    if ["az", "el", "dist"].iter().any(|k| a.get(k).is_some()) {
        let d = sub(c.eye, c.target);
        let r = len(d).max(1e-3);
        let az = a.f("az", deg(atan2(d[0], d[2])))?;
        let el = a.f("el", deg(asin(d[1] / r)))?.clamp(-89.9, 89.9);
        let r = a.f("dist", r)?.max(1e-3);
        let (az, el) = (rad(az), rad(el));
        c.eye = add(c.target, [r * sin(az) * cos(el), r * sin(el), r * cos(az) * cos(el)]);
    }
    Ok(())
}

/// The focal length that sees `fov` degrees from top to bottom.
pub fn lens_of(fov: f64) -> f64 {
    12.0 / tan(rad(fov.clamp(0.5, 175.0)) * 0.5)
}

fn surroundings(e: &mut Env, a: &Args) -> Result<(), String> {
    e.sky = a.b("sky", e.sky)?;
    if let Some(c) = a.get("top") {
        e.sky_top = colour(c)?;
    }
    if let Some(c) = a.get("low") {
        e.sky_low = colour(c)?;
    }
    e.grid = a.b("grid", e.grid)?;
    e.ground_shadow = a.b("ground", e.ground_shadow)?;
    e.ambient = a.f("ambient", e.ambient)?.clamp(0.0, 1.0);
    e.shadow = a.b("shadow", e.shadow)?;
    e.shadow_soft = a.f("soft", e.shadow_soft)?.clamp(0.0, 1.0);
    e.shadow_strength = a.f("strength", e.shadow_strength)?.clamp(0.0, 1.0);
    e.ao = a.b("ao", e.ao)?;
    e.ao_strength = a.f("ao_strength", e.ao_strength)?.clamp(0.0, 1.0);
    e.ao_radius = a.f("ao_radius", e.ao_radius)?.clamp(0.001, 10.0);
    e.rim = a.f("rim", e.rim)?.clamp(0.0, 1.0);
    e.rim_width = a.f("rim_width", e.rim_width)?.clamp(0.02, 0.9);
    if let Some(c) = a.get("rim_color") {
        e.rim_color = colour(c)?;
    }
    e.disc = a.f("disc", e.disc)?.clamp(0.0, 20.0);
    e.moon = a.b("moon", e.moon)?;
    if let Some(c) = a.get("disc_color") {
        e.disc_color = colour(c)?;
    }
    Ok(())
}

fn lines(l: &mut LineStyle, a: &Args) -> Result<(), String> {
    l.on = a.b("on", l.on)?;
    l.width = a.f("width", l.width)?.clamp(0.1, 100.0);
    if let Some(c) = a.get("color") {
        l.color = colour(c)?;
    }
    l.crease = a.f("angle", l.crease)?.clamp(0.0, 180.0);
    l.silhouette = a.b("silhouette", l.silhouette)?;
    l.creases = a.b("creases", l.creases)?;
    l.border = a.b("border", l.border)?;
    l.intersect = a.b("intersect", l.intersect)?;
    l.material = a.b("material", l.material)?;
    l.thin = a.f("thin", l.thin)?.clamp(0.0, 1.0);
    l.jitter = a.f("jitter", l.jitter)?.clamp(0.0, 20.0);
    l.breaks = a.f("breaks", l.breaks)?.clamp(0.0, 1.0);
    l.hidden = a.b("hidden", l.hidden)?;
    Ok(())
}

pub fn apply(space: &mut Space, a: &Args) -> Result<(), String> {
    match a.need(0, "verb")? {
        "cam" => camera(&mut space.state.camera, a),
        "env" => surroundings(&mut space.state.env, a),
        "line" => lines(&mut space.state.env.line, a),
        "mat" => {
            let what = a.need(1, "what to do")?;
            match what {
                "+" => {
                    let mut m = Material::default();
                    if let Some(n) = a.word(2) {
                        m.name = unquote(n).into();
                    }
                    material(&mut m, a)?;
                    let id = space.new_id();
                    space.state.materials.insert(id, m);
                }
                "-" => {
                    let m = id(a.need(2, "the material")?)?;
                    if space.state.materials.len() <= 1 {
                        return Err("the last material stays".into());
                    }
                    space.state.materials.remove(&m).ok_or(format!("there is no material {m}"))?;
                    let first = space.state.materials.keys().next().copied().unwrap_or(0);
                    let users: Vec<u32> = space.state.objects.keys().copied().collect();
                    for u in users {
                        let o = space.object_mut(u)?;
                        for slot in o.slots.iter_mut().chain(std::iter::once(&mut o.mat)) {
                            if *slot == m {
                                *slot = first;
                            }
                        }
                    }
                }
                "use" => {
                    let m = material_ref(space, a.need(2, "the material")?)?;
                    assign(space, m)?;
                }
                _ => {
                    let m = material_ref(space, what)?;
                    let m = space.state.materials.get_mut(&m).ok_or("there is no such material")?;
                    material(m, a)?;
                }
            }
            Ok(())
        }
        _ => {
            let what = a.need(1, "what to do")?;
            match what {
                "+" => {
                    let kind = a.word(2).unwrap_or("sun");
                    let mut l = Light { sun: kind == "sun", ..Light::default() };
                    match kind {
                        "sun" => {}
                        "point" => l.name = "Lamp".into(),
                        "spot" => {
                            l.name = "Spot".into();
                            l.cone = 40.0;
                        }
                        "window" => {
                            l.name = "Window".into();
                            l.window = [1.2, 1.1];
                            l.range = 4.0;
                            l.color = 0xffe2a8;
                            l.az = 0.0;
                            l.el = 0.0;
                        }
                        _ => return Err(format!("a light is sun, point, spot or window: {kind}")),
                    }
                    if !l.sun {
                        l.shadow = false;
                    }
                    light(&mut l, a)?;
                    if let Some(list) = only(space, a)? {
                        l.only = list;
                    }
                    if space.state.lights.len() >= 16 {
                        return Err("too many lights".into());
                    }
                    let id = space.new_id();
                    space.state.lights.insert(id, l);
                }
                "-" => {
                    let l = id(a.need(2, "the light")?)?;
                    space.state.lights.remove(&l).ok_or(format!("there is no light {l}"))?;
                }
                _ => {
                    let l = id(what)?;
                    let chosen = only(space, a)?;
                    let l = space.state.lights.get_mut(&l).ok_or("there is no such light")?;
                    light(l, a)?;
                    if let Some(list) = chosen {
                        l.only = list;
                    }
                }
            }
            Ok(())
        }
    }
}

pub(crate) fn material_ref(space: &Space, s: &str) -> Result<u32, String> {
    let s = unquote(s);
    if let Ok(m) = s.parse::<u32>()
        && space.state.materials.contains_key(&m)
    {
        return Ok(m);
    }
    space
        .state
        .materials
        .iter()
        .find(|(_, m)| m.name == s)
        .map(|(&id, _)| id)
        .ok_or(format!("there is no material {s}"))
}

/// Gives the chosen faces, or the whole current object, a material.
fn assign(space: &mut Space, material: u32) -> Result<(), String> {
    let obj = current(space)?;
    let sel = space.state.sel.clone();
    let chosen = match space.mesh_of(obj) {
        Ok(m) => crate::edit::faces_of(m, &sel),
        Err(_) => Vec::new(),
    };
    let o = space.object_mut(obj)?;
    if !chosen.iter().any(|&c| c) || chosen.iter().all(|&c| c) {
        o.mat = material;
        o.slots.clear();
        if let Ok(m) = space.mesh_mut(obj) {
            m.fmat.fill(0);
        }
        return Ok(());
    }
    let slot = if o.mat == material {
        0
    } else if let Some(i) = o.slots.iter().position(|&s| s == material) {
        i + 1
    } else {
        if o.slots.len() >= 1000 {
            return Err("too many materials on one object".into());
        }
        o.slots.push(material);
        o.slots.len()
    };
    let m = space.mesh_mut(obj)?;
    for (f, c) in chosen.iter().enumerate() {
        if *c {
            m.fmat[f] = slot as u16;
        }
    }
    Ok(())
}

/// Sets one value, the same paths that animation uses:
/// `obj/<name>/pos/x`, `obj/<name>/rot/y`, `obj/<name>/scl/z`,
/// `obj/<name>/visible`, `obj/<name>/time`, `obj/<name>/shape/<shape>`,
/// `bone/<name>/<bone>/x` (degrees; `px` moves), `cam/eye/x`, `cam/target/y`,
/// `cam/lens`, `cam/fov`, `cam/roll`, `cam/ortho`, `cam/shift/x`,
/// `light/<id>/az|el|strength`, `light/<id>/pos/x`, `mat/<id>/alpha`.
pub fn set(space: &mut Space, path: &str, value: &str) -> Result<(), String> {
    let path = unquote(path);
    let parts: Vec<&str> = path.split('/').collect();
    let unknown = || format!("unknown value: {path}");
    let xyz = |s: &str| crate::args::axis(s).map_err(|_| unknown());
    let v = || number(value);
    match parts.as_slice() {
        ["obj", name, what @ ..] => {
            let obj = object_ref(space, name)?;
            let o = space.object_mut(obj)?;
            match what {
                ["pos", a] => o.pos[xyz(a)?] = v()?,
                ["rot", a] => o.rot[xyz(a)?] = v()?,
                ["scl", a] => o.scl[xyz(a)?] = v()?,
                ["scl"] => o.scl = [v()?; 3],
                ["visible"] => {
                    o.visible = match number(value) {
                        Ok(n) => n >= 0.5,
                        Err(_) => flag(value)?,
                    }
                }
                ["time"] => {
                    let t = v()?;
                    let first = o.clips.first().map(|c| c.name.clone());
                    match (&mut o.playing, first) {
                        (Some(p), _) => p.time = t,
                        (None, Some(name)) => {
                            o.playing = Some(Playing { name, time: t, mix: None, run: None });
                        }
                        _ => return Err(format!("{name} has no animation")),
                    }
                }
                ["shape", key] => {
                    o.shapes.insert((*key).into(), v()?.clamp(-2.0, 2.0));
                }
                _ => return Err(unknown()),
            }
        }
        ["bone", name, bone, what] => {
            let obj = object_ref(space, name)?;
            crate::rig::set_bone(space, obj, bone, what, v()?)?;
        }
        ["cam", rest @ ..] => {
            let c = &mut space.state.camera;
            match rest {
                ["eye", a] => c.eye[xyz(a)?] = v()?,
                ["target", a] => c.target[xyz(a)?] = v()?,
                ["lens"] => c.lens = v()?.clamp(1.0, 2000.0),
                ["fov"] => c.lens = lens_of(v()?),
                ["roll"] => c.roll = v()?,
                ["ortho"] => c.ortho = v()?.max(0.0),
                ["shift", "x"] => c.shift[0] = v()?,
                ["shift", "y"] => c.shift[1] = v()?,
                _ => return Err(unknown()),
            }
        }
        ["light", which, rest @ ..] => {
            let l = id(which)?;
            let l = space.state.lights.get_mut(&l).ok_or_else(unknown)?;
            match rest {
                ["az"] => l.az = v()?,
                ["el"] => l.el = v()?.clamp(-90.0, 90.0),
                ["strength"] => l.strength = v()?.clamp(0.0, 10.0),
                ["pos", a] => l.pos[xyz(a)?] = v()?,
                _ => return Err(unknown()),
            }
        }
        ["mat", which, "alpha"] => {
            let m = material_ref(space, which)?;
            let m = space.state.materials.get_mut(&m).ok_or_else(unknown)?;
            m.alpha = v()?.clamp(0.0, 1.0);
        }
        ["env", "ambient"] => space.state.env.ambient = v()?.clamp(0.0, 1.0),
        // The frame of the timeline: clips that run with it move on.
        ["frame"] => {
            let frame = v()?;
            for o in space.state.objects.values_mut() {
                if let Some(run) = o.playing.as_ref().and_then(|p| p.run)
                    && let Some(p) = &mut std::sync::Arc::make_mut(o).playing
                {
                    p.time = run.time(frame);
                }
            }
        }
        _ => return Err(unknown()),
    }
    Ok(())
}
