//! Each object as triangles in the world, with what the renderer and the ink
//! lines need. Kept until the object changes.

use crate::eval::{self, Evaluated};
use crate::math::*;
use crate::mesh::{Mesh, SHARP};
use crate::model::Space;
use rayon::prelude::*;
use std::sync::Arc;

pub struct Tri {
    /// Point numbers.
    pub v: [u32; 3],
    /// Normals at the three corners.
    pub n: [[f32; 3]; 3],
    pub uv: [[f32; 2]; 3],
    /// Material id.
    pub mat: u32,
    pub face: u32,
}

pub const BORDER: u8 = 1;
pub const MARKED: u8 = 2;
pub const MATERIAL: u8 = 4;

pub struct Edge {
    pub v: [u32; 2],
    /// Faces on both sides (the same twice at a border).
    pub f: [u32; 2],
    pub flags: u8,
    /// Cosine of the angle between the faces.
    pub bend: f32,
}

pub struct Geo {
    pub pos: Vec<[f32; 3]>,
    pub tris: Vec<Tri>,
    pub edges: Vec<Edge>,
    /// Unit normal and a point of each face.
    pub faces: Vec<([f32; 3], [f32; 3])>,
    pub bounds: (V3, V3),
    /// The faces enclose a volume: its back faces are never seen.
    pub closed: bool,
}

/// Normals per face corner: smooth faces share them across edges that are not
/// marked sharp and bend less than 60 degrees.
fn corner_normals(m: &Mesh, pos: &[V3], area: &[V3], unit: &[V3]) -> Vec<[f32; 3]> {
    let mut around: Vec<Vec<u32>> = vec![Vec::new(); pos.len()];
    for f in 0..m.faces() {
        for &v in m.verts_of(f) {
            around[v as usize].push(f as u32);
        }
    }
    let mut sharp = vec![false; pos.len()];
    for (&(a, b), &k) in &m.marks {
        if k & SHARP != 0 {
            sharp[a as usize] = true;
            sharp[b as usize] = true;
        }
    }
    let limit = cos(rad(60.0));
    let mut out = Vec::with_capacity(m.corner.len());
    for f in 0..m.faces() {
        for &v in m.verts_of(f) {
            if !m.fsmooth[f] {
                out.push(f32s(unit[f]));
                continue;
            }
            let mut sum = [0.0; 3];
            for &g in &around[v as usize] {
                let g = g as usize;
                if g != f && (!m.fsmooth[g] || dot(unit[f], unit[g]) < limit) {
                    continue;
                }
                if g != f && sharp[v as usize] {
                    // Across a marked edge at this point the surface breaks.
                    let mine = m.verts_of(f);
                    let shares_marked = mine.iter().any(|&w| {
                        w != v
                            && m.marks.get(&crate::mesh::edge(v, w)).is_some_and(|k| k & SHARP != 0)
                            && m.verts_of(g).contains(&w)
                    });
                    if shares_marked {
                        continue;
                    }
                }
                sum = add(sum, area[g]);
            }
            out.push(f32s(norm(sum)));
        }
    }
    out
}

/// Whether each connected piece of a closed mesh encloses its volume from the
/// outside. Imported models are often inside out, in whole or in part: then
/// their back faces are all there is to see.
fn faces_outwards(pos: &[V3], tris: &[Tri], mirrored: bool) -> bool {
    let mut piece: Vec<u32> = (0..pos.len() as u32).collect();
    fn root(piece: &mut [u32], mut v: u32) -> u32 {
        while piece[v as usize] != v {
            piece[v as usize] = piece[piece[v as usize] as usize];
            v = piece[v as usize];
        }
        v
    }
    for t in tris {
        let a = root(&mut piece, t.v[0]);
        for &v in &t.v[1..] {
            let b = root(&mut piece, v);
            piece[b as usize] = a;
        }
    }
    let mut volume = vec![0.0f64; pos.len()];
    for t in tris {
        let of = root(&mut piece, t.v[0]);
        // From a point of the piece, so that large coordinates do no harm.
        let [a, b, c] = t.v.map(|v| sub(pos[v as usize], pos[of as usize]));
        volume[of as usize] += dot(a, cross(b, c));
    }
    volume.iter().all(|&v| if mirrored { v <= 0.0 } else { v >= 0.0 })
}

/// `mirrored`: the object is turned inside out by its size, so faces are read
/// the other way round.
pub fn build(eval: &Evaluated, world_pos: &[V3], mirrored: bool) -> Geo {
    let m = &*eval.mesh;
    let area: Vec<V3> = (0..m.faces())
        .into_par_iter()
        .with_min_len(2048)
        .map(|f| {
            let v = m.verts_of(f);
            let mut n = [0.0; 3];
            for i in 0..v.len() {
                let (a, b) = (world_pos[v[i] as usize], world_pos[v[(i + 1) % v.len()] as usize]);
                n[0] += (a[1] - b[1]) * (a[2] + b[2]);
                n[1] += (a[2] - b[2]) * (a[0] + b[0]);
                n[2] += (a[0] - b[0]) * (a[1] + b[1]);
            }
            if mirrored { mul(n, -1.0) } else { n }
        })
        .collect();
    let unit: Vec<V3> = area.par_iter().with_min_len(4096).map(|&n| norm(n)).collect();
    let normals = corner_normals(m, world_pos, &area, &unit);
    let material = |f: usize| eval.mats.get(m.fmat[f] as usize).copied().unwrap_or(eval.mats[0]);

    let mut tris = Vec::with_capacity(m.triangle_count());
    let mut local = Vec::new();
    for f in 0..m.faces() {
        local.clear();
        m.triangulate(f, &mut local);
        let start = m.range(f).start;
        let v = m.verts_of(f);
        for t in &local {
            let c = t.map(|i| start + i as usize);
            tris.push(Tri {
                v: t.map(|i| v[i as usize]),
                n: c.map(|c| normals[c]),
                uv: c.map(|c| m.uvs.first().map_or([0.0; 2], |s| s[c])),
                mat: material(f),
                face: f as u32,
            });
        }
    }
    let list = m.edges().list;
    let closed = !list.is_empty()
        && list.iter().all(|e| e.count == 2)
        && faces_outwards(world_pos, &tris, mirrored);
    let edges = list
        .iter()
        .map(|e| {
            let (f, g) = (e.f[0], if e.count > 1 { e.f[1] } else { e.f[0] });
            let mut flags = 0;
            if e.count == 1 {
                flags |= BORDER;
            }
            if m.marks.get(&(e.a, e.b)).is_some_and(|k| k & SHARP != 0) {
                flags |= MARKED;
            }
            if material(f as usize) != material(g as usize) {
                flags |= MATERIAL;
            }
            Edge {
                v: [e.a, e.b],
                f: [f, g],
                flags,
                bend: dot(unit[f as usize], unit[g as usize]) as f32,
            }
        })
        .collect();
    let faces = (0..m.faces())
        .map(|f| (f32s(unit[f]), f32s(world_pos[m.verts_of(f)[0] as usize])))
        .collect();
    Geo {
        pos: world_pos.iter().map(|&p| f32s(p)).collect(),
        tris,
        edges,
        faces,
        bounds: crate::mesh::bounds(world_pos.iter().copied()).unwrap_or(([0.0; 3], [0.0; 3])),
        closed,
    }
}

/// What a cached geometry was built from.
pub struct Cached {
    eval: Arc<Evaluated>,
    world: Xf,
    bones: Vec<Xf>,
    shapes: Vec<(String, f64)>,
    geo: Arc<Geo>,
}

pub fn geometry(space: &Space, id: u32) -> Result<Arc<Geo>, String> {
    let eval = eval::evaluated(space, id)?;
    let world = space.world(id);
    let skinned = !eval.mesh.skin.is_empty();
    let bones = skinned.then(|| eval::skin_matrices(space, id)).flatten().unwrap_or_default();
    let shapes: Vec<(String, f64)> = if eval.mesh.morphs.is_empty() {
        Vec::new()
    } else {
        crate::rig::shape_weights(space, id).into_iter().collect()
    };
    if let Ok(cache) = space.cache.geometry.lock()
        && let Some(c) = cache.get(&id)
        && Arc::ptr_eq(&c.eval, &eval)
        && c.world == world
        && c.bones == bones
        && c.shapes == shapes
    {
        return Ok(c.geo.clone());
    }
    let posed = eval::posed(space, id)?;
    let geo = Arc::new(build(&posed.eval, &posed.pos, posed.world.det() < 0.0));
    if let Ok(mut cache) = space.cache.geometry.lock() {
        cache.retain(|k, _| space.state.objects.contains_key(k));
        cache.insert(id, Cached { eval, world, bones, shapes, geo: geo.clone() });
    }
    Ok(geo)
}
