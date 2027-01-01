//! Modifiers: changes that stay adjustable. Each takes a mesh and gives a new
//! one.

use crate::math::*;
use crate::mesh::{Face, MAX_CORNERS, Mesh, edge};
use crate::model::Modifier;
use crate::{edit, subdiv};
use std::collections::BTreeMap;

fn room(m: &Mesh, times: usize) -> Result<(), String> {
    if m.corner.len().saturating_mul(times) > MAX_CORNERS {
        return Err("the result would be too large".into());
    }
    Ok(())
}

/// Everything but `Boolean`, which needs another object (see `eval`).
pub fn apply(m: Mesh, modifier: &Modifier) -> Result<Mesh, String> {
    Ok(match *modifier {
        Modifier::Mirror { axis, merge } => mirror(m, axis, merge)?,
        Modifier::Array { count, offset } => {
            let count = count.clamp(1, 1000);
            room(&m, count as usize)?;
            let mut out = Mesh::default();
            for i in 0..count {
                out.append(&m, &Xf::translate(mul(offset, f64::from(i))));
            }
            out
        }
        Modifier::Circle { count, axis, radius } => {
            let count = count.clamp(1, 1000);
            room(&m, count as usize)?;
            let mut around = [0.0; 3];
            around[axis.min(2)] = 1.0;
            let mut out_dir = [0.0; 3];
            out_dir[(axis.min(2) + 2) % 3] = radius;
            let mut out = Mesh::default();
            for i in 0..count {
                let turn = Xf::quat(Quat::axis(around, 360.0 * f64::from(i) / f64::from(count)));
                out.append(&m, &turn.then_of(&Xf::translate(out_dir)));
            }
            out
        }
        Modifier::Solidify { thickness } => solidify(m, thickness)?,
        Modifier::Bevel { width, segments, angle } => {
            room(&m, 4 + segments as usize * 2)?;
            let edges = m.edges();
            let limit = cos(rad(angle));
            let sharp = edges
                .list
                .iter()
                .filter(|e| {
                    e.count == 2
                        && dot(m.normal(e.f[0] as usize), m.normal(e.f[1] as usize)) < limit
                })
                .map(|e| (e.a, e.b))
                .collect();
            let mut m = m;
            // A mesh without sharp edges stays as it is.
            if width > 0.0 {
                let _ = edit::bevel(&mut m, &sharp, None, width, segments);
            }
            m
        }
        Modifier::Subdivide { levels, simple } => {
            let mut m = m;
            for _ in 0..levels.min(6) {
                m = subdiv::subdivide(&m, !simple, None)?;
            }
            m
        }
        Modifier::Boolean { .. } => m,
        Modifier::Screw { axis, angle, steps, height } => screw(&m, axis, angle, steps, height)?,
        Modifier::Decimate { ratio } => crate::decimate::decimate(m, ratio),
        Modifier::Bend { axis, angle } => deform(m, axis, Deform::Bend(angle)),
        Modifier::Twist { axis, angle } => deform(m, axis, Deform::Twist(angle)),
        Modifier::Taper { axis, factor } => deform(m, axis, Deform::Taper(factor)),
    })
}

/// A second half seen in a mirror through the object's origin.
fn mirror(mut m: Mesh, axis: usize, merge: f64) -> Result<Mesh, String> {
    room(&m, 2)?;
    let axis = axis.min(2);
    // Points near the mirror snap onto it, so the halves close.
    let on: Vec<bool> = m.pos.iter().map(|p| (p[axis].abs() as f64) <= merge).collect();
    for (p, &on) in m.pos.iter_mut().zip(&on) {
        if on {
            p[axis] = 0.0;
        }
    }
    let mut scale = [1.0; 3];
    scale[axis] = -1.0;
    let mut other = m.clone();
    // The half of a named shape mirrors too.
    other.transform(&Xf::scale(scale));
    let n = m.pos.len() as u32;
    m.append(&other, &Xf::ID);
    let mut to: Vec<u32> = (0..m.pos.len() as u32).collect();
    for (i, &on) in on.iter().enumerate() {
        if on {
            to[n as usize + i] = i as u32;
        }
    }
    // Faces that lie in the mirror would be inside the solid.
    let flat: Vec<bool> = (0..m.faces())
        .map(|f| m.verts_of(f).iter().all(|&v| m.pos[v as usize][axis] == 0.0))
        .collect();
    let faces = m.take_faces();
    for (f, face) in faces.iter().enumerate() {
        if !flat[f] {
            m.push(face);
        }
    }
    m.remap(&to);
    Ok(m)
}

/// Gives a surface a thickness.
fn solidify(m: Mesh, thickness: f64) -> Result<Mesh, String> {
    room(&m, 6)?;
    if thickness.abs() < 1e-9 {
        return Ok(m);
    }
    // The offset of each point keeps the faces round it at the same distance.
    let mut around: Vec<Vec<V3>> = vec![Vec::new(); m.pos.len()];
    for f in 0..m.faces() {
        let n = m.normal(f);
        for &v in m.verts_of(f) {
            around[v as usize].push(n);
        }
    }
    let inward: Vec<V3> = around
        .iter()
        .map(|list| {
            let mean = norm(list.iter().fold([0.0; 3], |s, &n| add(s, n)));
            let c = list.iter().map(|&n| dot(n, mean)).sum::<f64>() / list.len().max(1) as f64;
            mul(mean, -thickness / c.max(0.3))
        })
        .collect();
    let edges = m.edges();
    let mut out = m.clone();
    let base = m.pos.len() as u32;
    let mut other = m.clone();
    for (i, p) in other.pos.iter_mut().enumerate() {
        *p = f32s(add(f64s(*p), inward[i]));
    }
    other.flip_all();
    out.append(&other, &Xf::ID);
    for f in 0..m.faces() {
        let v = m.verts_of(f);
        for i in 0..v.len() {
            let (a, b) = (v[i], v[(i + 1) % v.len()]);
            if edges.find(a, b).is_some_and(|e| edges.list[e].count == 1) {
                let face = Face {
                    v: vec![b, a, a + base, b + base],
                    uv: Vec::new(),
                    mat: m.fmat[f],
                    smooth: false,
                };
                out.push(&face);
            }
        }
    }
    // A negative thickness grows outwards: then everything faces inwards.
    if thickness < 0.0 {
        out.flip_all();
    }
    Ok(out)
}

/// Turns the open edges of the mesh (a profile of edges) or its faces round an
/// axis, rising by `height` over the whole turn.
fn screw(m: &Mesh, axis: usize, angle: f64, steps: u32, height: f64) -> Result<Mesh, String> {
    let axis = axis.min(2);
    let steps = steps.clamp(1, 1000);
    // The profile: open edges, as their faces walk them.
    let edges = m.edges();
    let mut profile = Vec::new();
    for f in 0..m.faces() {
        let v = m.verts_of(f);
        for i in 0..v.len() {
            let (a, b) = (v[i], v[(i + 1) % v.len()]);
            if edges.find(a, b).is_some_and(|e| edges.list[e].count == 1) {
                profile.push((a, b, m.fmat[f]));
            }
        }
    }
    if profile.is_empty() {
        return Err("a screw needs a flat outline with open edges".into());
    }
    if profile.len().saturating_mul(steps as usize * 4) > MAX_CORNERS {
        return Err("the result would be too large".into());
    }
    let full = (angle.abs() - 360.0).abs() < 1e-6 && height.abs() < 1e-9;
    let mut around = [0.0; 3];
    around[axis] = 1.0;
    let mut out = Mesh::default();
    let mut rings: Vec<BTreeMap<u32, u32>> = Vec::new();
    for s in 0..=steps {
        if s == steps && full {
            break;
        }
        let t = f64::from(s) / f64::from(steps);
        let turn = Quat::axis(around, angle * t);
        let mut ring = BTreeMap::new();
        for &(a, b, _) in &profile {
            for v in [a, b] {
                ring.entry(v).or_insert_with(|| {
                    out.add_vert(add(turn.rotate(m.p(v)), mul(around, height * t)))
                });
            }
        }
        rings.push(ring);
    }
    for s in 0..steps as usize {
        let (lo, hi) = (&rings[s], &rings[(s + 1) % rings.len()]);
        for &(a, b, mat) in &profile {
            let (u0, u1) = (s as f32 / steps as f32, (s + 1) as f32 / steps as f32);
            out.push(&Face {
                v: vec![lo[&a], lo[&b], hi[&b], hi[&a]],
                uv: vec![vec![[u0, 0.0], [u0, 1.0], [u1, 1.0], [u1, 0.0]]],
                mat,
                smooth: true,
            });
        }
    }
    // Points on the axis were repeated in every ring.
    out.weld(1e-6, None);
    let faces = out.faces();
    let volume: f64 =
        (0..faces).map(|f| dot(out.centre(f), out.area_normal(out.verts_of(f)))).sum();
    if volume < 0.0 {
        out.flip_all();
    }
    Ok(out)
}

enum Deform {
    Bend(f64),
    Twist(f64),
    Taper(f64),
}

/// Bends, twists or narrows the mesh along an axis, over its whole length.
fn deform(mut m: Mesh, axis: usize, how: Deform) -> Mesh {
    let axis = axis.min(2);
    let (u, v) = ((axis + 1) % 3, (axis + 2) % 3);
    let Some((lo, hi)) = m.bounds() else { return m };
    let length = (hi[axis] - lo[axis]).max(1e-9);
    let mid = mul(add(lo, hi), 0.5);
    for i in 0..m.pos.len() {
        let mut p = f64s(m.pos[i]);
        let t = (p[axis] - lo[axis]) / length;
        match how {
            Deform::Twist(angle) => {
                let a = rad(angle * (t - 0.5));
                let (x, y) = (p[u] - mid[u], p[v] - mid[v]);
                p[u] = mid[u] + x * cos(a) - y * sin(a);
                p[v] = mid[v] + x * sin(a) + y * cos(a);
            }
            Deform::Taper(factor) => {
                let k = (1.0 + factor * (t - 0.5)).max(0.0);
                p[u] = mid[u] + (p[u] - mid[u]) * k;
                p[v] = mid[v] + (p[v] - mid[v]) * k;
            }
            Deform::Bend(angle) => {
                let total = rad(angle);
                if total.abs() > 1e-6 {
                    // The axis becomes a circle arc that bows towards u.
                    let r = length / total;
                    let a = total * (t - 0.5);
                    let d = r - (p[u] - mid[u]);
                    p[axis] = mid[axis] + d * sin(a);
                    p[u] = mid[u] + r - d * cos(a);
                }
            }
        }
        m.pos[i] = f32s(p);
    }
    m.marks.retain(|&(a, b), _| edge(a, b).1 < m.pos.len() as u32);
    m
}
