//! Texture coordinates: projections, unfolding along seams, and packing.

use crate::math::*;
use crate::mesh::{Mesh, SEAM, edge};

fn set0(m: &mut Mesh) -> &mut Vec<[f32; 2]> {
    if m.uvs.is_empty() {
        m.uvs.push(vec![[0.0; 2]; m.corner.len()]);
    }
    &mut m.uvs[0]
}

#[derive(Clone, Copy)]
pub enum Projection {
    Box,
    Cylinder,
    Sphere,
    Plane(usize),
}

/// Coordinates from where the points are, scaled into 0..1.
pub fn project(m: &mut Mesh, chosen: &[bool], how: Projection) {
    let Some((lo, hi)) = m.bounds() else { return };
    let size = (0..3).map(|i| hi[i] - lo[i]).fold(1e-9, f64::max);
    let mid = mul(add(lo, hi), 0.5);
    let all = !chosen.iter().any(|&c| c);
    let mut new: Vec<(usize, [f32; 2])> = Vec::new();
    for f in 0..m.faces() {
        if !(all || chosen[f]) {
            continue;
        }
        let n = m.normal(f);
        let around = |p: V3| atan2(p[0] - mid[0], p[2] - mid[2]) / (2.0 * PI) + 0.5;
        let reference = around(m.centre(f));
        for c in m.range(f) {
            let p = m.p(m.corner[c]);
            let q = sub(p, lo);
            let flat = |axis: usize| {
                let (u, v) = match axis {
                    0 => (q[2], q[1]),
                    1 => (q[0], q[2]),
                    _ => (q[0], q[1]),
                };
                [u / size, v / size]
            };
            let mut u = around(p);
            // A face over the back of a cylinder must not run round the front.
            if u - reference > 0.5 {
                u -= 1.0;
            } else if reference - u > 0.5 {
                u += 1.0;
            }
            let uv = match how {
                Projection::Plane(a) => flat(a),
                Projection::Box => {
                    let a = (0..3).max_by(|&a, &b| n[a].abs().total_cmp(&n[b].abs())).unwrap_or(2);
                    flat(a)
                }
                Projection::Cylinder => [u, q[1] / size],
                Projection::Sphere => [u, asin(norm(sub(p, mid))[1]) / PI + 0.5],
            };
            new.push((c, [uv[0] as f32, uv[1] as f32]));
        }
    }
    let uvs = set0(m);
    for (c, uv) in new {
        uvs[c] = uv;
    }
}

/// Lays the faces out flat, each next to its neighbour, cutting at seams (and
/// at edges sharper than `angle` when no seam is marked), then packs the
/// islands into the square.
pub fn unwrap(m: &mut Mesh, angle: f64) -> usize {
    let edges = m.edges();
    let seams = m.marks.values().any(|k| k & SEAM != 0);
    let normals: Vec<V3> = (0..m.faces()).map(|f| m.normal(f)).collect();
    let limit = cos(rad(angle));
    let mut island = vec![usize::MAX; m.faces()];
    let mut flat: Vec<V2> = vec![[0.0; 2]; m.corner.len()];
    let mut islands: Vec<Vec<usize>> = Vec::new();
    for start in 0..m.faces() {
        if island[start] != usize::MAX {
            continue;
        }
        let id = islands.len();
        island[start] = id;
        lay_first(m, start, &mut flat);
        let mut list = vec![start];
        let mut i = 0;
        while i < list.len() {
            let f = list[i];
            i += 1;
            let r = m.range(f);
            let n = r.len();
            for k in 0..n {
                let (a, b) = (m.corner[r.start + k], m.corner[r.start + (k + 1) % n]);
                if m.marks.get(&edge(a, b)).is_some_and(|k| k & SEAM != 0) {
                    continue;
                }
                let Some(e) = edges.find(a, b) else { continue };
                let info = edges.list[e];
                if info.count != 2 {
                    continue;
                }
                let g = if info.f[0] as usize == f { info.f[1] } else { info.f[0] } as usize;
                if island[g] != usize::MAX || (!seams && dot(normals[f], normals[g]) < limit) {
                    continue;
                }
                island[g] = id;
                let at =
                    |v: u32| m.range(f).find(|&c| m.corner[c] == v).map_or([0.0; 2], |c| flat[c]);
                let (fa, fb) = (at(a), at(b));
                lay_next(m, g, a, b, fa, fb, &mut flat);
                list.push(g);
            }
        }
        islands.push(list);
    }
    pack(m, &islands, &flat);
    islands.len()
}

fn plane_of(m: &Mesh, f: usize) -> Vec<V2> {
    let n = m.normal(f);
    let x = perpendicular(n);
    let y = cross(n, x);
    m.verts_of(f)
        .iter()
        .map(|&v| {
            let p = m.p(v);
            [dot(p, x), dot(p, y)]
        })
        .collect()
}

fn lay_first(m: &Mesh, f: usize, flat: &mut [V2]) {
    for (c, p) in m.range(f).zip(plane_of(m, f)) {
        flat[c] = p;
    }
}

/// Turns face `g` about the shared edge into the plane of the layout.
fn lay_next(m: &Mesh, g: usize, a: u32, b: u32, fa: V2, fb: V2, flat: &mut [V2]) {
    let own = plane_of(m, g);
    let v = m.verts_of(g);
    let (Some(ia), Some(ib)) = (v.iter().position(|&x| x == a), v.iter().position(|&x| x == b))
    else {
        return;
    };
    let (p, q) = (own[ia], own[ib]);
    let from = [q[0] - p[0], q[1] - p[1]];
    let to = [fb[0] - fa[0], fb[1] - fa[1]];
    let l = (from[0] * from[0] + from[1] * from[1]).max(1e-18);
    let cos = (from[0] * to[0] + from[1] * to[1]) / l;
    let sin = (from[0] * to[1] - from[1] * to[0]) / l;
    for (c, s) in m.range(g).zip(own) {
        let d = [s[0] - p[0], s[1] - p[1]];
        flat[c] = [fa[0] + d[0] * cos - d[1] * sin, fa[1] + d[0] * sin + d[1] * cos];
    }
}

/// Puts the islands side by side in rows, all at the same scale.
fn pack(m: &mut Mesh, islands: &[Vec<usize>], flat: &[V2]) {
    let mut boxes: Vec<(usize, V2, V2)> = islands
        .iter()
        .enumerate()
        .map(|(i, faces)| {
            let mut lo = [f64::MAX; 2];
            let mut hi = [f64::MIN; 2];
            for &f in faces {
                for c in m.range(f) {
                    for k in 0..2 {
                        lo[k] = lo[k].min(flat[c][k]);
                        hi[k] = hi[k].max(flat[c][k]);
                    }
                }
            }
            (i, lo, [hi[0] - lo[0], hi[1] - lo[1]])
        })
        .collect();
    boxes.sort_by(|a, b| b.2[1].total_cmp(&a.2[1]).then(a.0.cmp(&b.0)));
    let area: f64 = boxes.iter().map(|b| b.2[0] * b.2[1]).sum();
    let widest = boxes.iter().map(|b| b.2[0]).fold(0.0, f64::max);
    let row = (area.sqrt() * 1.1).max(widest).max(1e-9);
    let gap = row * 0.01;
    let (mut x, mut y, mut high, mut wide) = (0.0, 0.0, 0.0, 0.0f64);
    let mut place = vec![[0.0; 2]; islands.len()];
    for &(i, _, size) in &boxes {
        if x > 0.0 && x + size[0] > row {
            x = 0.0;
            y += high + gap;
            high = 0.0;
        }
        place[i] = [x, y];
        x += size[0] + gap;
        wide = wide.max(x - gap);
        high = f64::max(high, size[1]);
    }
    let scale = 1.0 / wide.max(y + high).max(1e-9);
    let mut new = Vec::new();
    for &(i, lo, _) in &boxes {
        for &f in &islands[i] {
            for c in m.range(f) {
                let uv = [
                    ((flat[c][0] - lo[0] + place[i][0]) * scale) as f32,
                    ((flat[c][1] - lo[1] + place[i][1]) * scale) as f32,
                ];
                new.push((c, uv));
            }
        }
    }
    let uvs = set0(m);
    for (c, uv) in new {
        uvs[c] = uv;
    }
}
