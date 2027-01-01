//! Meshes: points and polygons of any number of corners, with texture
//! coordinates per corner, marks on edges, and optional weights and shapes.

use crate::math::*;
use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;

pub const SHARP: u8 = 1;
pub const SEAM: u8 = 2;

/// The most points, and the most corners, one mesh may have.
pub const MAX_VERTS: usize = 4_000_000;
pub const MAX_CORNERS: usize = 16_000_000;
pub const MAX_FACE_CORNERS: usize = 20_000;

/// Up to four bones for one point: (bone, weight).
pub type Weights = [(u16, f32); 4];

#[derive(Clone, Default, PartialEq, Serialize, Deserialize, Debug)]
pub struct Morph {
    pub name: String,
    /// (point, movement)
    pub deltas: Vec<(u32, [f32; 3])>,
}

#[derive(Clone, Default, PartialEq, Debug)]
pub struct Mesh {
    pub pos: Vec<[f32; 3]>,
    /// Where each face starts in `corner`; one more entry than there are faces.
    pub starts: Vec<u32>,
    pub corner: Vec<u32>,
    /// Texture coordinate sets, each one pair per corner.
    pub uvs: Vec<Vec<[f32; 2]>>,
    pub fmat: Vec<u16>,
    pub fsmooth: Vec<bool>,
    pub marks: BTreeMap<(u32, u32), u8>,
    /// Empty, or one entry per point.
    pub skin: Vec<Weights>,
    pub morphs: Vec<Morph>,
}

/// One face with everything that belongs to it.
#[derive(Clone, Default, Debug)]
pub struct Face {
    pub v: Vec<u32>,
    /// For each set, one pair per corner.
    pub uv: Vec<Vec<[f32; 2]>>,
    pub mat: u16,
    pub smooth: bool,
}

impl Face {
    pub fn plain(v: impl Into<Vec<u32>>) -> Face {
        Face { v: v.into(), ..Face::default() }
    }
    /// The same face seen from the other side.
    pub fn flipped(mut self) -> Face {
        self.v.reverse();
        for set in &mut self.uv {
            set.reverse();
        }
        self
    }
}

pub fn edge(a: u32, b: u32) -> (u32, u32) {
    if a < b { (a, b) } else { (b, a) }
}

/// The edges of a mesh and which faces meet at them.
pub struct Edges {
    /// Sorted by (lower point, higher point).
    pub list: Vec<EdgeInfo>,
}

#[derive(Clone, Copy, Debug)]
pub struct EdgeInfo {
    pub a: u32,
    pub b: u32,
    /// The first two faces; `u32::MAX` when there is none.
    pub f: [u32; 2],
    pub count: u32,
}

impl Edges {
    pub fn find(&self, a: u32, b: u32) -> Option<usize> {
        let key = edge(a, b);
        self.list.binary_search_by_key(&key, |e| (e.a, e.b)).ok()
    }
}

impl Mesh {
    pub fn faces(&self) -> usize {
        self.starts.len().saturating_sub(1)
    }
    pub fn range(&self, f: usize) -> std::ops::Range<usize> {
        self.starts[f] as usize..self.starts[f + 1] as usize
    }
    pub fn verts_of(&self, f: usize) -> &[u32] {
        &self.corner[self.range(f)]
    }
    pub fn p(&self, v: u32) -> V3 {
        f64s(self.pos[v as usize])
    }
    pub fn set_p(&mut self, v: u32, p: V3) {
        self.pos[v as usize] = f32s(p);
    }
    pub fn add_vert(&mut self, p: V3) -> u32 {
        self.pos.push(f32s(p));
        if !self.skin.is_empty() {
            self.skin.push(Weights::default());
        }
        (self.pos.len() - 1) as u32
    }
    /// A new point between `a` and `b`, with their weights and shapes.
    pub fn add_between(&mut self, a: u32, b: u32, t: f64) -> u32 {
        let p = lerp(self.p(a), self.p(b), t);
        let n = self.add_vert(p);
        if !self.skin.is_empty() {
            self.skin[n as usize] = mix_weights(&[
                (self.skin[a as usize], 1.0 - t as f32),
                (self.skin[b as usize], t as f32),
            ]);
        }
        for m in &mut self.morphs {
            let find = |v: u32| m.deltas.iter().find(|d| d.0 == v).map_or([0.0; 3], |d| f64s(d.1));
            let d = lerp(find(a), find(b), t);
            if len(d) > 0.0 {
                m.deltas.push((n, f32s(d)));
            }
        }
        n
    }
    /// A copy of point `v`.
    pub fn duplicate(&mut self, v: u32) -> u32 {
        self.add_between(v, v, 0.0)
    }

    pub fn face(&self, f: usize) -> Face {
        let r = self.range(f);
        Face {
            v: self.corner[r.clone()].to_vec(),
            uv: self.uvs.iter().map(|s| s[r.clone()].to_vec()).collect(),
            mat: self.fmat[f],
            smooth: self.fsmooth[f],
        }
    }

    pub fn push(&mut self, f: &Face) {
        if self.starts.is_empty() {
            self.starts.push(0);
        }
        if f.v.len() < 3 {
            return;
        }
        // A set that appears later is zero for the faces before it.
        while self.uvs.len() < f.uv.len() {
            self.uvs.push(vec![[0.0; 2]; self.corner.len()]);
        }
        self.corner.extend_from_slice(&f.v);
        for (i, set) in self.uvs.iter_mut().enumerate() {
            match f.uv.get(i) {
                Some(uv) if uv.len() == f.v.len() => set.extend_from_slice(uv),
                _ => set.extend(std::iter::repeat_n([0.0; 2], f.v.len())),
            }
        }
        self.starts.push(self.corner.len() as u32);
        self.fmat.push(f.mat);
        self.fsmooth.push(f.smooth);
    }

    /// Adds a face of these points.
    pub fn quad(&mut self, v: &[u32]) {
        self.push(&Face::plain(v.to_vec()));
    }

    /// Takes the faces out (points, weights, marks stay), to be put back by the
    /// caller in another shape.
    pub fn take_faces(&mut self) -> Vec<Face> {
        let out = (0..self.faces()).map(|f| self.face(f)).collect();
        self.clear_faces();
        out
    }

    pub fn clear_faces(&mut self) {
        self.starts = vec![0];
        self.corner.clear();
        for s in &mut self.uvs {
            s.clear();
        }
        self.fmat.clear();
        self.fsmooth.clear();
    }

    pub fn set_faces(&mut self, faces: &[Face]) {
        self.clear_faces();
        for f in faces {
            self.push(f);
        }
    }

    /// Joins `other` onto this mesh, moved by `xf`.
    pub fn append(&mut self, other: &Mesh, xf: &Xf) {
        let base = self.pos.len() as u32;
        let weighted = !self.skin.is_empty() || !other.skin.is_empty();
        if weighted {
            self.skin.resize(self.pos.len(), Weights::default());
        }
        self.pos.extend(other.pos.iter().map(|p| f32s(xf.point(f64s(*p)))));
        if weighted {
            self.skin.extend_from_slice(&other.skin);
            self.skin.resize(self.pos.len(), Weights::default());
        }
        let mirrored = xf.det() < 0.0;
        for f in 0..other.faces() {
            let mut face = other.face(f);
            for v in &mut face.v {
                *v += base;
            }
            self.push(&if mirrored { face.flipped() } else { face });
        }
        for (&(a, b), &m) in &other.marks {
            self.marks.insert((a + base, b + base), m);
        }
        for m in &other.morphs {
            let moved = m.deltas.iter().map(|&(v, d)| (v + base, f32s(xf.dir(f64s(d)))));
            match self.morphs.iter_mut().find(|x| x.name == m.name) {
                Some(x) => x.deltas.extend(moved),
                None => self.morphs.push(Morph { name: m.name.clone(), deltas: moved.collect() }),
            }
        }
    }

    pub fn transform(&mut self, xf: &Xf) {
        for p in &mut self.pos {
            *p = f32s(xf.point(f64s(*p)));
        }
        for m in &mut self.morphs {
            for d in &mut m.deltas {
                d.1 = f32s(xf.dir(f64s(d.1)));
            }
        }
        if xf.det() < 0.0 {
            self.flip_all();
        }
    }

    pub fn flip_all(&mut self) {
        let faces: Vec<Face> = self.take_faces().into_iter().map(Face::flipped).collect();
        self.set_faces(&faces);
    }

    /// Removes points that no face uses. Returns the new number of each old
    /// point (`u32::MAX`: gone).
    pub fn compact(&mut self) -> Vec<u32> {
        let mut used = vec![false; self.pos.len()];
        for &v in &self.corner {
            used[v as usize] = true;
        }
        let mut map = vec![u32::MAX; self.pos.len()];
        let mut n = 0;
        for (i, u) in used.iter().enumerate() {
            if *u {
                map[i] = n;
                self.pos[n as usize] = self.pos[i];
                if !self.skin.is_empty() {
                    self.skin[n as usize] = self.skin[i];
                }
                n += 1;
            }
        }
        self.pos.truncate(n as usize);
        if !self.skin.is_empty() {
            self.skin.truncate(n as usize);
        }
        for v in &mut self.corner {
            *v = map[*v as usize];
        }
        self.marks = self
            .marks
            .iter()
            .filter_map(|(&(a, b), &m)| {
                let (a, b) = (map[a as usize], map[b as usize]);
                (a != u32::MAX && b != u32::MAX).then(|| (edge(a, b), m))
            })
            .collect();
        for m in &mut self.morphs {
            m.deltas.retain_mut(|d| {
                d.0 = map[d.0 as usize];
                d.0 != u32::MAX
            });
        }
        map
    }

    /// Makes one point of all points closer than `distance`, and drops what
    /// collapses.
    pub fn weld(&mut self, distance: f64, only: Option<&[bool]>) -> usize {
        let cell = distance.max(1e-6) * 2.0;
        let key = |p: V3| p.map(|v| (v / cell).floor() as i64);
        let mut grid: BTreeMap<[i64; 3], Vec<u32>> = BTreeMap::new();
        let mut to: Vec<u32> = (0..self.pos.len() as u32).collect();
        let mut merged = 0;
        for v in 0..self.pos.len() as u32 {
            if only.is_some_and(|o| !o.get(v as usize).copied().unwrap_or(false)) {
                continue;
            }
            let p = self.p(v);
            let k = key(p);
            let mut found = None;
            'search: for x in -1..=1 {
                for y in -1..=1 {
                    for z in -1..=1 {
                        let n = [k[0] + x, k[1] + y, k[2] + z];
                        for &u in grid.get(&n).into_iter().flatten() {
                            if dist(self.p(u), p) <= distance {
                                found = Some(u);
                                break 'search;
                            }
                        }
                    }
                }
            }
            match found {
                Some(u) => {
                    to[v as usize] = u;
                    merged += 1;
                }
                None => grid.entry(k).or_default().push(v),
            }
        }
        if merged > 0 {
            self.remap(&to);
        }
        merged
    }

    /// Points each corner at `to[point]`, and drops corners and faces that
    /// collapse.
    pub fn remap(&mut self, to: &[u32]) {
        let faces = self.take_faces();
        for mut f in faces {
            for v in &mut f.v {
                *v = to[*v as usize];
            }
            let mut i = 0;
            while i < f.v.len() && f.v.len() > 1 {
                if f.v[i] == f.v[(i + 1) % f.v.len()] {
                    f.v.remove(i);
                    for s in &mut f.uv {
                        s.remove(i);
                    }
                } else {
                    i += 1;
                }
            }
            if f.v.len() >= 3 {
                self.push(&f);
            }
        }
        let marks = std::mem::take(&mut self.marks);
        for ((a, b), m) in marks {
            let (a, b) = (to[a as usize], to[b as usize]);
            if a != b {
                *self.marks.entry(edge(a, b)).or_default() |= m;
            }
        }
        self.compact();
    }

    pub fn edges(&self) -> Edges {
        let mut all: Vec<(u64, u32)> = Vec::with_capacity(self.corner.len());
        for f in 0..self.faces() {
            let v = self.verts_of(f);
            for i in 0..v.len() {
                let (a, b) = edge(v[i], v[(i + 1) % v.len()]);
                all.push(((u64::from(a) << 32) | u64::from(b), f as u32));
            }
        }
        all.sort_unstable();
        let mut list: Vec<EdgeInfo> = Vec::with_capacity(all.len() / 2 + 1);
        let mut last = u64::MAX;
        for (key, f) in all {
            if key != last {
                last = key;
                list.push(EdgeInfo {
                    a: (key >> 32) as u32,
                    b: key as u32,
                    f: [f, u32::MAX],
                    count: 1,
                });
            } else if let Some(e) = list.last_mut() {
                if e.count == 1 {
                    e.f[1] = f;
                }
                e.count += 1;
            }
        }
        Edges { list }
    }

    /// Newell's normal: works for any polygon; its length is twice the area.
    pub fn area_normal(&self, v: &[u32]) -> V3 {
        let mut n = [0.0; 3];
        for i in 0..v.len() {
            let (a, b) = (self.p(v[i]), self.p(v[(i + 1) % v.len()]));
            n[0] += (a[1] - b[1]) * (a[2] + b[2]);
            n[1] += (a[2] - b[2]) * (a[0] + b[0]);
            n[2] += (a[0] - b[0]) * (a[1] + b[1]);
        }
        n
    }
    pub fn normal(&self, f: usize) -> V3 {
        norm(self.area_normal(self.verts_of(f)))
    }
    pub fn centre(&self, f: usize) -> V3 {
        let v = self.verts_of(f);
        let sum = v.iter().fold([0.0; 3], |s, &i| add(s, self.p(i)));
        mul(sum, 1.0 / v.len().max(1) as f64)
    }
    /// Normals of all points, weighted by the faces around them.
    pub fn vert_normals(&self) -> Vec<V3> {
        let mut n = vec![[0.0; 3]; self.pos.len()];
        for f in 0..self.faces() {
            let a = self.area_normal(self.verts_of(f));
            for &v in self.verts_of(f) {
                n[v as usize] = add(n[v as usize], a);
            }
        }
        n.into_iter().map(norm).collect()
    }

    pub fn bounds(&self) -> Option<(V3, V3)> {
        bounds(self.pos.iter().map(|p| f64s(*p)))
    }

    /// Triangles of face `f` as indices of its corners (0 is the first).
    pub fn triangulate(&self, f: usize, out: &mut Vec<[u32; 3]>) {
        let v = self.verts_of(f);
        match v.len() {
            0..=2 => {}
            3 => out.push([0, 1, 2]),
            4 => {
                // The diagonal that keeps both halves facing the same way.
                let p = [self.p(v[0]), self.p(v[1]), self.p(v[2]), self.p(v[3])];
                let n = self.area_normal(v);
                let tri = |a: usize, b: usize, c: usize| {
                    dot(cross(sub(p[b], p[a]), sub(p[c], p[a])), n) > 0.0
                };
                if (tri(0, 1, 2) && tri(0, 2, 3)) || !(tri(1, 2, 3) && tri(1, 3, 0)) {
                    out.extend([[0, 1, 2], [0, 2, 3]]);
                } else {
                    out.extend([[1, 2, 3], [1, 3, 0]]);
                }
            }
            _ => {
                let n = norm(self.area_normal(v));
                let x = perpendicular(n);
                let y = cross(n, x);
                let flat: Vec<V2> = v
                    .iter()
                    .map(|&i| {
                        let p = self.p(i);
                        [dot(p, x), dot(p, y)]
                    })
                    .collect();
                crate::poly::ear_clip(&flat, out);
            }
        }
    }

    pub fn triangle_count(&self) -> usize {
        (0..self.faces()).map(|f| self.verts_of(f).len().saturating_sub(2)).sum()
    }

    /// Checks what every other function relies on.
    pub fn check(&self) -> Result<(), String> {
        let bad = |t: &str| Err(format!("damaged mesh: {t}"));
        if self.pos.len() > MAX_VERTS || self.corner.len() > MAX_CORNERS {
            return Err("the mesh is too large".into());
        }
        if self.faces() > 0
            && (self.starts[0] != 0 || self.starts[self.faces()] as usize != self.corner.len())
        {
            return bad("faces");
        }
        if self.faces() == 0 && !self.corner.is_empty() {
            return bad("faces");
        }
        let n = self.faces();
        if self.fmat.len() != n || self.fsmooth.len() != n {
            return bad("face data");
        }
        if self
            .starts
            .windows(2)
            .any(|w| w[1] < w[0] + 3 || (w[1] - w[0]) as usize > MAX_FACE_CORNERS)
        {
            return bad("face size");
        }
        let v = self.pos.len() as u32;
        if self.corner.iter().any(|&c| c >= v) {
            return bad("point number");
        }
        if self.uvs.iter().any(|s| s.len() != self.corner.len()) {
            return bad("texture coordinates");
        }
        if !self.skin.is_empty() && self.skin.len() != self.pos.len() {
            return bad("weights");
        }
        if self.marks.keys().any(|&(a, b)| a >= v || b >= v)
            || self.morphs.iter().any(|m| m.deltas.iter().any(|d| d.0 >= v))
        {
            return bad("marks");
        }
        if self.pos.iter().flatten().any(|c| !c.is_finite()) {
            return bad("numbers");
        }
        Ok(())
    }
}

pub fn bounds(points: impl Iterator<Item = V3>) -> Option<(V3, V3)> {
    let mut out: Option<(V3, V3)> = None;
    for p in points {
        let (lo, hi) = out.get_or_insert((p, p));
        for i in 0..3 {
            lo[i] = lo[i].min(p[i]);
            hi[i] = hi[i].max(p[i]);
        }
    }
    out
}

/// A weighted mix of weights, keeping the four strongest bones.
pub fn mix_weights(parts: &[(Weights, f32)]) -> Weights {
    let mut all: Vec<(u16, f32)> = Vec::new();
    for (w, k) in parts {
        for &(b, v) in w {
            if v * k > 0.0 {
                match all.iter_mut().find(|x| x.0 == b) {
                    Some(x) => x.1 += v * k,
                    None => all.push((b, v * k)),
                }
            }
        }
    }
    strongest(all)
}

pub fn strongest(mut all: Vec<(u16, f32)>) -> Weights {
    all.sort_by(|a, b| b.1.total_cmp(&a.1).then(a.0.cmp(&b.0)));
    all.truncate(4);
    let sum: f32 = all.iter().map(|x| x.1).sum();
    let mut out = Weights::default();
    if sum > 0.0 {
        for (o, (b, w)) in out.iter_mut().zip(all) {
            *o = (b, w / sum);
        }
    }
    out
}
