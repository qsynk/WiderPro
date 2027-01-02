//! Ready-made shapes. All are centred on their origin, y up, faces turning
//! anticlockwise seen from outside.

use crate::math::*;
use crate::mesh::{Face, Mesh, SHARP, edge};
use crate::poly;

/// A face with one set of texture coordinates.
fn face(v: &[u32], uv: &[[f32; 2]], smooth: bool) -> Face {
    Face { v: v.to_vec(), uv: vec![uv.to_vec()], mat: 0, smooth }
}

pub fn cube(size: V3) -> Mesh {
    let mut m = Mesh::default();
    let h = mul(size, 0.5);
    for i in 0..8 {
        m.add_vert([
            if i & 1 == 0 { -h[0] } else { h[0] },
            if i & 2 == 0 { -h[1] } else { h[1] },
            if i & 4 == 0 { -h[2] } else { h[2] },
        ]);
    }
    let uv = [[0.0, 0.0], [1.0, 0.0], [1.0, 1.0], [0.0, 1.0]];
    // front, back, right, left, top, bottom
    for q in [[4, 5, 7, 6], [1, 0, 2, 3], [5, 1, 3, 7], [0, 4, 6, 2], [6, 7, 3, 2], [0, 1, 5, 4]] {
        m.push(&face(&q, &uv, false));
    }
    m
}

/// Lies on the ground, facing up.
pub fn plane(size: V2, cuts: [u32; 2]) -> Mesh {
    let mut m = Mesh::default();
    let (nx, nz) = (cuts[0].clamp(1, 1000), cuts[1].clamp(1, 1000));
    for z in 0..=nz {
        for x in 0..=nx {
            m.add_vert([
                size[0] * (x as f64 / nx as f64 - 0.5),
                0.0,
                size[1] * (0.5 - z as f64 / nz as f64),
            ]);
        }
    }
    let row = nx + 1;
    for z in 0..nz {
        for x in 0..nx {
            let a = z * row + x;
            let uv = |x: u32, z: u32| [x as f32 / nx as f32, z as f32 / nz as f32];
            m.push(&face(
                &[a, a + 1, a + row + 1, a + row],
                &[uv(x, z), uv(x + 1, z), uv(x + 1, z + 1), uv(x, z + 1)],
                false,
            ));
        }
    }
    m
}

/// Turns a profile of (distance from the axis, height), given from bottom to
/// top, round the y axis. `smooth[i]` is for the band above point i. Ends at a
/// distance above 0 are closed with one flat face when `caps`.
pub fn lathe(profile: &[V2], segments: u32, smooth: &[bool], caps: bool) -> Mesh {
    let mut m = Mesh::default();
    let n = segments.clamp(3, 2000);
    let mut rings: Vec<Vec<u32>> = Vec::new();
    let mut along = vec![0.0];
    for (i, &[r, y]) in profile.iter().enumerate() {
        if i > 0 {
            let [pr, py] = profile[i - 1];
            along.push(along[i - 1] + ((r - pr) * (r - pr) + (y - py) * (y - py)).sqrt());
        }
        rings.push(if r.abs() < 1e-9 {
            let v = m.add_vert([0.0, y, 0.0]);
            vec![v; n as usize]
        } else {
            (0..n)
                .map(|j| {
                    let a = 2.0 * PI * j as f64 / n as f64;
                    m.add_vert([r * sin(a), y, r * cos(a)])
                })
                .collect()
        });
    }
    let total = along.last().copied().unwrap_or(1.0).max(1e-9);
    for i in 0..profile.len().saturating_sub(1) {
        let (lo, hi) = (&rings[i], &rings[i + 1]);
        for j in 0..n as usize {
            let k = (j + 1) % n as usize;
            let (u0, u1) = (j as f32 / n as f32, (j + 1) as f32 / n as f32);
            let (v0, v1) = ((along[i] / total) as f32, (along[i + 1] / total) as f32);
            let mut v = vec![lo[j], lo[k], hi[k], hi[j]];
            let mut uv = vec![[u0, v0], [u1, v0], [u1, v1], [u0, v1]];
            if lo[j] == lo[k] {
                v.remove(1);
                uv.remove(1);
            } else if hi[j] == hi[k] {
                v.remove(2);
                uv.remove(2);
            }
            if v[0] != v[1] {
                m.push(&face(&v, &uv, smooth.get(i).copied().unwrap_or(true)));
            }
        }
    }
    if caps {
        for (end, top) in [(0, false), (profile.len() - 1, true)] {
            if profile[end][0].abs() < 1e-9 {
                continue;
            }
            let mut v = rings[end].clone();
            if !top {
                v.reverse();
            }
            let uv: Vec<[f32; 2]> = v
                .iter()
                .map(|&i| {
                    let p = m.p(i);
                    let r = profile[end][0] * 2.0;
                    [(p[0] / r + 0.5) as f32, (p[2] / r + 0.5) as f32]
                })
                .collect();
            for i in 0..v.len() {
                m.marks.insert(edge(v[i], v[(i + 1) % v.len()]), SHARP);
            }
            m.push(&face(&v, &uv, false));
        }
    }
    m
}

/// Rings of a turned mesh where the profile bends by more than `degrees` are
/// marked as sharp edges.
pub fn sharpen_corners(m: &mut Mesh, profile: &[V2], degrees: f64) {
    let limit = cos(degrees * PI / 180.0);
    for i in 1..profile.len().saturating_sub(1) {
        let [a, b, c] = [profile[i - 1], profile[i], profile[i + 1]];
        let (u, v) = ([b[0] - a[0], b[1] - a[1]], [c[0] - b[0], c[1] - b[1]]);
        let length = u[0].hypot(u[1]) * v[0].hypot(v[1]);
        if length < 1e-12 || (u[0] * v[0] + u[1] * v[1]) / length > limit {
            continue;
        }
        let on_ring = |p: V3| (p[1] - b[1]).abs() < 1e-5 && (p[0].hypot(p[2]) - b[0]).abs() < 1e-5;
        let edges: Vec<(u32, u32)> = (0..m.faces())
            .flat_map(|f| {
                let c = m.verts_of(f);
                (0..c.len()).map(move |k| edge(c[k], c[(k + 1) % c.len()]))
            })
            .filter(|&(x, y)| on_ring(m.p(x)) && on_ring(m.p(y)))
            .collect();
        for e in edges {
            m.marks.insert(e, SHARP);
        }
    }
}

pub fn cylinder(radius: f64, top: f64, height: f64, segments: u32) -> Mesh {
    let h = height * 0.5;
    lathe(&[[radius, -h], [top, h]], segments, &[true], true)
}

pub fn sphere(radius: f64, segments: u32, rings: u32) -> Mesh {
    let n = rings.clamp(2, 1000);
    let profile: Vec<V2> = (0..=n)
        .map(|i| {
            let a = PI * (i as f64 / n as f64 - 0.5);
            let r = if i == 0 || i == n { 0.0 } else { radius * cos(a) };
            [r, radius * sin(a)]
        })
        .collect();
    lathe(&profile, segments, &vec![true; n as usize], false)
}

pub fn ico_sphere(radius: f64, level: u32) -> Mesh {
    let t = (1.0 + 5.0_f64.sqrt()) / 2.0;
    let mut p: Vec<V3> = [
        [-1.0, t, 0.0],
        [1.0, t, 0.0],
        [-1.0, -t, 0.0],
        [1.0, -t, 0.0],
        [0.0, -1.0, t],
        [0.0, 1.0, t],
        [0.0, -1.0, -t],
        [0.0, 1.0, -t],
        [t, 0.0, -1.0],
        [t, 0.0, 1.0],
        [-t, 0.0, -1.0],
        [-t, 0.0, 1.0],
    ]
    .map(norm)
    .to_vec();
    let mut tris: Vec<[u32; 3]> = vec![
        [0, 11, 5],
        [0, 5, 1],
        [0, 1, 7],
        [0, 7, 10],
        [0, 10, 11],
        [1, 5, 9],
        [5, 11, 4],
        [11, 10, 2],
        [10, 7, 6],
        [7, 1, 8],
        [3, 9, 4],
        [3, 4, 2],
        [3, 2, 6],
        [3, 6, 8],
        [3, 8, 9],
        [4, 9, 5],
        [2, 4, 11],
        [6, 2, 10],
        [8, 6, 7],
        [9, 8, 1],
    ];
    for _ in 0..level.min(7) {
        let mut mids = std::collections::BTreeMap::new();
        let mut next = Vec::with_capacity(tris.len() * 4);
        for [a, b, c] in tris {
            let mut mid = |a: u32, b: u32, p: &mut Vec<V3>| {
                *mids.entry(edge(a, b)).or_insert_with(|| {
                    p.push(norm(add(p[a as usize], p[b as usize])));
                    p.len() as u32 - 1
                })
            };
            let (ab, bc, ca) = (mid(a, b, &mut p), mid(b, c, &mut p), mid(c, a, &mut p));
            next.extend([[a, ab, ca], [b, bc, ab], [c, ca, bc], [ab, bc, ca]]);
        }
        tris = next;
    }
    let mut m = Mesh::default();
    for v in &p {
        m.add_vert(mul(*v, radius));
    }
    for t in tris {
        let uv: Vec<[f32; 2]> = t
            .iter()
            .map(|&i| {
                let d = p[i as usize];
                [(atan2(d[0], d[2]) / (2.0 * PI) + 0.5) as f32, (asin(d[1]) / PI + 0.5) as f32]
            })
            .collect();
        m.push(&face(&t, &uv, true));
    }
    m
}

pub fn torus(radius: f64, tube: f64, segments: u32, sides: u32) -> Mesh {
    let sides = sides.clamp(3, 500);
    // The profile runs round the tube, starting inside and going down first.
    let profile: Vec<V2> = (0..=sides)
        .map(|i| {
            let a = 2.0 * PI * (i % sides) as f64 / sides as f64;
            [radius - tube * cos(a), -tube * sin(a)]
        })
        .collect();
    let mut m = lathe(&profile, segments, &vec![true; sides as usize], false);
    m.weld(tube * 1e-3, None);
    m
}

pub fn capsule(radius: f64, height: f64, segments: u32, rings: u32) -> Mesh {
    let n = rings.clamp(1, 200);
    let h = (height * 0.5 - radius).max(0.0);
    let mut profile = Vec::new();
    for i in 0..=n {
        let a = PI * 0.5 * (i as f64 / n as f64 - 1.0);
        profile.push([if i == 0 { 0.0 } else { radius * cos(a) }, radius * sin(a) - h]);
    }
    for i in 0..=n {
        let a = PI * 0.5 * i as f64 / n as f64;
        profile.push([if i == n { 0.0 } else { radius * cos(a) }, radius * sin(a) + h]);
    }
    if h == 0.0 {
        profile.remove(n as usize);
    }
    let bands = profile.len() - 1;
    lathe(&profile, segments, &vec![true; bands], false)
}

/// Moves a closed outline inwards by `by`, keeping the corners pointed.
fn offset_ring(p: &[V2], by: f64) -> Vec<V2> {
    let sign = if poly::area(p) >= 0.0 { 1.0 } else { -1.0 };
    let n = p.len();
    let dir = |a: V2, b: V2| {
        let (x, y) = (b[0] - a[0], b[1] - a[1]);
        let l = (x * x + y * y).sqrt().max(1e-12);
        [-y / l * sign, x / l * sign]
    };
    (0..n)
        .map(|i| {
            let (a, b) = (dir(p[(i + n - 1) % n], p[i]), dir(p[i], p[(i + 1) % n]));
            let k = (1.0 + a[0] * b[0] + a[1] * b[1]).max(0.25);
            [p[i][0] + (a[0] + b[0]) / k * by, p[i][1] + (a[1] + b[1]) / k * by]
        })
        .collect()
}

/// A drawn outline made solid: it stands in the x-y plane and reaches `depth`
/// along z, with rounded edges of `bevel` in `segments` steps. Holes are cut
/// through. With `depth` 0 the outline is one flat face (or triangles).
pub fn extrude_outline(
    outer: &[V2],
    holes: &[Vec<V2>],
    depth: f64,
    bevel: f64,
    segments: u32,
) -> Result<Mesh, String> {
    let clean = |ring: &[V2]| -> Vec<V2> {
        let mut out: Vec<V2> = Vec::with_capacity(ring.len());
        for &p in ring {
            if out.last().is_none_or(|q| (q[0] - p[0]).abs() + (q[1] - p[1]).abs() > 1e-9) {
                out.push(p);
            }
        }
        if out.len() > 1 && out[0] == out[out.len() - 1] {
            out.pop();
        }
        out
    };
    let mut rings = vec![clean(outer)];
    rings.extend(holes.iter().map(|h| clean(h)).filter(|h| h.len() >= 3));
    if rings[0].len() < 3 {
        return Err("an outline needs at least three points".into());
    }
    let points: usize = rings.iter().map(Vec::len).sum();
    if points > 20_000 {
        return Err("the outline has too many points".into());
    }
    // The outer ring anticlockwise, holes clockwise: the solid is on the left.
    for (i, r) in rings.iter_mut().enumerate() {
        if (poly::area(r) < 0.0) != (i > 0) {
            r.reverse();
        }
    }
    let depth = depth.max(0.0);
    let bevel = bevel.max(0.0).min(depth * 0.5);
    let segments = segments.clamp(1, 16);
    // (z, how far in) from front to back.
    let mut levels: Vec<V2> = Vec::new();
    if bevel > 0.0 {
        for i in 0..=segments {
            let a = PI * 0.5 * i as f64 / segments as f64;
            levels.push([depth * 0.5 - bevel + bevel * cos(a), bevel * (1.0 - sin(a))]);
        }
        for i in 0..=segments {
            let a = PI * 0.5 * i as f64 / segments as f64;
            let z = -(depth * 0.5 - bevel + bevel * sin(a));
            if i > 0 || depth - 2.0 * bevel > 1e-9 {
                levels.push([z, bevel * (1.0 - cos(a))]);
            }
        }
    } else if depth > 0.0 {
        levels = vec![[depth * 0.5, 0.0], [-depth * 0.5, 0.0]];
    } else {
        levels = vec![[0.0, 0.0]];
    }
    let mut m = Mesh::default();
    // [level][ring][point]
    let mut ids: Vec<Vec<Vec<u32>>> = Vec::new();
    for &[z, inset] in &levels {
        ids.push(
            rings
                .iter()
                .map(|r| {
                    let r = if inset > 0.0 { offset_ring(r, inset) } else { r.clone() };
                    r.iter().map(|p| m.add_vert([p[0], p[1], z])).collect()
                })
                .collect(),
        );
    }
    let flat: Vec<V2> = rings.iter().flatten().copied().collect();
    let (lo, hi) = flat.iter().fold(([f64::MAX; 2], [f64::MIN; 2]), |(lo, hi), p| {
        ([lo[0].min(p[0]), lo[1].min(p[1])], [hi[0].max(p[0]), hi[1].max(p[1])])
    });
    let size = (hi[0] - lo[0]).max(hi[1] - lo[1]).max(1e-9);
    let uv_of = |i: u32| {
        let p = flat[i as usize];
        [((p[0] - lo[0]) / size) as f32, ((p[1] - lo[1]) / size) as f32]
    };
    let cap = |m: &mut Mesh, level: usize, back: bool| {
        let all: Vec<u32> = ids[level].iter().flatten().copied().collect();
        let tris = if rings.len() == 1 && rings[0].len() <= 64 {
            // One face: easier to model with.
            vec![(0..rings[0].len() as u32).collect::<Vec<u32>>()]
        } else {
            poly::triangulate_with_holes(&rings[0], &rings[1..])
                .into_iter()
                .map(|t| t.to_vec())
                .collect()
        };
        for t in tris {
            let v: Vec<u32> = t.iter().map(|&i| all[i as usize]).collect();
            let uv: Vec<[f32; 2]> = t.iter().map(|&i| uv_of(i)).collect();
            let f = face(&v, &uv, false);
            m.push(&if back { f.flipped() } else { f });
        }
    };
    cap(&mut m, 0, false);
    if levels.len() > 1 {
        cap(&mut m, levels.len() - 1, true);
    }
    let front_and_back: Vec<usize> = (0..m.faces()).collect();
    debug_assert!(!front_and_back.is_empty());
    for l in 0..levels.len() - 1 {
        for (r, ring) in rings.iter().enumerate() {
            let n = ring.len();
            let mut along = 0.0;
            for i in 0..n {
                let j = (i + 1) % n;
                let step = (ring[j][0] - ring[i][0]).hypot(ring[j][1] - ring[i][1]);
                let (u0, u1) = ((along / size) as f32, ((along + step) / size) as f32);
                along += step;
                let (v0, v1) =
                    (l as f32 / levels.len() as f32, (l + 1) as f32 / levels.len() as f32);
                let q = [ids[l][r][i], ids[l + 1][r][i], ids[l + 1][r][j], ids[l][r][j]];
                m.push(&face(&q, &[[u0, v0], [u0, v1], [u1, v1], [u1, v0]], bevel > 0.0));
            }
        }
    }
    m.weld(1e-7, None);
    Ok(m)
}

/// Steps going up towards -z, solid underneath.
pub fn stairs(width: f64, height: f64, run: f64, steps: u32) -> Result<Mesh, String> {
    let n = steps.clamp(1, 500);
    let (h, d) = (height / n as f64, run / n as f64);
    // In the x-y plane, x running up the stairs; then turned into place.
    let mut side: Vec<V2> = vec![[-run / 2.0, -height / 2.0]];
    side.push([run / 2.0, -height / 2.0]);
    side.push([run / 2.0, height / 2.0]);
    for i in (0..n).rev() {
        let x = -run / 2.0 + d * i as f64;
        side.push([x, -height / 2.0 + h * (i + 1) as f64]);
        if i > 0 {
            side.push([x, -height / 2.0 + h * i as f64]);
        }
    }
    let mut m = extrude_outline(&side, &[], width, 0.0, 1)?;
    m.transform(&Xf::quat(Quat::axis([0.0, 1.0, 0.0], 90.0)));
    Ok(m)
}

/// A wall with an opening: rectangle below, half circle above.
pub fn arch(
    width: f64,
    height: f64,
    depth: f64,
    opening: f64,
    spring: f64,
    segments: u32,
) -> Result<Mesh, String> {
    let n = segments.clamp(2, 128);
    let (w, h) = (width / 2.0, height / 2.0);
    let r = (opening / 2.0).clamp(0.001, w * 0.98);
    let spring = spring.clamp(0.0, (height - r).max(0.0) * 0.98) - h;
    let mut p: Vec<V2> = vec![[-w, -h], [-r, -h], [-r, spring]];
    for i in 1..n {
        let a = PI * (1.0 - i as f64 / n as f64);
        p.push([r * cos(a), spring + r * sin(a)]);
    }
    p.extend([[r, spring], [r, -h], [w, -h], [w, h], [-w, h]]);
    extrude_outline(&p, &[], depth, 0.0, 1)
}

/// A round pipe along a path.
pub fn pipe(path: &[V3], radius: f64, sides: u32) -> Result<Mesh, String> {
    if path.len() < 2 || path.len() > 10_000 {
        return Err("a pipe needs 2 to 10000 points".into());
    }
    let n = sides.clamp(3, 200);
    let mut m = Mesh::default();
    let mut side = [0.0; 3];
    let mut rings: Vec<Vec<u32>> = Vec::new();
    for i in 0..path.len() {
        let before = norm(sub(path[i], path[i.saturating_sub(1)]));
        let after = norm(sub(path[(i + 1).min(path.len() - 1)], path[i]));
        let t = norm(add(before, after));
        // Carry the side vector along, so the pipe does not twist.
        side = norm(sub(side, mul(t, dot(side, t))));
        if side == [0.0; 3] {
            side = perpendicular(t);
        }
        let up = cross(t, side);
        // Wider at bends so the pipe keeps its thickness.
        let wide = if i > 0 && i + 1 < path.len() { dot(t, after).max(0.35) } else { 1.0 };
        rings.push(
            (0..n)
                .map(|j| {
                    let a = 2.0 * PI * j as f64 / n as f64;
                    let o = add(mul(side, cos(a)), mul(up, sin(a)));
                    m.add_vert(add(path[i], mul(o, radius / wide)))
                })
                .collect(),
        );
    }
    let count = (path.len() - 1) as f32;
    for i in 0..path.len() - 1 {
        for j in 0..n as usize {
            let k = (j + 1) % n as usize;
            let (u0, u1) = (j as f32 / n as f32, (j + 1) as f32 / n as f32);
            let (v0, v1) = (i as f32 / count, (i + 1) as f32 / count);
            m.push(&face(
                &[rings[i][j], rings[i][k], rings[i + 1][k], rings[i + 1][j]],
                &[[u0, v0], [u1, v0], [u1, v1], [u0, v1]],
                true,
            ));
        }
    }
    let mut first = rings[0].clone();
    first.reverse();
    for ring in [first, rings[rings.len() - 1].clone()] {
        for i in 0..ring.len() {
            m.marks.insert(edge(ring[i], ring[(i + 1) % ring.len()]), SHARP);
        }
        m.push(&face(&ring, &vec![[0.0; 2]; ring.len()], false));
    }
    Ok(m)
}
