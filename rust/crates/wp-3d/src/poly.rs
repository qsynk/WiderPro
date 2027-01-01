//! Flat polygons: cutting them into triangles, also with holes.

use crate::math::V2;

pub fn area(p: &[V2]) -> f64 {
    let mut a = 0.0;
    for i in 0..p.len() {
        let (u, v) = (p[i], p[(i + 1) % p.len()]);
        a += u[0] * v[1] - v[0] * u[1];
    }
    a * 0.5
}

fn turn(a: V2, b: V2, c: V2) -> f64 {
    (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
}

pub fn contains(p: &[V2], q: V2) -> bool {
    let mut inside = false;
    for i in 0..p.len() {
        let (a, b) = (p[i], p[(i + 1) % p.len()]);
        if (a[1] > q[1]) != (b[1] > q[1])
            && q[0] < a[0] + (q[1] - a[1]) / (b[1] - a[1]) * (b[0] - a[0])
        {
            inside = !inside;
        }
    }
    inside
}

fn inside_triangle(a: V2, b: V2, c: V2, q: V2) -> bool {
    turn(a, b, q) >= 0.0 && turn(b, c, q) >= 0.0 && turn(c, a, q) >= 0.0
}

/// Ears of a simple polygon, as indices into `p`, turning the way `p` does.
pub fn ear_clip(p: &[V2], out: &mut Vec<[u32; 3]>) {
    let ids: Vec<u32> = (0..p.len() as u32).collect();
    clip(p, ids, if area(p) < 0.0 { -1.0 } else { 1.0 }, out);
}

fn clip(p: &[V2], mut ids: Vec<u32>, sign: f64, out: &mut Vec<[u32; 3]>) {
    let at = |i: u32| {
        let q = p[i as usize];
        [q[0], q[1] * sign]
    };
    let mut i = 0;
    let mut tried = 0;
    while ids.len() > 3 {
        let n = ids.len();
        let (ia, ib, ic) = (ids[(i + n - 1) % n], ids[i % n], ids[(i + 1) % n]);
        let (a, b, c) = (at(ia), at(ib), at(ic));
        let ear = turn(a, b, c) > 0.0
            && !ids.iter().any(|&j| {
                let q = at(j);
                j != ia
                    && j != ib
                    && j != ic
                    && q != a
                    && q != b
                    && q != c
                    && inside_triangle(a, b, c, q)
            });
        // A polygon that crosses itself has no ears left: cut anyway.
        if ear || tried > n {
            out.push([ia, ib, ic]);
            ids.remove(i % n);
            tried = 0;
            i = if i == 0 { 0 } else { i - 1 };
        } else {
            i = (i + 1) % n;
            tried += 1;
        }
    }
    if ids.len() == 3 {
        out.push([ids[0], ids[1], ids[2]]);
    }
}

/// Triangles of an outline with holes. Indices count through the outline and
/// then the holes, in the order given; the triangles turn anticlockwise.
pub fn triangulate_with_holes(outer: &[V2], holes: &[Vec<V2>]) -> Vec<[u32; 3]> {
    let mut all: Vec<V2> = outer.to_vec();
    let mut ring: Vec<u32> = (0..outer.len() as u32).collect();
    if area(outer) < 0.0 {
        ring.reverse();
    }
    let mut parts: Vec<Vec<u32>> = Vec::new();
    for h in holes {
        let start = all.len() as u32;
        all.extend_from_slice(h);
        let mut ids: Vec<u32> = (start..all.len() as u32).collect();
        // Holes turn the other way round.
        if area(h) > 0.0 {
            ids.reverse();
        }
        parts.push(ids);
    }
    // The rightmost hole first, each joined to the ring by a bridge.
    let right = |ids: &[u32]| ids.iter().map(|&i| all[i as usize][0]).fold(f64::MIN, f64::max);
    parts.sort_by(|a, b| right(b).total_cmp(&right(a)));
    for hole in parts {
        let Some((hi, &h)) = hole
            .iter()
            .enumerate()
            .max_by(|a, b| all[*a.1 as usize][0].total_cmp(&all[*b.1 as usize][0]))
        else {
            continue;
        };
        let from = all[h as usize];
        // The nearest ring point that can be seen from the hole.
        let sees = |j: u32| {
            let to = all[j as usize];
            (0..ring.len()).all(|k| {
                let (a, b) = (ring[k], ring[(k + 1) % ring.len()]);
                if a == j || b == j {
                    return true;
                }
                let (a, b) = (all[a as usize], all[b as usize]);
                !(turn(from, to, a) * turn(from, to, b) < 0.0
                    && turn(a, b, from) * turn(a, b, to) < 0.0)
            })
        };
        let d = |j: u32| {
            let q = all[j as usize];
            (q[0] - from[0]) * (q[0] - from[0]) + (q[1] - from[1]) * (q[1] - from[1])
        };
        let mut order: Vec<usize> = (0..ring.len()).collect();
        order.sort_by(|&a, &b| d(ring[a]).total_cmp(&d(ring[b])));
        let at = order.iter().copied().find(|&k| sees(ring[k])).or_else(|| order.first().copied());
        let Some(at) = at else { continue };
        let mut joined = ring[..=at].to_vec();
        joined.extend(hole[hi..].iter().chain(hole[..=hi].iter()));
        joined.extend_from_slice(&ring[at..]);
        ring = joined;
    }
    let mut out = Vec::new();
    clip(&all, ring, 1.0, &mut out);
    out
}
