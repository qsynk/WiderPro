//! Changes to chosen faces, edges and points of a mesh.

use crate::math::*;
use crate::mesh::{Edges, Face, Mesh, edge};
use crate::model::{SelMode, Selection};
use std::collections::{BTreeMap, BTreeSet};

pub type EdgeSet = BTreeSet<(u32, u32)>;

/// The chosen faces: those chosen, or those whose corners all are.
pub fn faces_of(m: &Mesh, s: &Selection) -> Vec<bool> {
    let n = m.faces();
    match s.mode {
        SelMode::Face => (0..n).map(|f| s.items.contains(&(f as u32))).collect(),
        SelMode::Vert => {
            (0..n).map(|f| m.verts_of(f).iter().all(|v| s.items.contains(v))).collect()
        }
        SelMode::Edge => (0..n)
            .map(|f| {
                let v = m.verts_of(f);
                (0..v.len()).all(|i| s.edges.contains(&edge(v[i], v[(i + 1) % v.len()])))
            })
            .collect(),
    }
}

pub fn verts_of(m: &Mesh, s: &Selection) -> Vec<bool> {
    let mut out = vec![false; m.pos.len()];
    match s.mode {
        SelMode::Vert => {
            for &v in &s.items {
                if let Some(x) = out.get_mut(v as usize) {
                    *x = true;
                }
            }
        }
        SelMode::Edge => {
            for &(a, b) in &s.edges {
                for v in [a, b] {
                    if let Some(x) = out.get_mut(v as usize) {
                        *x = true;
                    }
                }
            }
        }
        SelMode::Face => {
            for &f in &s.items {
                if (f as usize) < m.faces() {
                    for &v in m.verts_of(f as usize) {
                        out[v as usize] = true;
                    }
                }
            }
        }
    }
    out
}

pub fn edges_of(m: &Mesh, s: &Selection) -> EdgeSet {
    match s.mode {
        SelMode::Edge => s.edges.clone(),
        SelMode::Vert => {
            let v = verts_of(m, s);
            m.edges()
                .list
                .iter()
                .filter(|e| v[e.a as usize] && v[e.b as usize])
                .map(|e| (e.a, e.b))
                .collect()
        }
        SelMode::Face => {
            let mut out = EdgeSet::new();
            for &f in &s.items {
                if (f as usize) < m.faces() {
                    let v = m.verts_of(f as usize);
                    for i in 0..v.len() {
                        out.insert(edge(v[i], v[(i + 1) % v.len()]));
                    }
                }
            }
            out
        }
    }
}

/// Keeps a selection inside the mesh after it changed.
pub fn clamp_selection(m: &Mesh, s: &mut Selection) {
    let (f, v) = (m.faces() as u32, m.pos.len() as u32);
    match s.mode {
        SelMode::Face => s.items.retain(|&i| i < f),
        SelMode::Vert => s.items.retain(|&i| i < v),
        SelMode::Edge => s.edges.retain(|&(a, b)| a < v && b < v),
    }
}

/// How strongly each point follows a move: 1 for chosen points, falling off
/// smoothly to nothing at `radius` from the nearest one.
pub fn falloff(m: &Mesh, chosen: &[bool], radius: f64) -> Vec<f64> {
    let mut w: Vec<f64> = chosen.iter().map(|&c| if c { 1.0 } else { 0.0 }).collect();
    if radius <= 0.0 {
        return w;
    }
    let cell = radius;
    let key = |p: V3| p.map(|v| (v / cell).floor() as i64);
    let mut grid: BTreeMap<[i64; 3], Vec<V3>> = BTreeMap::new();
    for (i, &c) in chosen.iter().enumerate() {
        if c {
            let p = m.p(i as u32);
            grid.entry(key(p)).or_default().push(p);
        }
    }
    for (i, w) in w.iter_mut().enumerate() {
        if chosen[i] {
            continue;
        }
        let p = m.p(i as u32);
        let k = key(p);
        let mut near = f64::MAX;
        for x in -1..=1 {
            for y in -1..=1 {
                for z in -1..=1 {
                    let n = [k[0] + x, k[1] + y, k[2] + z];
                    for &q in grid.get(&n).into_iter().flatten() {
                        near = near.min(dist(p, q));
                    }
                }
            }
        }
        if near < radius {
            let t = 1.0 - near / radius;
            *w = t * t * (3.0 - 2.0 * t);
        }
    }
    w
}

/// The middle of the chosen points.
pub fn centre(m: &Mesh, chosen: &[bool]) -> V3 {
    let pts = chosen.iter().enumerate().filter(|c| *c.1).map(|c| m.p(c.0 as u32));
    crate::mesh::bounds(pts).map_or([0.0; 3], |(lo, hi)| mul(add(lo, hi), 0.5))
}

/// Borders of a set of faces: directed edges with the face on their left.
fn region_border(m: &Mesh, chosen: &[bool]) -> Vec<(u32, u32, usize)> {
    let mut inside: BTreeMap<(u32, u32), u32> = BTreeMap::new();
    for f in (0..m.faces()).filter(|&f| chosen[f]) {
        let v = m.verts_of(f);
        for i in 0..v.len() {
            *inside.entry(edge(v[i], v[(i + 1) % v.len()])).or_default() += 1;
        }
    }
    let mut out = Vec::new();
    for f in (0..m.faces()).filter(|&f| chosen[f]) {
        let v = m.verts_of(f);
        for i in 0..v.len() {
            let (a, b) = (v[i], v[(i + 1) % v.len()]);
            if inside[&edge(a, b)] == 1 {
                out.push((a, b, f));
            }
        }
    }
    out
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Extrude {
    Region,
    Each,
    Normals,
}

fn side_face(m: &Mesh, f: usize, a: u32, b: u32, na: u32, nb: u32) -> Face {
    Face {
        v: vec![a, b, nb, na],
        uv: m.uvs.iter().map(|_| vec![[0.0, 0.0], [1.0, 0.0], [1.0, 1.0], [0.0, 1.0]]).collect(),
        mat: m.fmat[f],
        smooth: m.fsmooth[f],
    }
}

/// Lifts faces by `distance`, closing the sides. Returns nothing new: the
/// chosen faces keep their numbers.
pub fn extrude(m: &mut Mesh, chosen: &[bool], distance: f64, how: Extrude) -> Result<(), String> {
    if !chosen.iter().any(|&c| c) {
        return Err("choose faces to extrude".into());
    }
    if how == Extrude::Each {
        let count = m.faces();
        let mut faces = m.take_faces();
        let original = faces.clone();
        for f in (0..count).filter(|&f| chosen[f]) {
            m.push(&original[f]);
            let n = m.normal(m.faces() - 1);
            m.clear_faces();
            let old = original[f].v.clone();
            let new: Vec<u32> = old
                .iter()
                .map(|&v| {
                    let d = m.duplicate(v);
                    m.set_p(d, add(m.p(v), mul(n, distance)));
                    d
                })
                .collect();
            faces[f].v = new.clone();
            for i in 0..old.len() {
                let j = (i + 1) % old.len();
                faces.push(Face {
                    v: vec![old[i], old[j], new[j], new[i]],
                    uv: Vec::new(),
                    mat: original[f].mat,
                    smooth: original[f].smooth,
                });
            }
        }
        m.set_faces(&faces);
        return Ok(());
    }
    let border = region_border(m, chosen);
    let mut used = BTreeSet::new();
    let mut normal_sum = [0.0; 3];
    let mut per_vert: BTreeMap<u32, Vec<V3>> = BTreeMap::new();
    for f in (0..m.faces()).filter(|&f| chosen[f]) {
        normal_sum = add(normal_sum, m.area_normal(m.verts_of(f)));
        let n = m.normal(f);
        for &v in m.verts_of(f) {
            used.insert(v);
            per_vert.entry(v).or_default().push(n);
        }
    }
    let direction = norm(normal_sum);
    // Points shared with faces that stay, or on an open border, are doubled.
    let mut kept = vec![false; m.pos.len()];
    for f in (0..m.faces()).filter(|&f| !chosen[f]) {
        for &v in m.verts_of(f) {
            kept[v as usize] = true;
        }
    }
    let all_edges = m.edges();
    let open = |a: u32, b: u32| all_edges.find(a, b).is_some_and(|i| all_edges.list[i].count == 1);
    let alone = border.iter().all(|&(a, b, _)| open(a, b));
    let on_border: BTreeSet<u32> = border.iter().flat_map(|&(a, b, _)| [a, b]).collect();
    let mut moved: BTreeMap<u32, u32> = BTreeMap::new();
    for &v in &used {
        let shift = match how {
            Extrude::Normals => {
                let list = &per_vert[&v];
                let mean = norm(list.iter().fold([0.0; 3], |s, &n| add(s, n)));
                // Keeps the thickness even at corners.
                let c = list.iter().map(|&n| dot(n, mean)).sum::<f64>() / list.len() as f64;
                mul(mean, distance / c.max(0.25))
            }
            _ => mul(direction, distance),
        };
        let to = if on_border.contains(&v) || kept[v as usize] { m.duplicate(v) } else { v };
        m.set_p(to, add(m.p(v), shift));
        moved.insert(v, to);
    }
    let mut faces = m.take_faces();
    let sides: Vec<(u32, u32, usize)> = border;
    for (f, face) in faces.iter_mut().enumerate() {
        if f < chosen.len() && chosen[f] {
            for v in &mut face.v {
                *v = moved[v];
            }
        }
    }
    m.set_faces(&faces);
    let mut added = Vec::new();
    for &(a, b, f) in &sides {
        added.push(side_face(m, f, a, b, moved[&a], moved[&b]));
    }
    // A free surface becomes a solid: close it underneath.
    if alone && distance != 0.0 {
        let old: BTreeMap<u32, u32> = moved.iter().map(|(&a, &b)| (b, a)).collect();
        for (f, face) in faces.iter().enumerate() {
            if f < chosen.len() && chosen[f] {
                let mut back = face.clone().flipped();
                for v in &mut back.v {
                    *v = old[v];
                }
                added.push(back);
            }
        }
    }
    for f in &added {
        m.push(f);
    }
    // Pulled the other way, everything new would look inwards.
    if alone && distance < 0.0 {
        m.flip_all();
    }
    Ok(())
}

/// A smaller face inside each face (or inside the whole chosen region), with a
/// ring of faces round it; `depth` lifts or sinks it.
pub fn inset(
    m: &mut Mesh,
    chosen: &[bool],
    amount: f64,
    depth: f64,
    each: bool,
) -> Result<(), String> {
    let list: Vec<usize> = (0..chosen.len()).filter(|&f| chosen[f]).collect();
    if list.is_empty() {
        return Err("choose faces to inset".into());
    }
    let groups: Vec<Vec<usize>> =
        if each { list.iter().map(|&f| vec![f]).collect() } else { vec![list] };
    for group in groups {
        let mut sel = vec![false; m.faces()];
        for &f in &group {
            sel[f] = true;
        }
        let border = region_border(m, &sel);
        let mut inward: BTreeMap<u32, Vec<V3>> = BTreeMap::new();
        let mut normal: BTreeMap<u32, V3> = BTreeMap::new();
        for &(a, b, f) in &border {
            let n = m.normal(f);
            let i = norm(cross(n, sub(m.p(b), m.p(a))));
            for v in [a, b] {
                inward.entry(v).or_default().push(i);
                let s = normal.entry(v).or_default();
                *s = add(*s, n);
            }
        }
        let group_normal =
            norm(group.iter().fold([0.0; 3], |s, &f| add(s, m.area_normal(m.verts_of(f)))));
        let mut moved = BTreeMap::new();
        for (&v, dirs) in &inward {
            let (i1, i2) = (dirs[0], *dirs.get(1).unwrap_or(&dirs[0]));
            let k = (1.0 + dot(i1, i2)).max(0.2);
            let shift = add(mul(add(i1, i2), amount / k), mul(norm(normal[&v]), depth));
            let d = m.duplicate(v);
            m.set_p(d, add(m.p(v), shift));
            moved.insert(v, d);
        }
        // Points inside the region only rise.
        let mut rest = BTreeSet::new();
        for &f in &group {
            rest.extend(m.verts_of(f).iter().filter(|v| !moved.contains_key(v)));
        }
        for v in rest {
            m.set_p(v, add(m.p(v), mul(group_normal, depth)));
        }
        let mut faces = m.take_faces();
        for &f in &group {
            for v in &mut faces[f].v {
                *v = moved.get(v).copied().unwrap_or(*v);
            }
        }
        m.set_faces(&faces);
        for &(a, b, f) in &border {
            let face = side_face(m, f, a, b, moved[&a], moved[&b]);
            m.push(&face);
        }
    }
    Ok(())
}

/// The faces round point `v`, in order, each as (face, corner index).
fn fan(m: &Mesh, around: &[(usize, usize)]) -> Vec<(usize, usize)> {
    // Face corner (f, i) goes from edge (v, next) round to (prev, v); the next
    // face of the fan is the one whose `next` is our `prev`.
    let next_of = |f: usize, i: usize| {
        let v = m.verts_of(f);
        v[(i + 1) % v.len()]
    };
    let prev_of = |f: usize, i: usize| {
        let v = m.verts_of(f);
        v[(i + v.len() - 1) % v.len()]
    };
    let mut left: Vec<(usize, usize)> = around.to_vec();
    let mut out: Vec<(usize, usize)> = Vec::new();
    while !left.is_empty() {
        // Start where no face comes before (an open border), or anywhere.
        let start = left
            .iter()
            .position(|&(f, i)| !left.iter().any(|&(g, j)| prev_of(g, j) == next_of(f, i)))
            .unwrap_or(0);
        let mut at = left.remove(start);
        out.push(at);
        while let Some(k) = left.iter().position(|&(f, i)| next_of(f, i) == prev_of(at.0, at.1)) {
            at = left.remove(k);
            out.push(at);
        }
    }
    out
}

/// Rounds off edges: each chosen edge becomes a strip of `segments` faces,
/// `width` from the old edge, and the corners get a face of their own. With
/// `points`, chosen points are cut off instead.
pub fn bevel(
    m: &mut Mesh,
    chosen: &EdgeSet,
    points: Option<&[bool]>,
    width: f64,
    segments: u32,
) -> Result<(), String> {
    if width <= 0.0 {
        return Err("the bevel needs a width".into());
    }
    let segments = segments.clamp(1, 24);
    let edges = m.edges();
    let bev: EdgeSet = chosen
        .iter()
        .copied()
        .filter(|&(a, b)| edges.find(a, b).is_some_and(|i| edges.list[i].count == 2))
        .collect();
    let cut: Vec<bool> = match points {
        Some(p) => p.to_vec(),
        None => {
            let mut c = vec![false; m.pos.len()];
            for &(a, b) in &bev {
                c[a as usize] = true;
                c[b as usize] = true;
            }
            c
        }
    };
    if !cut.iter().any(|&c| c) {
        return Err("choose edges or points to bevel".into());
    }
    let mut corners: BTreeMap<u32, Vec<(usize, usize)>> = BTreeMap::new();
    for f in 0..m.faces() {
        for (i, &v) in m.verts_of(f).iter().enumerate() {
            if cut[v as usize] {
                corners.entry(v).or_default().push((f, i));
            }
        }
    }
    let old = m.clone();
    // New points of each face corner, in the face's order.
    let mut replaced: BTreeMap<(usize, usize), Vec<u32>> = BTreeMap::new();
    // Where a point slides along a plain edge: (point, other end) -> new point.
    let mut slid: BTreeMap<(u32, u32), u32> = BTreeMap::new();
    let mut rings: Vec<(u32, Vec<(usize, usize)>)> = Vec::new();
    for (&v, around) in &corners {
        let order = fan(&old, around);
        let here = old.p(v);
        let is_bev = |u: u32| bev.contains(&edge(v, u));
        for &(f, i) in &order {
            let fv = old.verts_of(f);
            let (prev, next) = (fv[(i + fv.len() - 1) % fv.len()], fv[(i + 1) % fv.len()]);
            let (e1, e2) = (sub(old.p(prev), here), sub(old.p(next), here));
            let (u1, u2) = (norm(e1), norm(e2));
            let sin_between = len(cross(u1, u2)).max(0.2);
            let mut slide = |m: &mut Mesh, u: u32, length: f64, by: f64| {
                *slid.entry((v, u)).or_insert_with(|| {
                    let limit = if cut[u as usize] { 0.49 } else { 0.98 };
                    m.add_between(v, u, (by / length.max(1e-9)).min(limit))
                })
            };
            let new = match (is_bev(prev), is_bev(next)) {
                (true, true) => {
                    let k = (width / sin_between).min(len(e1) * 0.49).min(len(e2) * 0.49);
                    let n = m.duplicate(v);
                    m.set_p(n, add(here, mul(add(u1, u2), k)));
                    vec![n]
                }
                (true, false) => vec![slide(m, next, len(e2), width / sin_between)],
                (false, true) => vec![slide(m, prev, len(e1), width / sin_between)],
                (false, false) => {
                    vec![slide(m, prev, len(e1), width), slide(m, next, len(e2), width)]
                }
            };
            replaced.insert((f, i), new);
        }
        rings.push((v, order));
    }
    // The curve across a bevelled edge at one end, from `a` to `b`, bowing
    // towards the old point.
    let mut arcs: BTreeMap<(u32, u32), Vec<u32>> = BTreeMap::new();
    let mut arc = |m: &mut Mesh, v: u32, a: u32, b: u32| -> Vec<u32> {
        if a == b {
            return vec![a];
        }
        let list = arcs.entry(edge(a, b)).or_insert_with(|| {
            let (lo, hi) = edge(a, b);
            let (p0, c, p1) = (m.p(lo), old.p(v), m.p(hi));
            let mut list = vec![lo];
            for s in 1..segments {
                let t = s as f64 / segments as f64;
                let w = 1.0 - t;
                let n = m.duplicate(v);
                let p = add(add(mul(p0, w * w), mul(c, 2.0 * w * t)), mul(p1, t * t));
                m.set_p(n, p);
                list.push(n);
            }
            list.push(hi);
            list
        });
        let mut out = list.clone();
        if out[0] != a {
            out.reverse();
        }
        out
    };
    let mut faces = m.take_faces();
    // Strips along the bevelled edges.
    let corner_of = |f: usize, v: u32| old.verts_of(f).iter().position(|&x| x == v);
    let mut strips: Vec<Face> = Vec::new();
    for &(a, b) in &bev {
        let Some(i) = edges.find(a, b) else { continue };
        let e = edges.list[i];
        let (mut f1, mut f2) = (e.f[0] as usize, e.f[1] as usize);
        // f1 walks the edge from a to b.
        let walks = |f: usize| {
            let v = old.verts_of(f);
            (0..v.len()).any(|i| v[i] == a && v[(i + 1) % v.len()] == b)
        };
        if !walks(f1) {
            std::mem::swap(&mut f1, &mut f2);
        }
        let point = |f: usize, v: u32, other: u32| -> Option<u32> {
            let i = corner_of(f, v)?;
            let fv = old.verts_of(f);
            let new = replaced.get(&(f, i))?;
            if fv[(i + 1) % fv.len()] == other { new.last() } else { new.first() }.copied()
        };
        let (Some(a1), Some(b1), Some(a2), Some(b2)) =
            (point(f1, a, b), point(f1, b, a), point(f2, a, b), point(f2, b, a))
        else {
            continue;
        };
        let at_a = arc(m, a, a1, a2);
        let at_b = arc(m, b, b1, b2);
        let row = |l: &[u32], s: usize| {
            l[(s * (l.len() - 1) + (segments as usize) / 2) / segments as usize]
        };
        for s in 0..segments as usize {
            let mut v = vec![row(&at_a, s + 1), row(&at_b, s + 1), row(&at_b, s), row(&at_a, s)];
            v.dedup();
            if v.len() > 1 && v[0] == v[v.len() - 1] {
                v.pop();
            }
            if v.len() >= 3 {
                strips.push(Face {
                    v,
                    uv: Vec::new(),
                    mat: old.fmat[f1],
                    smooth: segments > 1 || old.fsmooth[f1],
                });
            }
        }
    }
    // Corner faces.
    let mut caps: Vec<Face> = Vec::new();
    for (v, order) in &rings {
        let closed = {
            let (f, i) = order[0];
            let (g, j) = order[order.len() - 1];
            let (fv, gv) = (old.verts_of(f), old.verts_of(g));
            fv[(i + 1) % fv.len()] == gv[(j + gv.len() - 1) % gv.len()]
        };
        if !closed {
            continue;
        }
        let mut ring: Vec<u32> = Vec::new();
        for k in 0..order.len() {
            let (f, i) = order[k];
            // Within a face the corner runs from its `prev` side to `next`;
            // going round the point we meet them the other way.
            let new = &replaced[&(f, i)];
            // Going round the point, a face is crossed from its `next` side.
            ring.extend(new.iter().rev().copied());
            let (g, j) = order[(k + 1) % order.len()];
            let fv = old.verts_of(f);
            let shared = fv[(i + fv.len() - 1) % fv.len()];
            if bev.contains(&edge(*v, shared)) {
                if let (Some(&from), Some(&to)) = (new.first(), replaced[&(g, j)].last()) {
                    let curve = arc(m, *v, from, to);
                    ring.extend(curve.iter().skip(1).take(curve.len().saturating_sub(2)));
                }
            }
        }
        ring.dedup();
        if ring.len() > 1 && ring[0] == ring[ring.len() - 1] {
            ring.pop();
        }
        if ring.len() >= 3 {
            let (f, _) = order[0];
            caps.push(Face {
                v: ring,
                uv: Vec::new(),
                mat: old.fmat[f],
                smooth: segments > 1 || old.fsmooth[f],
            });
        }
    }
    // The old faces with their corners replaced.
    for (f, face) in faces.iter_mut().enumerate() {
        let mut v = Vec::with_capacity(face.v.len());
        let mut uv: Vec<Vec<[f32; 2]>> = vec![Vec::new(); face.uv.len()];
        for (i, &x) in face.v.iter().enumerate() {
            match replaced.get(&(f, i)) {
                Some(new) => {
                    for &n in new {
                        v.push(n);
                        for (s, set) in uv.iter_mut().enumerate() {
                            set.push(face.uv[s][i]);
                        }
                    }
                }
                None => {
                    v.push(x);
                    for (s, set) in uv.iter_mut().enumerate() {
                        set.push(face.uv[s][i]);
                    }
                }
            }
        }
        face.v = v;
        face.uv = uv;
    }
    // Faces at the other end of a slid edge must pass through the new point.
    for face in faces.iter_mut() {
        let mut i = 0;
        while i < face.v.len() {
            let (a, b) = (face.v[i], face.v[(i + 1) % face.v.len()]);
            let between = slid.get(&(a, b)).or_else(|| slid.get(&(b, a))).copied();
            if let Some(n) = between.filter(|n| {
                !face.v.contains(n)
                    && (cut.get(a as usize) == Some(&true)) != (cut.get(b as usize) == Some(&true))
            }) {
                face.v.insert(i + 1, n);
                for set in &mut face.uv {
                    let uv = set[i];
                    set.insert(i + 1, uv);
                }
            }
            i += 1;
        }
    }
    faces.extend(strips);
    faces.extend(caps);
    m.marks.retain(|k, _| !bev.contains(k));
    m.set_faces(&faces);
    m.compact();
    Ok(())
}

/// The edge opposite (a, b) in a four-sided face, directed the same way.
fn opposite(m: &Mesh, f: usize, a: u32, b: u32) -> Option<(u32, u32)> {
    let v = m.verts_of(f);
    if v.len() != 4 {
        return None;
    }
    (0..4).find_map(|i| {
        let (p, q, r, s) = (v[i], v[(i + 1) % 4], v[(i + 2) % 4], v[(i + 3) % 4]);
        if p == a && q == b {
            Some((s, r))
        } else if p == b && q == a {
            Some((r, s))
        } else {
            None
        }
    })
}

/// The edges across a band of four-sided faces from `start`, directed alike,
/// and the faces of the band.
pub fn edge_ring(m: &Mesh, edges: &Edges, start: (u32, u32)) -> (Vec<(u32, u32)>, Vec<usize>) {
    let mut ring = vec![start];
    let mut faces = Vec::new();
    let Some(first) = edges.find(start.0, start.1) else { return (ring, faces) };
    for side in 0..2 {
        let mut f = edges.list[first].f[side] as usize;
        let mut at = start;
        while f < m.faces() && !faces.contains(&f) {
            let Some(next) = opposite(m, f, at.0, at.1) else { break };
            faces.push(f);
            if edge(next.0, next.1) == edge(start.0, start.1) {
                return (ring, faces);
            }
            ring.push(next);
            at = next;
            let Some(i) = edges.find(next.0, next.1) else { break };
            let e = edges.list[i];
            f = if e.f[0] as usize == f { e.f[1] as usize } else { e.f[0] as usize };
        }
    }
    (ring, faces)
}

/// The line of edges that carries on through points with four edges.
pub fn edge_loop(m: &Mesh, edges: &Edges, start: (u32, u32)) -> EdgeSet {
    let mut around: Vec<Vec<u32>> = vec![Vec::new(); m.pos.len()];
    for (i, e) in edges.list.iter().enumerate() {
        around[e.a as usize].push(i as u32);
        around[e.b as usize].push(i as u32);
    }
    let mut out = EdgeSet::new();
    out.insert(edge(start.0, start.1));
    let Some(first) = edges.find(start.0, start.1) else { return out };
    // Round the rim of a flat end (a face of many corners), that is the loop.
    for f in edges.list[first].f.map(|f| f as usize) {
        if f < m.faces() && m.verts_of(f).len() > 4 {
            let v = m.verts_of(f);
            return (0..v.len()).map(|i| edge(v[i], v[(i + 1) % v.len()])).collect();
        }
    }
    for end in [start.1, start.0] {
        let (mut at, mut e) = (end, first);
        loop {
            let here = &around[at as usize];
            let info = edges.list[e];
            let next = if info.count == 1 {
                // Along an open border.
                here.iter().copied().find(|&i| i as usize != e && edges.list[i as usize].count == 1)
            } else if here.len() == 4 {
                here.iter().copied().find(|&i| {
                    let o = edges.list[i as usize];
                    i as usize != e && o.f.iter().all(|f| !info.f.contains(f))
                })
            } else {
                None
            };
            let Some(next) = next else { break };
            let o = edges.list[next as usize];
            if !out.insert((o.a, o.b)) {
                break;
            }
            at = if o.a == at { o.b } else { o.a };
            e = next as usize;
        }
    }
    out
}

/// Inserts the given points into every face that has the edge they lie on.
fn insert_on_edges(faces: &mut [Face], on: &BTreeMap<(u32, u32), Vec<u32>>) {
    for face in faces {
        let n = face.v.len();
        let mut v = Vec::with_capacity(n);
        let mut uv: Vec<Vec<[f32; 2]>> = vec![Vec::new(); face.uv.len()];
        for i in 0..n {
            let (a, b) = (face.v[i], face.v[(i + 1) % n]);
            v.push(a);
            for (s, set) in uv.iter_mut().enumerate() {
                set.push(face.uv[s][i]);
            }
            if let Some(points) = on.get(&edge(a, b)) {
                // Stored from the lower point number to the higher.
                let k = points.len();
                for j in 0..k {
                    let (point, t) = if a < b {
                        (points[j], (j + 1) as f32 / (k + 1) as f32)
                    } else {
                        (points[k - 1 - j], (j + 1) as f32 / (k + 1) as f32)
                    };
                    v.push(point);
                    for (s, set) in uv.iter_mut().enumerate() {
                        let (p, q) = (face.uv[s][i], face.uv[s][(i + 1) % n]);
                        set.push([p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t]);
                    }
                }
            }
        }
        face.v = v;
        face.uv = uv;
    }
}

/// `cuts` new edge loops round the band of faces that crosses the edge.
/// `slide` moves them towards one end, -1 to 1. Returns the new edges.
pub fn loop_cut(m: &mut Mesh, start: (u32, u32), cuts: u32, slide: f64) -> Result<EdgeSet, String> {
    let edges = m.edges();
    if edges.find(start.0, start.1).is_none() {
        return Err(format!("there is no edge {}:{}", start.0, start.1));
    }
    let cuts = cuts.clamp(1, 100) as usize;
    let (ring, band) = edge_ring(m, &edges, start);
    if band.is_empty() {
        return Err("a loop cut needs a band of four-sided faces".into());
    }
    let mut on: BTreeMap<(u32, u32), Vec<u32>> = BTreeMap::new();
    // The points of each ring edge, from its first end to its second.
    let mut line: BTreeMap<(u32, u32), Vec<u32>> = BTreeMap::new();
    for &(a, b) in &ring {
        let new: Vec<u32> = (1..=cuts)
            .map(|i| {
                let mut t = i as f64 / (cuts + 1) as f64;
                let s = slide.clamp(-0.99, 0.99);
                t += s * if s > 0.0 { 1.0 - t } else { t };
                m.add_between(a, b, t)
            })
            .collect();
        let mut sorted = new.clone();
        if a > b {
            sorted.reverse();
        }
        on.insert(edge(a, b), sorted);
        line.insert(edge(a, b), new);
    }
    let faces = m.take_faces();
    let mut out = Vec::new();
    let mut rest = Vec::new();
    let mut made = EdgeSet::new();
    for (f, face) in faces.into_iter().enumerate() {
        if !band.contains(&f) {
            rest.push(face);
            continue;
        }
        let v = face.v.clone();
        // The two opposite edges of this face that are cut: (v0 v1) and (v3 v2).
        let Some(i) = (0..4).find(|&i| {
            line.contains_key(&edge(v[i], v[(i + 1) % 4]))
                && line.contains_key(&edge(v[(i + 2) % 4], v[(i + 3) % 4]))
        }) else {
            rest.push(face);
            continue;
        };
        let c = [v[i], v[(i + 1) % 4], v[(i + 2) % 4], v[(i + 3) % 4]];
        let side = |a: u32, b: u32| -> Vec<u32> {
            let mut l = vec![a];
            let mut mid = line[&edge(a, b)].clone();
            // `line` runs from the first end of the ring edge.
            if dist(m.p(mid[0]), m.p(a)) > dist(m.p(mid[mid.len() - 1]), m.p(a)) {
                mid.reverse();
            }
            l.extend(mid);
            l.push(b);
            l
        };
        let (low, high) = (side(c[0], c[1]), side(c[3], c[2]));
        for k in 0..=cuts {
            let mut piece = Face {
                v: vec![low[k], low[k + 1], high[k + 1], high[k]],
                uv: Vec::new(),
                mat: face.mat,
                smooth: face.smooth,
            };
            for set in &face.uv {
                let at = |j: usize| set[(i + j) % 4];
                let mix = |a: [f32; 2], b: [f32; 2], t: f32| {
                    [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t]
                };
                let t = |k: usize| k as f32 / (cuts + 1) as f32;
                piece.uv.push(vec![
                    mix(at(0), at(1), t(k)),
                    mix(at(0), at(1), t(k + 1)),
                    mix(at(3), at(2), t(k + 1)),
                    mix(at(3), at(2), t(k)),
                ]);
            }
            if k < cuts {
                made.insert(edge(low[k + 1], high[k + 1]));
            }
            out.push(piece);
        }
    }
    insert_on_edges(&mut rest, &on);
    rest.extend(out);
    m.set_faces(&rest);
    Ok(made)
}

/// Cuts the chosen faces (all when none) where the plane crosses them.
/// Returns the new edges.
pub fn cut_by_plane(m: &mut Mesh, chosen: &[bool], point: V3, normal: V3) -> EdgeSet {
    let n = norm(normal);
    let all = !chosen.iter().any(|&c| c);
    let side: Vec<f64> = (0..m.pos.len() as u32).map(|v| dot(sub(m.p(v), point), n)).collect();
    const ON: f64 = 1e-6;
    let mut on: BTreeMap<(u32, u32), Vec<u32>> = BTreeMap::new();
    let mut touched = vec![false; m.pos.len()];
    for f in (0..m.faces()).filter(|&f| all || chosen[f]) {
        let v = m.verts_of(f).to_vec();
        for i in 0..v.len() {
            let (a, b) = edge(v[i], v[(i + 1) % v.len()]);
            let (da, db) = (side[a as usize], side[b as usize]);
            if da.abs() <= ON {
                touched[a as usize] = true;
            }
            if (da > ON && db < -ON) || (da < -ON && db > ON) {
                on.entry((a, b)).or_insert_with(|| vec![m.add_between(a, b, da / (da - db))]);
            }
        }
    }
    touched.resize(m.pos.len(), false);
    for p in on.values() {
        touched[p[0] as usize] = true;
    }
    let mut faces = m.take_faces();
    // Texture coordinates for the new points follow from where they are cut,
    // not from the middle of the edge.
    insert_on_edges(&mut faces, &on);
    let mut made = EdgeSet::new();
    let mut out = Vec::new();
    for (f, face) in faces.into_iter().enumerate() {
        if !(all || chosen[f]) {
            out.push(face);
            continue;
        }
        let mut hits: Vec<usize> =
            (0..face.v.len()).filter(|&i| touched[face.v[i] as usize]).collect();
        if hits.len() < 2 {
            out.push(face);
            continue;
        }
        let along = cross(n, m.area_normal(&face.v));
        hits.sort_by(|&a, &b| dot(m.p(face.v[a]), along).total_cmp(&dot(m.p(face.v[b]), along)));
        let mut pieces = vec![face];
        for pair in hits.clone().chunks(2) {
            let [i, j] = pair else { continue };
            let original = &pieces[0];
            let (a, b) = match (original.v.get(*i), original.v.get(*j)) {
                (Some(&a), Some(&b)) if pieces.len() == 1 => (a, b),
                _ => continue,
            };
            if let Some((x, y)) = split_face(&pieces[0], a, b) {
                made.insert(edge(a, b));
                pieces = vec![x, y];
            }
        }
        out.extend(pieces);
    }
    m.set_faces(&out);
    made
}

/// The two halves of a face cut from point `a` to point `b`.
fn split_face(face: &Face, a: u32, b: u32) -> Option<(Face, Face)> {
    let n = face.v.len();
    let i = face.v.iter().position(|&v| v == a)?;
    let j = face.v.iter().position(|&v| v == b)?;
    let piece = |from: usize, to: usize| {
        let ids: Vec<usize> = (0..=(to + n - from) % n).map(|k| (from + k) % n).collect();
        Face {
            v: ids.iter().map(|&k| face.v[k]).collect(),
            uv: face.uv.iter().map(|s| ids.iter().map(|&k| s[k]).collect()).collect(),
            mat: face.mat,
            smooth: face.smooth,
        }
    };
    let (x, y) = (piece(i, j), piece(j, i));
    (x.v.len() >= 3 && y.v.len() >= 3).then_some((x, y))
}

/// Joins two chosen points that lie in one face by an edge.
pub fn connect(m: &mut Mesh, chosen: &[bool]) -> Result<EdgeSet, String> {
    let mut made = EdgeSet::new();
    let faces = m.take_faces();
    let mut out = Vec::new();
    for face in faces {
        let picks: Vec<u32> =
            face.v.iter().copied().filter(|&v| chosen.get(v as usize) == Some(&true)).collect();
        match picks.as_slice() {
            [a, b] => match split_face(&face, *a, *b) {
                Some((x, y)) => {
                    made.insert(edge(*a, *b));
                    out.extend([x, y]);
                }
                None => out.push(face),
            },
            _ => out.push(face),
        }
    }
    m.set_faces(&out);
    if made.is_empty() {
        return Err("choose two points of one face that are not neighbours".into());
    }
    Ok(made)
}

/// Chains of directed edges into closed loops of points.
fn loops(mut edges: Vec<(u32, u32)>) -> Vec<Vec<u32>> {
    let mut out = Vec::new();
    while let Some((a, b)) = edges.pop() {
        let mut l = vec![a, b];
        while l[l.len() - 1] != l[0] {
            let end = l[l.len() - 1];
            let Some(i) = edges.iter().position(|e| e.0 == end) else { break };
            l.push(edges.remove(i).1);
        }
        if l.len() > 3 && l[l.len() - 1] == l[0] {
            l.pop();
            out.push(l);
        }
    }
    out
}

/// Fills holes: closed rings of the chosen open edges get a face.
pub fn fill(m: &mut Mesh, chosen: &EdgeSet) -> Result<usize, String> {
    let edges = m.edges();
    let mut open = Vec::new();
    for f in 0..m.faces() {
        let v = m.verts_of(f);
        for i in 0..v.len() {
            let (a, b) = (v[i], v[(i + 1) % v.len()]);
            let k = edge(a, b);
            if chosen.contains(&k) && edges.find(a, b).is_some_and(|e| edges.list[e].count == 1) {
                open.push((b, a));
            }
        }
    }
    let found = loops(open);
    if found.is_empty() {
        return Err("choose the edges round a hole".into());
    }
    let mat = m.fmat.first().copied().unwrap_or(0);
    for l in &found {
        m.push(&Face { mat, ..Face::plain(l.clone()) });
    }
    Ok(found.len())
}

/// Joins two rings of edges (or two faces, which go away) with a band.
pub fn bridge(m: &mut Mesh, s: &Selection) -> Result<(), String> {
    let mut faces: Vec<usize> = Vec::new();
    let mut rings: Vec<Vec<u32>> = Vec::new();
    if s.mode == SelMode::Face {
        faces = s.items.iter().map(|&f| f as usize).filter(|&f| f < m.faces()).collect();
        for &f in &faces {
            rings.push(m.verts_of(f).to_vec());
        }
        // Against the way the faces turned.
        if let Some(r) = rings.get_mut(0) {
            r.reverse();
        }
        if let Some(r) = rings.get_mut(1) {
            r.reverse();
        }
    } else {
        let chosen = edges_of(m, s);
        let mut open = Vec::new();
        for f in 0..m.faces() {
            let v = m.verts_of(f);
            for i in 0..v.len() {
                let (a, b) = (v[i], v[(i + 1) % v.len()]);
                if chosen.contains(&edge(a, b)) {
                    open.push((b, a));
                }
            }
        }
        rings = loops(open);
    }
    if rings.len() != 2 || rings[0].len() != rings[1].len() {
        return Err("choose two faces or two rings with the same number of points".into());
    }
    let a = rings[0].clone();
    let mut b = rings[1].clone();
    b.reverse();
    let n = a.len();
    let cost =
        |shift: usize| -> f64 { (0..n).map(|i| dist(m.p(a[i]), m.p(b[(i + shift) % n]))).sum() };
    let shift = (0..n).min_by(|&x, &y| cost(x).total_cmp(&cost(y))).unwrap_or(0);
    let mat = m.fmat.first().copied().unwrap_or(0);
    if !faces.is_empty() {
        let all = m.take_faces();
        for (f, face) in all.iter().enumerate() {
            if !faces.contains(&f) {
                m.push(face);
            }
        }
    }
    for i in 0..n {
        let j = (i + 1) % n;
        let q = vec![a[i], a[j], b[(j + shift) % n], b[(i + shift) % n]];
        m.push(&Face { mat, ..Face::plain(q) });
    }
    m.compact();
    Ok(())
}

/// Makes the chosen points one, in their middle.
pub fn merge_centre(m: &mut Mesh, chosen: &[bool]) -> Result<(), String> {
    let list: Vec<u32> = (0..m.pos.len() as u32).filter(|&v| chosen[v as usize]).collect();
    if list.len() < 2 {
        return Err("choose at least two points".into());
    }
    let mid = mul(list.iter().fold([0.0; 3], |s, &v| add(s, m.p(v))), 1.0 / list.len() as f64);
    m.set_p(list[0], mid);
    let mut to: Vec<u32> = (0..m.pos.len() as u32).collect();
    for &v in &list[1..] {
        to[v as usize] = list[0];
    }
    m.remap(&to);
    Ok(())
}

/// One face out of each connected group of the chosen faces that has one
/// outline. Returns the numbers of the new faces.
pub fn dissolve_faces(m: &mut Mesh, chosen: &[bool]) -> Vec<u32> {
    let edges = m.edges();
    let mut group = vec![usize::MAX; m.faces()];
    let mut groups: Vec<Vec<usize>> = Vec::new();
    for start in (0..m.faces()).filter(|&f| chosen[f]) {
        if group[start] != usize::MAX {
            continue;
        }
        let g = groups.len();
        let mut list = vec![start];
        group[start] = g;
        let mut i = 0;
        while i < list.len() {
            let v = m.verts_of(list[i]).to_vec();
            for k in 0..v.len() {
                let Some(e) = edges.find(v[k], v[(k + 1) % v.len()]) else { continue };
                for f in edges.list[e].f.map(|f| f as usize) {
                    if f < m.faces() && chosen[f] && group[f] == usize::MAX {
                        group[f] = g;
                        list.push(f);
                    }
                }
            }
            i += 1;
        }
        groups.push(list);
    }
    let mut merged: Vec<Face> = Vec::new();
    let mut gone = vec![false; m.faces()];
    for list in &groups {
        if list.len() < 2 {
            continue;
        }
        let mut sel = vec![false; m.faces()];
        for &f in list {
            sel[f] = true;
        }
        let border = region_border(m, &sel);
        let rings = loops(border.iter().map(|&(a, b, _)| (a, b)).collect());
        if rings.len() != 1 || rings[0].len() != border.len() {
            continue;
        }
        let uv: Vec<Vec<[f32; 2]>> = (0..m.uvs.len())
            .map(|s| {
                rings[0]
                    .iter()
                    .map(|&v| {
                        let corner =
                            list.iter().find_map(|&f| m.range(f).find(|&c| m.corner[c] == v));
                        corner.map_or([0.0; 2], |c| m.uvs[s][c])
                    })
                    .collect()
            })
            .collect();
        merged.push(Face {
            v: rings[0].clone(),
            uv,
            mat: m.fmat[list[0]],
            smooth: m.fsmooth[list[0]],
        });
        for &f in list {
            gone[f] = true;
        }
    }
    let faces = m.take_faces();
    for (f, face) in faces.iter().enumerate() {
        if !gone[f] {
            m.push(face);
        }
    }
    let first = m.faces() as u32;
    for face in &merged {
        m.push(face);
    }
    m.compact();
    (first..m.faces() as u32).collect()
}

/// Takes points out of faces; a point between two or more faces merges them.
pub fn dissolve_verts(m: &mut Mesh, chosen: &[bool]) {
    // Numbers move when faces merge, so the points are known by their place.
    let targets: Vec<[f32; 3]> =
        (0..m.pos.len()).filter(|&i| chosen.get(i) == Some(&true)).map(|i| m.pos[i]).collect();
    for &target in &targets {
        let Some(v) = m.pos.iter().position(|&p| p == target) else { continue };
        let around: Vec<bool> =
            (0..m.faces()).map(|f| m.verts_of(f).contains(&(v as u32))).collect();
        if around.iter().filter(|&&a| a).count() > 2 {
            dissolve_faces(m, &around);
        }
    }
    let chosen: Vec<bool> = m.pos.iter().map(|p| targets.contains(p)).collect();
    let faces = m.take_faces();
    for mut face in faces {
        let mut i = 0;
        while i < face.v.len() {
            if face.v.len() > 3 && chosen.get(face.v[i] as usize) == Some(&true) {
                face.v.remove(i);
                for s in &mut face.uv {
                    s.remove(i);
                }
            } else {
                i += 1;
            }
        }
        m.push(&face);
    }
    m.compact();
}

/// Merges the two faces at each chosen edge.
pub fn dissolve_edges(m: &mut Mesh, chosen: &EdgeSet) {
    let mut left: Vec<([f32; 3], [f32; 3])> =
        chosen.iter().map(|&(a, b)| (m.pos[a as usize], m.pos[b as usize])).collect();
    let ends: Vec<[f32; 3]> = left.iter().flat_map(|e| [e.0, e.1]).collect();
    while let Some((a, b)) = left.pop() {
        let find = |p: [f32; 3]| m.pos.iter().position(|&q| q == p);
        let (Some(a), Some(b)) = (find(a), find(b)) else { continue };
        let edges = m.edges();
        let Some(i) = edges.find(a as u32, b as u32) else { continue };
        let e = edges.list[i];
        if e.count != 2 {
            continue;
        }
        let mut sel = vec![false; m.faces()];
        sel[e.f[0] as usize] = true;
        sel[e.f[1] as usize] = true;
        dissolve_faces(m, &sel);
    }
    // Points left in the middle of a straight line go too.
    let edges = m.edges();
    let mut count = vec![0u32; m.pos.len()];
    for e in &edges.list {
        count[e.a as usize] += 1;
        count[e.b as usize] += 1;
    }
    let loose: Vec<bool> =
        m.pos.iter().enumerate().map(|(i, p)| count[i] == 2 && ends.contains(p)).collect();
    dissolve_verts(m, &loose);
}

pub fn delete_faces(m: &mut Mesh, chosen: &[bool]) {
    let faces = m.take_faces();
    for (f, face) in faces.iter().enumerate() {
        if chosen.get(f) != Some(&true) {
            m.push(face);
        }
    }
    m.compact();
}

/// Gives the chosen faces points of their own.
pub fn split(m: &mut Mesh, chosen: &[bool]) {
    let border = region_border(m, chosen);
    let mut moved = BTreeMap::new();
    for (a, b, _) in border {
        for v in [a, b] {
            moved.entry(v).or_insert_with(|| m.duplicate(v));
        }
    }
    let mut faces = m.take_faces();
    for (f, face) in faces.iter_mut().enumerate() {
        if chosen.get(f) == Some(&true) {
            for v in &mut face.v {
                *v = moved.get(v).copied().unwrap_or(*v);
            }
        }
    }
    m.set_faces(&faces);
}

pub fn flip(m: &mut Mesh, chosen: &[bool]) {
    let all = !chosen.iter().any(|&c| c);
    let faces = m.take_faces();
    for (f, face) in faces.into_iter().enumerate() {
        m.push(&if all || chosen[f] { face.flipped() } else { face });
    }
}

/// Moves points towards the middle of their neighbours.
pub fn smooth(m: &mut Mesh, weight: &[f64], amount: f64, times: u32) {
    let edges = m.edges();
    let mut around: Vec<Vec<u32>> = vec![Vec::new(); m.pos.len()];
    let mut border = vec![false; m.pos.len()];
    for e in &edges.list {
        around[e.a as usize].push(e.b);
        around[e.b as usize].push(e.a);
        if e.count == 1 {
            border[e.a as usize] = true;
            border[e.b as usize] = true;
        }
    }
    for _ in 0..times.min(50) {
        let old = m.pos.clone();
        for (i, n) in around.iter().enumerate() {
            let w = weight[i] * amount.clamp(0.0, 1.0);
            if w <= 0.0 || n.is_empty() || border[i] {
                continue;
            }
            let mid = n.iter().fold([0.0; 3], |s, &v| add(s, f64s(old[v as usize])));
            let mid = mul(mid, 1.0 / n.len() as f64);
            m.set_p(i as u32, lerp(f64s(old[i]), mid, w));
        }
    }
}

/// Marks or unmarks edges as sharp or as seams.
pub fn mark(m: &mut Mesh, chosen: &EdgeSet, bit: Option<u8>) {
    for &k in chosen {
        match bit {
            Some(b) => *m.marks.entry(k).or_default() |= b,
            None => {
                m.marks.remove(&k);
            }
        }
    }
}
