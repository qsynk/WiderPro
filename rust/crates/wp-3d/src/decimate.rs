//! Fewer triangles for the same shape: edges are collapsed in the order of the
//! least change (quadric error).

use crate::math::*;
use crate::mesh::{Face, Mesh, edge};
use std::cmp::Reverse;
use std::collections::{BTreeSet, BinaryHeap};

#[derive(Clone, Copy, Default)]
struct Quadric([f64; 10]);

impl Quadric {
    fn plane(n: V3, d: f64, w: f64) -> Quadric {
        let [a, b, c] = n;
        Quadric(
            [a * a, a * b, a * c, a * d, b * b, b * c, b * d, c * c, c * d, d * d].map(|v| v * w),
        )
    }
    fn add(&mut self, o: &Quadric) {
        for i in 0..10 {
            self.0[i] += o.0[i];
        }
    }
    fn error(&self, p: V3) -> f64 {
        let [x, y, z] = p;
        let q = &self.0;
        q[0] * x * x
            + 2.0 * q[1] * x * y
            + 2.0 * q[2] * x * z
            + 2.0 * q[3] * x
            + q[4] * y * y
            + 2.0 * q[5] * y * z
            + 2.0 * q[6] * y
            + q[7] * z * z
            + 2.0 * q[8] * z
            + q[9]
    }
}

#[derive(PartialEq)]
struct Cost(f64);
impl Eq for Cost {}
impl PartialOrd for Cost {
    fn partial_cmp(&self, o: &Cost) -> Option<std::cmp::Ordering> {
        Some(self.cmp(o))
    }
}
impl Ord for Cost {
    fn cmp(&self, o: &Cost) -> std::cmp::Ordering {
        self.0.total_cmp(&o.0)
    }
}

/// Keeps about `ratio` of the triangles. The result is triangles.
pub fn decimate(m: Mesh, ratio: f64) -> Mesh {
    let ratio = ratio.clamp(0.0, 1.0);
    if ratio >= 1.0 {
        return m;
    }
    let mut tris: Vec<Face> = Vec::new();
    let mut local = Vec::new();
    for f in 0..m.faces() {
        let face = m.face(f);
        local.clear();
        m.triangulate(f, &mut local);
        for t in &local {
            let t = t.map(|i| i as usize);
            tris.push(Face {
                v: t.map(|i| face.v[i]).to_vec(),
                uv: face.uv.iter().map(|s| t.map(|i| s[i]).to_vec()).collect(),
                mat: face.mat,
                smooth: face.smooth,
            });
        }
    }
    let target = ((tris.len() as f64) * ratio).ceil() as usize;
    let mut m = m;
    let mut quad = vec![Quadric::default(); m.pos.len()];
    let mut around: Vec<Vec<u32>> = vec![Vec::new(); m.pos.len()];
    for (i, t) in tris.iter().enumerate() {
        let n = m.area_normal(&t.v);
        let area = len(n);
        let n = norm(n);
        let q = Quadric::plane(n, -dot(n, m.p(t.v[0])), area);
        for &v in &t.v {
            quad[v as usize].add(&q);
            around[v as usize].push(i as u32);
        }
    }
    // Open borders stay where they are.
    m.set_faces(&tris);
    let edges = m.edges();
    for e in edges.list.iter().filter(|e| e.count == 1) {
        let n = m.normal(e.f[0] as usize);
        let dir = sub(m.p(e.b), m.p(e.a));
        let side = norm(cross(dir, n));
        let q = Quadric::plane(side, -dot(side, m.p(e.a)), dot(dir, dir) * 10.0);
        quad[e.a as usize].add(&q);
        quad[e.b as usize].add(&q);
    }
    let mut stamp = vec![0u32; m.pos.len()];
    let best = |m: &Mesh, quad: &[Quadric], a: u32, b: u32| {
        let mut q = quad[a as usize];
        q.add(&quad[b as usize]);
        let (pa, pb) = (m.p(a), m.p(b));
        [pa, pb, lerp(pa, pb, 0.5)]
            .into_iter()
            .map(|p| (q.error(p), p))
            .min_by(|x, y| x.0.total_cmp(&y.0))
            .unwrap_or((0.0, pa))
    };
    let mut heap = BinaryHeap::new();
    for e in &edges.list {
        heap.push(Reverse((Cost(best(&m, &quad, e.a, e.b).0), e.a, e.b, 0u32, 0u32)));
    }
    let mut alive = vec![true; tris.len()];
    let mut left = tris.len();
    while left > target {
        let Some(Reverse((_, a, b, sa, sb))) = heap.pop() else { break };
        if stamp[a as usize] != sa || stamp[b as usize] != sb {
            continue;
        }
        let (_, p) = best(&m, &quad, a, b);
        // A collapse must not turn a triangle over.
        let flips = [a, b].iter().any(|&v| {
            around[v as usize].iter().any(|&t| {
                let t = &tris[t as usize];
                if !alive_has(t, a, b) {
                    let old = m.area_normal(&t.v);
                    let q: Vec<V3> = t.v.iter().map(|&x| if x == v { p } else { m.p(x) }).collect();
                    let new = cross(sub(q[1], q[0]), sub(q[2], q[0]));
                    dot(norm(old), norm(new)) < 0.1
                } else {
                    false
                }
            })
        });
        if flips {
            continue;
        }
        m.set_p(a, p);
        let qb = quad[b as usize];
        quad[a as usize].add(&qb);
        stamp[a as usize] += 1;
        stamp[b as usize] += 1;
        let moved = std::mem::take(&mut around[b as usize]);
        for t in moved {
            if !alive[t as usize] {
                continue;
            }
            if tris[t as usize].v.contains(&a) {
                alive[t as usize] = false;
                left -= 1;
            } else {
                for v in &mut tris[t as usize].v {
                    if *v == b {
                        *v = a;
                    }
                }
                around[a as usize].push(t);
            }
        }
        around[a as usize].retain(|&t| alive[t as usize]);
        let next: BTreeSet<u32> = around[a as usize]
            .iter()
            .flat_map(|&t| tris[t as usize].v.clone())
            .filter(|&v| v != a)
            .collect();
        for v in next {
            let (x, y) = edge(a, v);
            let cost = Cost(best(&m, &quad, x, y).0);
            heap.push(Reverse((cost, x, y, stamp[x as usize], stamp[y as usize])));
        }
    }
    m.clear_faces();
    m.marks.clear();
    for (t, face) in tris.iter().enumerate() {
        if alive[t] {
            m.push(face);
        }
    }
    m.compact();
    m
}

fn alive_has(t: &Face, a: u32, b: u32) -> bool {
    t.v.contains(&a) && t.v.contains(&b)
}
