//! Choosing parts of a mesh and changing them; modifiers, sculpting, texture
//! coordinates, and the poses of figures.

use super::{current, object_ref};
use crate::args::{Args, axis, flag, id, indices, number, vec3};
use crate::edit::{self, Extrude};
use crate::math::*;
use crate::mesh::{Mesh, SEAM, SHARP, edge};
use crate::model::{Modifier, SelMode, Selection, Space};
use std::collections::BTreeSet;

fn edge_word(s: &str) -> Result<(u32, u32), String> {
    let (a, b) = s.split_once(':').ok_or(format!("an edge is two points like 3:4, not {s}"))?;
    Ok(edge(id(a)?, id(b)?))
}

pub fn select(space: &mut Space, a: &Args) -> Result<(), String> {
    let what = a.need(1, "what to select")?;
    if what == "obj" {
        let o = a.need(2, "the object")?;
        let obj = if o == "0" || o == "none" { 0 } else { object_ref(space, o)? };
        space.state.sel = Selection { obj, ..Selection::default() };
        return Ok(());
    }
    let obj = current(space)?;
    let mut s = space.state.sel.clone();
    let m = space.mesh_of(obj)?;
    let list = |s: &str, n: usize| -> Result<BTreeSet<u32>, String> {
        Ok(match s {
            "all" => (0..n as u32).collect(),
            "none" => BTreeSet::new(),
            _ => {
                let v = indices(s)?;
                if let Some(bad) = v.iter().find(|&&i| i as usize >= n) {
                    return Err(format!("there is no {bad} (the last is {})", n as i64 - 1));
                }
                v.into_iter().collect()
            }
        })
    };
    let everything = |s: &mut Selection, m: &Mesh| match s.mode {
        SelMode::Face => s.items = (0..m.faces() as u32).collect(),
        SelMode::Vert => s.items = (0..m.pos.len() as u32).collect(),
        SelMode::Edge => s.edges = m.edges().list.iter().map(|e| (e.a, e.b)).collect(),
    };
    match what {
        "v" | "f" => {
            let (mode, n) =
                if what == "v" { (SelMode::Vert, m.pos.len()) } else { (SelMode::Face, m.faces()) };
            let add = a.b("add", false)?;
            if s.mode != mode || !add {
                s.clear();
            }
            s.mode = mode;
            s.items.extend(list(a.need(2, "the numbers")?, n)?);
        }
        "e" => {
            if s.mode != SelMode::Edge || !a.b("add", false)? {
                s.clear();
            }
            s.mode = SelMode::Edge;
            let word = a.need(2, "the edges")?;
            if word == "all" {
                everything(&mut s, m);
            } else if word != "none" {
                let edges = m.edges();
                for part in word.split(',') {
                    let k = edge_word(part)?;
                    edges.find(k.0, k.1).ok_or(format!("there is no edge {part}"))?;
                    s.edges.insert(k);
                }
            }
        }
        "all" => everything(&mut s, m),
        "none" => s.clear(),
        "invert" => {
            let old = s.clone();
            everything(&mut s, m);
            s.items.retain(|i| !old.items.contains(i));
            s.edges.retain(|e| !old.edges.contains(e));
        }
        "mode" => {
            let to = match a.need(2, "v, e or f")? {
                "v" => SelMode::Vert,
                "e" => SelMode::Edge,
                "f" => SelMode::Face,
                o => return Err(format!("v, e or f, not {o}")),
            };
            let points = edit::verts_of(m, &s);
            let edges = edit::edges_of(m, &s);
            let faces = edit::faces_of(m, &s);
            s.clear();
            s.mode = to;
            match to {
                SelMode::Vert => {
                    s.items = (0..points.len() as u32).filter(|&i| points[i as usize]).collect();
                }
                SelMode::Edge => s.edges = edges,
                SelMode::Face => {
                    s.items = (0..faces.len() as u32).filter(|&i| faces[i as usize]).collect();
                }
            }
        }
        "loop" | "ring" => {
            let start = edge_word(a.need(2, "the edge")?)?;
            let edges = m.edges();
            edges.find(start.0, start.1).ok_or("there is no such edge")?;
            s.clear();
            s.mode = SelMode::Edge;
            if what == "loop" {
                s.edges = edit::edge_loop(m, &edges, start);
            } else {
                let (ring, _) = edit::edge_ring(m, &edges, start);
                s.edges = ring.into_iter().map(|(a, b)| edge(a, b)).collect();
            }
        }
        "less" => {
            // Points with a neighbour that is not chosen are let go.
            let points = edit::verts_of(m, &s);
            let mut edge_of_choice = vec![false; points.len()];
            for f in 0..m.faces() {
                let v = m.verts_of(f);
                if v.iter().any(|&i| !points[i as usize]) {
                    for &i in v {
                        edge_of_choice[i as usize] = true;
                    }
                }
            }
            let stays = |i: u32| points[i as usize] && !edge_of_choice[i as usize];
            let mode = s.mode;
            s.clear();
            match mode {
                SelMode::Vert => s.items = (0..points.len() as u32).filter(|&i| stays(i)).collect(),
                SelMode::Face => {
                    s.items = (0..m.faces() as u32)
                        .filter(|&f| m.verts_of(f as usize).iter().all(|&v| stays(v)))
                        .collect();
                }
                SelMode::Edge => {
                    s.edges = m
                        .edges()
                        .list
                        .iter()
                        .filter(|e| stays(e.a) && stays(e.b))
                        .map(|e| (e.a, e.b))
                        .collect();
                }
            }
        }
        "grow" | "linked" => {
            let mut points = edit::verts_of(m, &s);
            // Faces grow by those that touch the chosen ones.
            let start = points.clone();
            let touching: BTreeSet<u32> = (0..m.faces() as u32)
                .filter(|&f| m.verts_of(f as usize).iter().any(|&v| start[v as usize]))
                .collect();
            loop {
                let before = points.clone();
                for f in 0..m.faces() {
                    let v = m.verts_of(f);
                    if v.iter().any(|&i| before[i as usize]) {
                        for &i in v {
                            points[i as usize] = true;
                        }
                    }
                }
                if what == "grow" || points == before {
                    break;
                }
            }
            let mode = s.mode;
            s.clear();
            match mode {
                SelMode::Vert => {
                    s.items = (0..points.len() as u32).filter(|&i| points[i as usize]).collect();
                }
                SelMode::Face if what == "grow" => s.items = touching,
                SelMode::Face => {
                    s.items = (0..m.faces() as u32)
                        .filter(|&f| m.verts_of(f as usize).iter().all(|&v| points[v as usize]))
                        .collect();
                }
                SelMode::Edge => {
                    s.edges = m
                        .edges()
                        .list
                        .iter()
                        .filter(|e| points[e.a as usize] && points[e.b as usize])
                        .map(|e| (e.a, e.b))
                        .collect();
                }
            }
        }
        "mat" => {
            let material = id(a.need(2, "the material")?)?;
            let o = space.object(obj)?;
            s.clear();
            s.mode = SelMode::Face;
            s.items = (0..m.faces() as u32)
                .filter(|&f| o.material(m.fmat[f as usize]) == material)
                .collect();
        }
        "box" => {
            let (p, q) = (vec3(a.need(2, "a corner")?)?, vec3(a.need(3, "a corner")?)?);
            let inside = |v: V3| (0..3).all(|i| v[i] >= p[i].min(q[i]) && v[i] <= p[i].max(q[i]));
            let mode = s.mode;
            s.clear();
            match mode {
                SelMode::Vert => {
                    s.items = (0..m.pos.len() as u32).filter(|&v| inside(m.p(v))).collect();
                }
                SelMode::Face => {
                    s.items =
                        (0..m.faces() as u32).filter(|&f| inside(m.centre(f as usize))).collect();
                }
                SelMode::Edge => {
                    s.edges = m
                        .edges()
                        .list
                        .iter()
                        .filter(|e| inside(m.p(e.a)) && inside(m.p(e.b)))
                        .map(|e| (e.a, e.b))
                        .collect();
                }
            }
        }
        "facing" => {
            // Faces that look towards a direction: `sel facing 0,1,0`.
            let d = norm(match a.need(2, "the direction")? {
                "up" => [0.0, 1.0, 0.0],
                "down" => [0.0, -1.0, 0.0],
                "left" => [-1.0, 0.0, 0.0],
                "right" => [1.0, 0.0, 0.0],
                "front" => [0.0, 0.0, 1.0],
                "back" => [0.0, 0.0, -1.0],
                v => vec3(v)?,
            });
            let limit = cos(rad(a.f("angle", 30.0)?));
            s.clear();
            s.mode = SelMode::Face;
            s.items =
                (0..m.faces() as u32).filter(|&f| dot(m.normal(f as usize), d) >= limit).collect();
        }
        _ => return Err(format!("unknown: sel {what}")),
    }
    space.state.sel = s;
    Ok(())
}

/// Three numbers, as `x y z` or `x,y,z`, starting at word 1.
fn three(a: &Args, one_for_all: bool) -> Result<V3, String> {
    let first = a.need(1, "the amount")?;
    if first.contains(',') {
        return vec3(first);
    }
    if one_for_all && a.word(2).is_none() {
        return Ok([number(first)?; 3]);
    }
    Ok([number(first)?, a.num(2, "the second number")?, a.num(3, "the third number")?])
}

/// Moving, turning, sizing: of the chosen points, or of the whole object when
/// nothing is chosen.
fn move_chosen(space: &mut Space, a: &Args, verb: &str) -> Result<(), String> {
    let obj = current(space)?;
    let sel = space.state.sel.clone();
    let v = three(a, verb == "scl")?;
    let nothing = sel.items.is_empty() && sel.edges.is_empty();
    if nothing {
        let o = space.object_mut(obj)?;
        match verb {
            "mv" => o.pos = add(o.pos, v),
            "rot" => o.rot = Quat::euler(v).after(Quat::euler(o.rot)).to_euler(),
            _ => o.scl = had(o.scl, v),
        }
        return Ok(());
    }
    let radius = a.f("soft", 0.0)?;
    let m = space.mesh_of(obj)?;
    let chosen = edit::verts_of(m, &sel);
    let pivot = match a.get("about") {
        Some(p) => vec3(p)?,
        None => edit::centre(m, &chosen),
    };
    let weight = edit::falloff(m, &chosen, radius);
    let m = space.mesh_mut(obj)?;
    for (i, &w) in weight.iter().enumerate() {
        if w <= 0.0 {
            continue;
        }
        let p = m.p(i as u32);
        let q = match verb {
            "mv" => add(p, mul(v, w)),
            "rot" => add(pivot, Quat::euler(mul(v, w)).rotate(sub(p, pivot))),
            _ => add(pivot, had(sub(p, pivot), lerp([1.0; 3], v, w))),
        };
        m.set_p(i as u32, q);
    }
    Ok(())
}

fn modifier(space: &Space, kind: &str, a: &Args, from: usize) -> Result<Modifier, String> {
    let ax = |d: usize| a.get("axis").map_or(Ok(d), axis);
    Ok(match kind {
        "mir" => Modifier::Mirror {
            axis: match a.word(from) {
                Some(w) => axis(w)?,
                None => ax(0)?,
            },
            merge: a.f("merge", 0.001)?.max(0.0),
        },
        "arr" => {
            let count = match a.word(from) {
                Some(w) => id(w)?,
                None => a.n("n", 2)?,
            };
            let offset = if a.word(from + 1).is_some() {
                [a.num(from + 1, "x")?, a.num(from + 2, "y")?, a.num(from + 3, "z")?]
            } else {
                a.v("offset", [1.5, 0.0, 0.0])?
            };
            Modifier::Array { count, offset }
        }
        "circle" => {
            Modifier::Circle { count: a.n("n", 6)?, axis: ax(1)?, radius: a.f("radius", 2.0)? }
        }
        "sol" => Modifier::Solidify { thickness: a.num_or(from, a.f("t", 0.05)?)? },
        "bev" => Modifier::Bevel {
            width: a.num_or(from, a.f("w", 0.02)?)?,
            segments: a.n("segs", 1)?.clamp(1, 16),
            angle: a.f("angle", 30.0)?,
        },
        "sub" => Modifier::Subdivide {
            levels: a.num_or(from, a.f("levels", 1.0)?)?.clamp(0.0, 6.0) as u32,
            simple: a.b("simple", false)?,
        },
        "bool" => {
            let op = match a.word(from).or(a.get("op")).ok_or("bool needs +, - or &")? {
                "+" => 0,
                "-" => 1,
                "&" => 2,
                o => return Err(format!("bool is +, - or &, not {o}")),
            };
            let with = a.word(from + 1).or(a.get("with")).ok_or("bool needs an object")?;
            let with = object_ref(space, with)?;
            if with == current(space)? {
                return Err("an object cannot be combined with itself".into());
            }
            Modifier::Boolean { op, with }
        }
        "screw" => Modifier::Screw {
            axis: ax(1)?,
            angle: a.f("angle", 360.0)?.clamp(-3600.0, 3600.0),
            steps: a.n("steps", 24)?,
            height: a.f("height", 0.0)?,
        },
        "dec" => Modifier::Decimate { ratio: a.num_or(from, a.f("ratio", 0.5)?)? },
        "bend" => Modifier::Bend { axis: ax(1)?, angle: a.num_or(from, a.f("angle", 45.0)?)? },
        "twist" => Modifier::Twist { axis: ax(1)?, angle: a.num_or(from, a.f("angle", 45.0)?)? },
        "taper" => Modifier::Taper { axis: ax(1)?, factor: a.num_or(from, a.f("factor", 0.5)?)? },
        _ => return Err(format!("unknown modifier: {kind}")),
    })
}

fn add_modifier(space: &mut Space, m: Modifier) -> Result<(), String> {
    let obj = current(space)?;
    space.mesh_of(obj)?;
    let o = space.object_mut(obj)?;
    if o.mods.len() >= 16 {
        return Err("too many modifiers".into());
    }
    o.mods.push(m.clone());
    // Whatever cannot be worked out is refused now, not when drawing.
    crate::eval::modified(space, obj)?;
    // The other shape of a boolean is a tool from now on.
    if let Modifier::Boolean { with, .. } = m {
        space.object_mut(with)?.visible = false;
    }
    Ok(())
}

fn modifiers(space: &mut Space, a: &Args) -> Result<(), String> {
    let what = a.need(1, "what to do")?;
    let obj = current(space)?;
    let at = |space: &Space, w: Option<&str>| -> Result<usize, String> {
        let n = space.object(obj)?.mods.len();
        let i = w.map_or(Ok(n.saturating_sub(1) as u32), id)? as usize;
        (i < n).then_some(i).ok_or("there is no such modifier".into())
    };
    match what {
        "+" => {
            let m = modifier(space, a.need(2, "the kind")?, a, 3)?;
            add_modifier(space, m)?;
        }
        "-" => {
            let i = at(space, a.word(2))?;
            let o = space.object_mut(obj)?;
            o.mods.remove(i);
            o.mods_off =
                o.mods_off.iter().filter(|&&x| x != i).map(|&x| x - usize::from(x > i)).collect();
        }
        "on" | "off" => {
            let i = at(space, a.word(2))?;
            let o = space.object_mut(obj)?;
            if what == "off" {
                o.mods_off.insert(i);
            } else {
                o.mods_off.remove(&i);
            }
        }
        "move" => {
            let i = at(space, a.word(2))?;
            let to = at(space, Some(a.need(3, "the new place")?))?;
            let o = space.object_mut(obj)?;
            let mut list: Vec<(Modifier, bool)> =
                o.mods.drain(..).enumerate().map(|(k, m)| (m, o.mods_off.contains(&k))).collect();
            let moved = list.remove(i);
            list.insert(to, moved);
            o.mods_off = list.iter().enumerate().filter(|(_, x)| x.1).map(|(k, _)| k).collect();
            o.mods = list.into_iter().map(|x| x.0).collect();
            crate::eval::modified(space, obj)?;
        }
        "set" => {
            let i = at(space, a.word(2))?;
            let old = space.object(obj)?.mods[i].clone();
            // Settings that are not named keep their values.
            let mut line = format!("mod + {}", old.name());
            let xyz = ['x', 'y', 'z'];
            let kept = match old {
                Modifier::Mirror { axis, merge } => format!("axis={} merge={merge}", xyz[axis]),
                Modifier::Array { count, offset: [x, y, z] } => {
                    format!("n={count} offset={x},{y},{z}")
                }
                Modifier::Circle { count, axis, radius } => {
                    format!("n={count} axis={} radius={radius}", xyz[axis])
                }
                Modifier::Solidify { thickness } => format!("t={thickness}"),
                Modifier::Bevel { width, segments, angle } => {
                    format!("w={width} segs={segments} angle={angle}")
                }
                Modifier::Subdivide { levels, simple } => {
                    format!("levels={levels} simple={}", u8::from(simple))
                }
                Modifier::Boolean { op, with } => {
                    format!("op={} with={with}", ["+", "-", "&"][usize::from(op.min(2))])
                }
                Modifier::Screw { axis, angle, steps, height } => {
                    format!("axis={} angle={angle} steps={steps} height={height}", xyz[axis])
                }
                Modifier::Decimate { ratio } => format!("ratio={ratio}"),
                Modifier::Bend { axis, angle } | Modifier::Twist { axis, angle } => {
                    format!("axis={} angle={angle}", xyz[axis])
                }
                Modifier::Taper { axis, factor } => format!("axis={} factor={factor}", xyz[axis]),
            };
            let given: Vec<&str> = a.words.iter().skip(3).copied().collect();
            if !given.is_empty() {
                return Err("use key=value to change a modifier".into());
            }
            for pair in kept.split(' ') {
                let (k, v) = pair.split_once('=').unwrap_or((pair, ""));
                line.push_str(&format!(" {k}={}", a.get(k).unwrap_or(v)));
            }
            let merged = Args::new(&line);
            let new = modifier(space, old.name(), &merged, 3)?;
            merged.finish()?;
            space.object_mut(obj)?.mods[i] = new;
            crate::eval::modified(space, obj)?;
        }
        "apply" => {
            let upto = match a.word(2) {
                Some("all") | None => space.object(obj)?.mods.len(),
                w => at(space, w)? + 1,
            };
            let mut o = space.object(obj)?.clone();
            let rest = o.mods.split_off(upto);
            let rest_off: BTreeSet<usize> =
                o.mods_off.iter().filter(|&&x| x >= upto).map(|&x| x - upto).collect();
            let off = o.mods_off.iter().copied().filter(|&x| x < upto).collect();
            let shown = space.object_mut(obj)?;
            shown.mods = o.mods;
            shown.mods_off = off;
            let eval = crate::eval::evaluated(space, obj)?;
            let m = space.add_mesh((*eval.mesh).clone());
            let o = space.object_mut(obj)?;
            o.mesh = m;
            o.mat = eval.mats[0];
            o.slots = eval.mats[1..].to_vec();
            o.mods = rest;
            o.mods_off = rest_off;
            space.drop_unused_meshes();
            space.state.sel.clear();
        }
        _ => return Err(format!("unknown: mod {what}")),
    }
    Ok(())
}

fn sculpt(space: &mut Space, a: &Args) -> Result<(), String> {
    use crate::sculpt::{Brush, Dab};
    let obj = current(space)?;
    let brush = match a.need(1, "the brush")? {
        "draw" => Brush::Draw,
        "smooth" => Brush::Smooth,
        "grab" => Brush::Grab,
        "inflate" => Brush::Inflate,
        "pinch" => Brush::Pinch,
        "flatten" => Brush::Flatten,
        o => return Err(format!("unknown brush: {o}")),
    };
    let dab = Dab {
        brush,
        at: vec3(a.get("at").ok_or("sculpting needs at=x,y,z")?)?,
        radius: a.f("r", 0.2)?.max(1e-4),
        strength: a.f("s", 0.5)?.clamp(-4.0, 4.0),
        pull: a.v("by", [0.0; 3])?,
        mirror: a.get("mirror").map(axis).transpose()?,
    };
    crate::sculpt::dab(space.mesh_mut(obj)?, &dab);
    Ok(())
}

fn texture(space: &mut Space, a: &Args) -> Result<(), String> {
    use crate::uv::Projection;
    let obj = current(space)?;
    let sel = space.state.sel.clone();
    let chosen = edit::faces_of(space.mesh_of(obj)?, &sel);
    let what = a.need(1, "the way")?;
    let angle = a.f("angle", 60.0)?;
    let ax = a.get("axis").map_or(Ok(2), axis)?;
    let m = space.mesh_mut(obj)?;
    match what {
        "box" => crate::uv::project(m, &chosen, Projection::Box),
        "cyl" => crate::uv::project(m, &chosen, Projection::Cylinder),
        "sph" => crate::uv::project(m, &chosen, Projection::Sphere),
        "plane" => crate::uv::project(m, &chosen, Projection::Plane(ax)),
        "unwrap" => {
            crate::uv::unwrap(m, angle);
        }
        _ => return Err(format!("unknown: uv {what}")),
    }
    Ok(())
}

pub fn apply(space: &mut Space, a: &Args) -> Result<(), String> {
    let verb = a.need(0, "an operation")?;
    match verb {
        "mv" | "rot" | "scl" => return move_chosen(space, a, verb),
        "mod" => return modifiers(space, a),
        "mir" | "arr" | "sol" | "bool" => {
            let m = modifier(space, verb, a, 1)?;
            return add_modifier(space, m);
        }
        "sculpt" => return sculpt(space, a),
        "uv" => return texture(space, a),
        "pose" | "ik" | "grab" | "aim" | "spin" | "finger" | "hand" | "clip" | "shape" | "expr"
        | "figure" => {
            return crate::rig::apply(space, a);
        }
        _ => {}
    }
    let obj = current(space)?;
    let mut sel = space.state.sel.clone();
    let mesh = space.mesh_of(obj)?;
    let faces = edit::faces_of(mesh, &sel);
    let points = edit::verts_of(mesh, &sel);
    let edges = edit::edges_of(mesh, &sel);
    let nothing = sel.items.is_empty() && sel.edges.is_empty();
    // A copy to work on, put back only when the operation went well.
    let mut m = mesh.clone();
    let choose_faces = |sel: &mut Selection, f: Vec<u32>| {
        sel.clear();
        sel.mode = SelMode::Face;
        sel.items = f.into_iter().collect();
    };
    let choose_edges = |sel: &mut Selection, e: BTreeSet<(u32, u32)>| {
        sel.clear();
        sel.mode = SelMode::Edge;
        sel.edges = e;
    };
    // Faces keep their numbers, so the choice stays; point numbers may not.
    match verb {
        "ext" => {
            let how = match a.get("mode").unwrap_or("region") {
                "region" => Extrude::Region,
                "each" => Extrude::Each,
                "normals" => Extrude::Normals,
                o => return Err(format!("mode is region, each or normals, not {o}")),
            };
            edit::extrude(&mut m, &faces, a.num(1, "the distance")?, how)?;
        }
        "ins" => {
            edit::inset(
                &mut m,
                &faces,
                a.num(1, "the width")?,
                a.f("d", 0.0)?,
                a.b("each", false)?,
            )?;
        }
        "bev" => {
            let width = a.num(1, "the width")?;
            let segs = a.num_or(2, 1.0)? as u32;
            let only_points = a.b("verts", false)?;
            let chosen = if nothing && !only_points {
                m.edges().list.iter().map(|e| (e.a, e.b)).collect()
            } else {
                edges.clone()
            };
            if only_points {
                edit::bevel(&mut m, &BTreeSet::new(), Some(&points), width, segs)?;
            } else {
                edit::bevel(&mut m, &chosen, None, width, segs)?;
            }
            sel.clear();
        }
        "cut" => {
            let start = match a.get("edge") {
                Some(e) => edge_word(e)?,
                None => *edges.iter().next().ok_or("choose an edge, or give edge=a:b")?,
            };
            let made = edit::loop_cut(&mut m, start, a.num_or(1, 1.0)? as u32, a.f("slide", 0.0)?)?;
            choose_edges(&mut sel, made);
        }
        "knife" => {
            let p = vec3(a.need(1, "the first point")?)?;
            let q = vec3(a.need(2, "the second point")?)?;
            let toward = a.v("toward", [0.0, 0.0, 1.0])?;
            let normal = cross(sub(q, p), toward);
            if len(normal) < 1e-9 {
                return Err("the line runs along the view: give toward=x,y,z".into());
            }
            let chosen = if nothing { vec![false; faces.len()] } else { faces.clone() };
            let made = edit::cut_by_plane(&mut m, &chosen, p, normal);
            choose_edges(&mut sel, made);
        }
        "bridge" => {
            edit::bridge(&mut m, &sel)?;
            sel.clear();
        }
        "fill" => {
            let chosen = if nothing {
                m.edges().list.iter().map(|e| (e.a, e.b)).collect()
            } else {
                edges.clone()
            };
            let n = edit::fill(&mut m, &chosen)?;
            choose_faces(&mut sel, (m.faces() - n..m.faces()).map(|f| f as u32).collect());
        }
        "merge" => {
            match a.word(1) {
                Some(d) if d != "center" => {
                    let only = if nothing { None } else { Some(points.as_slice()) };
                    m.weld(number(d)?.max(0.0), only);
                }
                _ => edit::merge_centre(&mut m, &points)?,
            }
            sel.clear();
        }
        "diss" => match sel.mode {
            SelMode::Face => {
                let new = edit::dissolve_faces(&mut m, &faces);
                choose_faces(&mut sel, new);
            }
            SelMode::Edge => {
                edit::dissolve_edges(&mut m, &edges);
                sel.clear();
            }
            SelMode::Vert => {
                edit::dissolve_verts(&mut m, &points);
                sel.clear();
            }
        },
        "del" => {
            if nothing {
                return Err("choose what to delete".into());
            }
            let gone: Vec<bool> = match sel.mode {
                SelMode::Face => faces.clone(),
                SelMode::Vert => (0..m.faces())
                    .map(|f| m.verts_of(f).iter().any(|&v| points[v as usize]))
                    .collect(),
                SelMode::Edge => (0..m.faces())
                    .map(|f| {
                        let v = m.verts_of(f);
                        (0..v.len()).any(|i| edges.contains(&edge(v[i], v[(i + 1) % v.len()])))
                    })
                    .collect(),
            };
            edit::delete_faces(&mut m, &gone);
            sel.clear();
        }
        "split" => edit::split(&mut m, &faces),
        "flip" => edit::flip(&mut m, &faces),
        "sub" => {
            let levels = a.num_or(1, 1.0)?.clamp(0.0, 6.0) as u32;
            let smooth = a.b("smooth", false)?;
            let mut chosen = (!nothing).then(|| faces.clone());
            for _ in 0..levels {
                m = crate::subdiv::subdivide(&m, smooth, chosen.as_deref())?;
                chosen = None;
            }
            sel.clear();
        }
        "smooth" => {
            let weight: Vec<f64> =
                points.iter().map(|&p| if p || nothing { 1.0 } else { 0.0 }).collect();
            edit::smooth(&mut m, &weight, a.num_or(1, 0.5)?, a.num_or(2, 1.0)? as u32);
        }
        "connect" => {
            let made = edit::connect(&mut m, &points)?;
            choose_edges(&mut sel, made);
        }
        "mark" => {
            let bit = match a.need(1, "sharp, seam or clear")? {
                "sharp" => Some(SHARP),
                "seam" => Some(SEAM),
                "clear" => None,
                o => return Err(format!("sharp, seam or clear, not {o}")),
            };
            edit::mark(&mut m, &edges, bit);
        }
        "shade" => {
            let smooth = match a.need(1, "smooth or flat")? {
                "smooth" => true,
                "flat" => false,
                o => flag(o)?,
            };
            for (f, s) in m.fsmooth.iter_mut().enumerate() {
                if nothing || faces[f] {
                    *s = smooth;
                }
            }
        }
        _ => return Err(format!("unknown operation: {verb}")),
    }
    m.check()?;
    edit::clamp_selection(&m, &mut sel);
    *space.mesh_mut(obj)? = m;
    space.state.sel = sel;
    Ok(())
}
