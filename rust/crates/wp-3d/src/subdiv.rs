//! Finer meshes: every face of n corners becomes n four-sided faces.

use crate::math::*;
use crate::mesh::{Face, MAX_CORNERS, Mesh, SEAM, SHARP, edge, mix_weights};
use std::collections::BTreeMap;

/// One step. With `smooth` the surface is rounded (Catmull and Clark's rules;
/// sharp and open edges keep their line). Only faces in `chosen` are cut when
/// it is given, and then nothing is rounded.
pub fn subdivide(m: &Mesh, smooth: bool, chosen: Option<&[bool]>) -> Result<Mesh, String> {
    if m.corner.len().saturating_mul(4) > MAX_CORNERS {
        return Err("subdividing would make the mesh too large".into());
    }
    let smooth = smooth && chosen.is_none();
    let cut = |f: usize| chosen.is_none_or(|c| c.get(f) == Some(&true));
    let edges = m.edges();
    let mut out = m.clone();
    out.clear_faces();
    out.marks.clear();

    let face_points: Vec<V3> = (0..m.faces()).map(|f| m.centre(f)).collect();
    let hard = |i: usize| {
        let e = &edges.list[i];
        e.count != 2 || m.marks.get(&(e.a, e.b)).is_some_and(|k| k & SHARP != 0)
    };
    // The new point of each edge that is cut.
    let mut mid: BTreeMap<(u32, u32), u32> = BTreeMap::new();
    // By the faces: an edge may have more than two of them.
    let mut wanted = vec![false; edges.list.len()];
    for f in (0..m.faces()).filter(|&f| cut(f)) {
        let v = m.verts_of(f);
        for i in 0..v.len() {
            if let Some(e) = edges.find(v[i], v[(i + 1) % v.len()]) {
                wanted[e] = true;
            }
        }
    }
    for (i, e) in edges.list.iter().enumerate() {
        if !wanted[i] {
            continue;
        }
        let n = out.add_between(e.a, e.b, 0.5);
        mid.insert((e.a, e.b), n);
        if smooth && !hard(i) {
            let sum = add(
                add(m.p(e.a), m.p(e.b)),
                add(face_points[e.f[0] as usize], face_points[e.f[1] as usize]),
            );
            out.set_p(n, mul(sum, 0.25));
        }
        if let Some(&k) = m.marks.get(&(e.a, e.b)) {
            for v in [e.a, e.b] {
                *out.marks.entry(edge(v, n)).or_default() |= k & (SHARP | SEAM);
            }
        }
    }
    if smooth {
        let count = m.pos.len();
        let mut face_sum = vec![([0.0; 3], 0u32); count];
        let mut edge_sum = vec![([0.0; 3], 0u32); count];
        let mut creases: Vec<Vec<u32>> = vec![Vec::new(); count];
        for f in 0..m.faces() {
            for &v in m.verts_of(f) {
                let s = &mut face_sum[v as usize];
                s.0 = add(s.0, face_points[f]);
                s.1 += 1;
            }
        }
        for (i, e) in edges.list.iter().enumerate() {
            let half = mul(add(m.p(e.a), m.p(e.b)), 0.5);
            for (v, other) in [(e.a, e.b), (e.b, e.a)] {
                let s = &mut edge_sum[v as usize];
                s.0 = add(s.0, half);
                s.1 += 1;
                if hard(i) {
                    creases[v as usize].push(other);
                }
            }
        }
        for v in 0..count {
            let p = m.p(v as u32);
            let n = face_sum[v].1;
            let new = match creases[v].len() {
                0 | 1 if n > 0 && edge_sum[v].1 > 0 => {
                    let f = mul(face_sum[v].0, 1.0 / n as f64);
                    let r = mul(edge_sum[v].0, 1.0 / edge_sum[v].1 as f64);
                    let k = edge_sum[v].1 as f64;
                    mul(add(add(f, mul(r, 2.0)), mul(p, k - 3.0)), 1.0 / k)
                }
                2 => {
                    let (a, b) = (m.p(creases[v][0]), m.p(creases[v][1]));
                    mul(add(add(a, b), mul(p, 6.0)), 0.125)
                }
                _ => p,
            };
            out.set_p(v as u32, new);
        }
    }
    for f in 0..m.faces() {
        let face = m.face(f);
        let n = face.v.len();
        if !cut(f) {
            // Neighbours of cut faces take the new points into their outline.
            let mut g = face.clone();
            g.v.clear();
            g.uv = vec![Vec::new(); face.uv.len()];
            for i in 0..n {
                g.v.push(face.v[i]);
                for (s, set) in g.uv.iter_mut().enumerate() {
                    set.push(face.uv[s][i]);
                }
                if let Some(&p) = mid.get(&edge(face.v[i], face.v[(i + 1) % n])) {
                    g.v.push(p);
                    for (s, set) in g.uv.iter_mut().enumerate() {
                        set.push(half(face.uv[s][i], face.uv[s][(i + 1) % n]));
                    }
                }
            }
            out.push(&g);
            continue;
        }
        let centre = out.add_vert(face_points[f]);
        if !out.skin.is_empty() {
            let parts: Vec<_> =
                face.v.iter().map(|&v| (m.skin[v as usize], 1.0 / n as f32)).collect();
            out.skin[centre as usize] = mix_weights(&parts);
        }
        for i in 0..n {
            let (prev, next) = ((i + n - 1) % n, (i + 1) % n);
            let uv = face
                .uv
                .iter()
                .map(|s| {
                    let sum = s.iter().fold([0.0f32; 2], |a, b| [a[0] + b[0], a[1] + b[1]]);
                    vec![
                        s[i],
                        half(s[i], s[next]),
                        [sum[0] / n as f32, sum[1] / n as f32],
                        half(s[prev], s[i]),
                    ]
                })
                .collect();
            let v = vec![
                face.v[i],
                mid[&edge(face.v[i], face.v[next])],
                centre,
                mid[&edge(face.v[prev], face.v[i])],
            ];
            out.push(&Face { v, uv, mat: face.mat, smooth: face.smooth || smooth });
        }
    }
    out.compact();
    Ok(out)
}

fn half(a: [f32; 2], b: [f32; 2]) -> [f32; 2] {
    [(a[0] + b[0]) * 0.5, (a[1] + b[1]) * 0.5]
}
