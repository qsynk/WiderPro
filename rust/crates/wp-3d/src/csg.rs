//! Union, difference and intersection of closed meshes, by sorting the
//! polygons of each into the inside and outside of the other (binary space
//! partition). Afterwards points are welded, T-joints closed and the pieces
//! of one original face joined again.

use crate::math::*;
use crate::mesh::{Face, Mesh, edge};
use std::collections::BTreeMap;

const EPS: f64 = 1e-6;
pub const MAX_TRIANGLES: usize = 60_000;
const MAX_PIECES: usize = 600_000;

#[derive(Clone)]
struct Corner {
    p: V3,
    uv: [f32; 2],
}

#[derive(Clone)]
struct Poly {
    v: Vec<Corner>,
    /// Which original face it is a piece of.
    source: u32,
}

#[derive(Clone, Copy)]
struct Plane {
    n: V3,
    d: f64,
}

impl Plane {
    fn of(v: &[Corner]) -> Option<Plane> {
        let mut n = [0.0; 3];
        for i in 0..v.len() {
            let (a, b) = (v[i].p, v[(i + 1) % v.len()].p);
            n[0] += (a[1] - b[1]) * (a[2] + b[2]);
            n[1] += (a[2] - b[2]) * (a[0] + b[0]);
            n[2] += (a[0] - b[0]) * (a[1] + b[1]);
        }
        let l = len(n);
        (l > 1e-12).then(|| {
            let n = mul(n, 1.0 / l);
            Plane { n, d: dot(n, v[0].p) }
        })
    }
    fn flip(&mut self) {
        self.n = mul(self.n, -1.0);
        self.d = -self.d;
    }
}

#[derive(Default)]
struct Node {
    plane: Option<Plane>,
    front: u32,
    back: u32,
    polys: Vec<Poly>,
}

/// The tree lies in one list, so that nothing recurses.
struct Tree {
    nodes: Vec<Node>,
    pieces: usize,
}

const NONE: u32 = u32::MAX;

impl Tree {
    fn new() -> Tree {
        Tree { nodes: vec![Node { front: NONE, back: NONE, ..Node::default() }], pieces: 0 }
    }

    fn child(&mut self) -> u32 {
        self.nodes.push(Node { front: NONE, back: NONE, ..Node::default() });
        self.nodes.len() as u32 - 1
    }

    fn add(&mut self, polys: Vec<Poly>) -> Result<(), String> {
        let mut todo = vec![(0u32, polys)];
        while let Some((at, mut polys)) = todo.pop() {
            if polys.is_empty() {
                continue;
            }
            let plane = match self.nodes[at as usize].plane {
                Some(p) => p,
                None => {
                    // A plane from the middle of the list keeps the tree low.
                    let found = (0..polys.len())
                        .map(|i| (i + polys.len() / 2) % polys.len())
                        .find_map(|i| Plane::of(&polys[i].v));
                    let Some(p) = found else { continue };
                    self.nodes[at as usize].plane = Some(p);
                    p
                }
            };
            let (mut front, mut back, mut on) = (Vec::new(), Vec::new(), Vec::new());
            for p in polys.drain(..) {
                split(&plane, p, &mut on, None, &mut front, &mut back);
            }
            self.pieces += front.len() + back.len();
            if self.pieces > MAX_PIECES * 8 {
                return Err("these shapes are too detailed to combine".into());
            }
            self.nodes[at as usize].polys.append(&mut on);
            if !front.is_empty() {
                if self.nodes[at as usize].front == NONE {
                    let c = self.child();
                    self.nodes[at as usize].front = c;
                }
                todo.push((self.nodes[at as usize].front, front));
            }
            if !back.is_empty() {
                if self.nodes[at as usize].back == NONE {
                    let c = self.child();
                    self.nodes[at as usize].back = c;
                }
                todo.push((self.nodes[at as usize].back, back));
            }
        }
        Ok(())
    }

    /// Swaps inside and outside.
    fn invert(&mut self) {
        for n in &mut self.nodes {
            for p in &mut n.polys {
                p.v.reverse();
            }
            if let Some(p) = &mut n.plane {
                p.flip();
            }
            std::mem::swap(&mut n.front, &mut n.back);
        }
    }

    /// The parts of `polys` outside this solid.
    fn clip(&self, polys: Vec<Poly>) -> Vec<Poly> {
        let mut out = Vec::new();
        let mut todo = vec![(0u32, polys)];
        while let Some((at, polys)) = todo.pop() {
            let node = &self.nodes[at as usize];
            let Some(plane) = node.plane else {
                out.extend(polys);
                continue;
            };
            let (mut front, mut back) = (Vec::new(), Vec::new());
            for p in polys {
                let mut same = Vec::new();
                let mut against = Vec::new();
                split(&plane, p, &mut same, Some(&mut against), &mut front, &mut back);
                front.append(&mut same);
                back.append(&mut against);
            }
            if node.front == NONE {
                out.append(&mut front);
            } else if !front.is_empty() {
                todo.push((node.front, front));
            }
            if node.back != NONE && !back.is_empty() {
                todo.push((node.back, back));
            }
        }
        out
    }

    fn clip_by(&mut self, other: &Tree) {
        for n in &mut self.nodes {
            let polys = std::mem::take(&mut n.polys);
            n.polys = other.clip(polys);
        }
    }

    fn all(&self) -> Vec<Poly> {
        self.nodes.iter().flat_map(|n| n.polys.iter().cloned()).collect()
    }
}

/// Sorts a polygon by a plane, cutting it if it crosses. Polygons in the
/// plane go to `on`; with `against`, those facing the other way go there.
fn split(
    plane: &Plane,
    poly: Poly,
    on: &mut Vec<Poly>,
    against: Option<&mut Vec<Poly>>,
    front: &mut Vec<Poly>,
    back: &mut Vec<Poly>,
) {
    let sides: Vec<f64> = poly.v.iter().map(|c| dot(plane.n, c.p) - plane.d).collect();
    let has_front = sides.iter().any(|&s| s > EPS);
    let has_back = sides.iter().any(|&s| s < -EPS);
    match (has_front, has_back) {
        (false, false) => {
            let facing = Plane::of(&poly.v).map_or(1.0, |p| dot(p.n, plane.n));
            match against {
                Some(a) if facing < 0.0 => a.push(poly),
                _ => on.push(poly),
            }
        }
        (true, false) => front.push(poly),
        (false, true) => back.push(poly),
        (true, true) => {
            let (mut f, mut b) = (Vec::new(), Vec::new());
            let n = poly.v.len();
            for i in 0..n {
                let j = (i + 1) % n;
                let (a, c) = (&poly.v[i], &poly.v[j]);
                let (sa, sc) = (sides[i], sides[j]);
                if sa >= -EPS {
                    f.push(a.clone());
                }
                if sa <= EPS {
                    b.push(a.clone());
                }
                if (sa > EPS && sc < -EPS) || (sa < -EPS && sc > EPS) {
                    let t = sa / (sa - sc);
                    let uv = [
                        a.uv[0] + (c.uv[0] - a.uv[0]) * t as f32,
                        a.uv[1] + (c.uv[1] - a.uv[1]) * t as f32,
                    ];
                    let m = Corner { p: lerp(a.p, c.p, t), uv };
                    f.push(m.clone());
                    b.push(m);
                }
            }
            if f.len() >= 3 {
                front.push(Poly { v: f, source: poly.source });
            }
            if b.len() >= 3 {
                back.push(Poly { v: b, source: poly.source });
            }
        }
    }
}

fn polygons(m: &Mesh, xf: &Xf, first: u32) -> Vec<Poly> {
    let mirrored = xf.det() < 0.0;
    let mut out = Vec::new();
    let mut tris = Vec::new();
    for f in 0..m.faces() {
        let r = m.range(f);
        let corner = |i: u32| {
            let c = r.start + i as usize;
            Corner { p: xf.point(m.p(m.corner[c])), uv: m.uvs.first().map_or([0.0; 2], |s| s[c]) }
        };
        tris.clear();
        m.triangulate(f, &mut tris);
        // Flat convex faces stay whole, which keeps the pieces few.
        let v = m.verts_of(f);
        let n = m.normal(f);
        let whole = v.len() > 3
            && (0..v.len()).all(|i| {
                let (a, b, c) = (m.p(v[i]), m.p(v[(i + 1) % v.len()]), m.p(v[(i + 2) % v.len()]));
                dot(cross(sub(b, a), sub(c, b)), n) >= -1e-9 && dot(sub(c, a), n).abs() < 1e-6
            });
        let mut push = |ids: Vec<u32>| {
            let mut v: Vec<Corner> = ids.into_iter().map(corner).collect();
            if mirrored {
                v.reverse();
            }
            if Plane::of(&v).is_some() {
                out.push(Poly { v, source: first + f as u32 });
            }
        };
        if whole {
            push((0..v.len() as u32).collect());
        } else {
            for t in &tris {
                push(t.to_vec());
            }
        }
    }
    out
}

/// `op`: 0 union, 1 a without b, 2 what both cover. `b_to_a` moves `b` into
/// the space of `a`. Faces keep their material slots; `slot_b` is added to
/// those of `b`.
pub fn boolean(a: &Mesh, b: &Mesh, b_to_a: &Xf, op: u8, slot_b: u16) -> Result<Mesh, String> {
    if a.triangle_count() + b.triangle_count() > MAX_TRIANGLES {
        return Err(format!("combining shapes works up to {MAX_TRIANGLES} triangles"));
    }
    let mut ta = Tree::new();
    let mut tb = Tree::new();
    ta.add(polygons(a, &Xf::ID, 0))?;
    tb.add(polygons(b, b_to_a, a.faces() as u32))?;
    match op {
        // union
        0 => {
            ta.clip_by(&tb);
            tb.clip_by(&ta);
            tb.invert();
            tb.clip_by(&ta);
            tb.invert();
            let more = tb.all();
            ta.add(more)?;
        }
        // difference
        1 => {
            ta.invert();
            ta.clip_by(&tb);
            tb.clip_by(&ta);
            tb.invert();
            tb.clip_by(&ta);
            tb.invert();
            let more = tb.all();
            ta.add(more)?;
            ta.invert();
        }
        // intersection
        _ => {
            ta.invert();
            tb.clip_by(&ta);
            tb.invert();
            ta.clip_by(&tb);
            tb.clip_by(&ta);
            let more = tb.all();
            ta.add(more)?;
            ta.invert();
        }
    }
    let polys = ta.all();
    if polys.len() > MAX_PIECES {
        return Err("these shapes are too detailed to combine".into());
    }

    // Back into one mesh.
    let mut m = Mesh::default();
    let mut grid: BTreeMap<[i64; 3], u32> = BTreeMap::new();
    let mut point = |m: &mut Mesh, p: V3| -> u32 {
        const CELL: f64 = 2e-5;
        let key = p.map(|v| (v / CELL).floor() as i64);
        for x in -1..=1 {
            for y in -1..=1 {
                for z in -1..=1 {
                    if let Some(&v) = grid.get(&[key[0] + x, key[1] + y, key[2] + z])
                        && dist(m.p(v), p) < CELL
                    {
                        return v;
                    }
                }
            }
        }
        let v = m.add_vert(p);
        grid.insert(key, v);
        v
    };
    let has_uv = !a.uvs.is_empty() || !b.uvs.is_empty();
    let mut sources: Vec<u32> = Vec::new();
    for poly in polys {
        let mut v: Vec<u32> = Vec::with_capacity(poly.v.len());
        let mut uv = Vec::with_capacity(poly.v.len());
        for c in &poly.v {
            let id = point(&mut m, c.p);
            if v.last() != Some(&id) && v.first() != Some(&id) {
                v.push(id);
                uv.push(c.uv);
            }
        }
        if v.len() < 3 {
            continue;
        }
        let src = poly.source as usize;
        let (mat, smooth) = if src < a.faces() {
            (a.fmat[src], a.fsmooth[src])
        } else {
            (b.fmat[src - a.faces()] + slot_b, b.fsmooth[src - a.faces()])
        };
        m.push(&Face { v, uv: if has_uv { vec![uv] } else { Vec::new() }, mat, smooth });
        sources.push(poly.source);
    }
    close_t_joints(&mut m);
    join_pieces(&mut m, &sources);
    remove_straight_points(&mut m);
    m.compact();
    m.check()?;
    Ok(m)
}

/// Inserts points that lie on an edge of a face into that face, so that the
/// faces on both sides share them.
pub fn close_t_joints(m: &mut Mesh) {
    for _ in 0..4 {
        let edges = m.edges();
        let open: Vec<(u32, u32)> =
            edges.list.iter().filter(|e| e.count == 1).map(|e| (e.a, e.b)).collect();
        if open.is_empty() {
            return;
        }
        let mut loose: Vec<u32> = open.iter().flat_map(|e| [e.0, e.1]).collect();
        loose.sort_unstable();
        loose.dedup();
        // Sorted along x, to look only at points near each edge.
        loose.sort_by(|&a, &b| {
            m.pos[a as usize][0].total_cmp(&m.pos[b as usize][0]).then(a.cmp(&b))
        });
        let xs: Vec<f64> = loose.iter().map(|&v| m.pos[v as usize][0] as f64).collect();
        let mut on: BTreeMap<(u32, u32), Vec<u32>> = BTreeMap::new();
        for &(a, b) in &open {
            let (pa, pb) = (m.p(a), m.p(b));
            let d = sub(pb, pa);
            let l2 = dot(d, d);
            if l2 < 1e-14 {
                continue;
            }
            let lo = pa[0].min(pb[0]) - 1e-4;
            let from = xs.partition_point(|&x| x < lo);
            let mut hits: Vec<(f64, u32)> = Vec::new();
            for k in from..loose.len() {
                if xs[k] > pa[0].max(pb[0]) + 1e-4 {
                    break;
                }
                let v = loose[k];
                if v == a || v == b {
                    continue;
                }
                let p = m.p(v);
                let t = dot(sub(p, pa), d) / l2;
                if t > 1e-6 && t < 1.0 - 1e-6 && dist(p, lerp(pa, pb, t)) < 5e-5 {
                    hits.push((t, v));
                }
            }
            if !hits.is_empty() {
                hits.sort_by(|x, y| x.0.total_cmp(&y.0).then(x.1.cmp(&y.1)));
                on.insert((a, b), hits.into_iter().map(|h| h.1).collect());
            }
        }
        if on.is_empty() {
            return;
        }
        let faces = m.take_faces();
        for mut face in faces {
            let n = face.v.len();
            let mut v = Vec::with_capacity(n);
            let mut uv: Vec<Vec<[f32; 2]>> = vec![Vec::new(); face.uv.len()];
            for i in 0..n {
                let (a, b) = (face.v[i], face.v[(i + 1) % n]);
                v.push(a);
                for (s, set) in uv.iter_mut().enumerate() {
                    set.push(face.uv[s][i]);
                }
                let Some(points) = on.get(&edge(a, b)) else { continue };
                let list: Vec<u32> =
                    if a < b { points.clone() } else { points.iter().rev().copied().collect() };
                for p in list {
                    if face.v.contains(&p) || v.contains(&p) {
                        continue;
                    }
                    let (pa, pb) = (m.p(a), m.p(b));
                    let t = (dist(m.p(p), pa) / dist(pa, pb).max(1e-12)) as f32;
                    v.push(p);
                    for (s, set) in uv.iter_mut().enumerate() {
                        let (x, y) = (face.uv[s][i], face.uv[s][(i + 1) % n]);
                        set.push([x[0] + (y[0] - x[0]) * t, x[1] + (y[1] - x[1]) * t]);
                    }
                }
            }
            face.v = v;
            face.uv = uv;
            m.push(&face);
        }
    }
}

/// Joins neighbouring pieces of one original face while the result is still
/// one simple outline.
fn join_pieces(m: &mut Mesh, sources: &[u32]) {
    let faces = m.take_faces();
    let mut by: BTreeMap<u32, Vec<usize>> = BTreeMap::new();
    for (f, &s) in sources.iter().enumerate().take(faces.len()) {
        by.entry(s).or_default().push(f);
    }
    for list in by.values() {
        let mut pieces: Vec<Face> = list.iter().map(|&f| faces[f].clone()).collect();
        let mut i = 0;
        while i < pieces.len() {
            let mut j = i + 1;
            while j < pieces.len() {
                match join(&pieces[i], &pieces[j]) {
                    Some(f) => {
                        pieces[i] = f;
                        pieces.remove(j);
                        j = i + 1;
                    }
                    None => j += 1,
                }
            }
            i += 1;
        }
        for p in &pieces {
            m.push(p);
        }
    }
}

/// Two faces with one run of shared edges as one face.
fn join(a: &Face, b: &Face) -> Option<Face> {
    let (n, k) = (a.v.len(), b.v.len());
    let in_b = |x: u32, y: u32| (0..k).any(|j| b.v[j] == y && b.v[(j + 1) % k] == x);
    let shared: Vec<bool> = (0..n).map(|i| in_b(a.v[i], a.v[(i + 1) % n])).collect();
    // Where the shared run starts in `a`.
    let start = (0..n).find(|&i| shared[i] && !shared[(i + n - 1) % n])?;
    let run = (0..n).take_while(|&i| shared[(start + i) % n]).count();
    if run != shared.iter().filter(|&&s| s).count() {
        return None;
    }
    let from = a.v[(start + run) % n];
    let to = a.v[start];
    let bf = b.v.iter().position(|&v| v == to)?;
    let mut v = Vec::new();
    let mut uv: Vec<Vec<[f32; 2]>> = vec![Vec::new(); a.uv.len()];
    // Round `a` from the end of the run to its start, then round `b` back.
    let mut i = (start + run) % n;
    loop {
        v.push(a.v[i]);
        for (s, set) in uv.iter_mut().enumerate() {
            set.push(a.uv[s][i]);
        }
        if a.v[i] == to {
            break;
        }
        i = (i + 1) % n;
    }
    let mut j = (bf + 1) % k;
    while b.v[j] != from {
        if v.contains(&b.v[j]) {
            return None;
        }
        v.push(b.v[j]);
        for (s, set) in uv.iter_mut().enumerate() {
            set.push(b.uv.get(s).map_or([0.0; 2], |x| x[j]));
        }
        j = (j + 1) % k;
    }
    (v.len() >= 3).then_some(Face { v, uv, mat: a.mat, smooth: a.smooth })
}

/// Drops points that only split a straight edge between two faces.
fn remove_straight_points(m: &mut Mesh) {
    let edges = m.edges();
    let mut neighbours: Vec<Vec<u32>> = vec![Vec::new(); m.pos.len()];
    for e in &edges.list {
        neighbours[e.a as usize].push(e.b);
        neighbours[e.b as usize].push(e.a);
    }
    let straight: Vec<bool> = (0..m.pos.len())
        .map(|i| match neighbours[i].as_slice() {
            [a, b] => {
                let p = m.p(i as u32);
                dot(norm(sub(m.p(*a), p)), norm(sub(m.p(*b), p))) < -0.999_999
            }
            _ => false,
        })
        .collect();
    let faces = m.take_faces();
    for mut f in faces {
        let mut i = 0;
        while i < f.v.len() {
            if f.v.len() > 3 && straight[f.v[i] as usize] {
                f.v.remove(i);
                for s in &mut f.uv {
                    s.remove(i);
                }
            } else {
                i += 1;
            }
        }
        m.push(&f);
    }
}
