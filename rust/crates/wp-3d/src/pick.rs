//! What is under a pixel, and where things of the space fall on the picture
//! (for the viewport: choosing, handles, overlays).

use crate::math::*;
use crate::model::Space;
use crate::render::{Line, View, collect};
use rayon::prelude::*;

#[derive(Clone, Copy, Debug, Default)]
pub struct Hit {
    pub object: u32,
    /// Of the object's mesh after its modifiers.
    pub face: u32,
    /// The point of that face and its edge nearest to the pixel.
    pub vertex: u32,
    pub edge: [u32; 2],
    /// A bone near the pixel, of the figure that was hit or drawn over it; -1:
    /// none.
    pub bone: i32,
    /// The figure that bone belongs to.
    pub bone_object: u32,
    pub point: V3,
    pub normal: V3,
    pub uv: V2,
    /// Metres from the camera.
    pub distance: f64,
}

/// Where a point of the world falls on the picture and how far ahead it is;
/// none behind the camera.
pub fn project(space: &Space, view: &View, p: V3) -> Option<(V2, f64)> {
    let lens = view.lens(space);
    let v = lens.view(p);
    (lens.ortho || v[2] > lens.near).then(|| (lens.screen(v), v[2]))
}

/// Distance from a point to a segment on the picture.
fn segment_distance(p: V2, a: V2, b: V2) -> f64 {
    let (dx, dy) = (b[0] - a[0], b[1] - a[1]);
    let l = (dx * dx + dy * dy).max(1e-12);
    let t = (((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l).clamp(0.0, 1.0);
    (p[0] - a[0] - dx * t).hypot(p[1] - a[1] - dy * t)
}

/// Where the ray meets the triangle: distance and weights of corners 1 and 2.
fn meet(from: V3, dir: V3, t: [V3; 3]) -> Option<(f64, f64, f64)> {
    let (e1, e2) = (sub(t[1], t[0]), sub(t[2], t[0]));
    let p = cross(dir, e2);
    let det = dot(e1, p);
    if det.abs() < 1e-12 {
        return None;
    }
    let s = sub(from, t[0]);
    let u = dot(s, p) / det;
    let q = cross(s, e1);
    let v = dot(dir, q) / det;
    let d = dot(e2, q) / det;
    (u >= -1e-9 && v >= -1e-9 && u + v <= 1.0 + 1e-9 && d > 1e-6).then_some((d, u, v))
}

/// `x`, `y` in pixels of the view. A hit without an object has at most a bone.
pub fn pick(space: &Space, view: &View, x: f64, y: f64) -> Result<Hit, String> {
    let items = collect(space)?;
    let lens = view.lens(space);
    let (from, dir) = lens.ray(x, y);
    let mut hit = Hit { bone: -1, distance: f64::INFINITY, ..Hit::default() };
    let mut best: Option<(f64, f64, f64, usize, usize)> = None;
    for (i, item) in items.iter().enumerate() {
        if space.object(item.object).is_ok_and(|o| o.locked) {
            continue;
        }
        let found = item
            .geo
            .tris
            .par_iter()
            .enumerate()
            .with_min_len(4096)
            .filter_map(|(k, t)| {
                let v = t.v.map(|i| f64s(item.geo.pos[i as usize]));
                meet(from, dir, v).map(|(d, u, v)| (d, u, v, i, k))
            })
            .min_by(|a, b| a.0.total_cmp(&b.0).then(a.4.cmp(&b.4)));
        if let Some(f) = found
            && best.is_none_or(|b| f.0 < b.0)
        {
            best = Some(f);
        }
    }
    let pixel = [x, y];
    if let Some((d, u, v, i, k)) = best {
        let item = &items[i];
        let t = &item.geo.tris[k];
        let p = add(from, mul(dir, d));
        let w = [1.0 - u - v, u, v];
        hit.object = item.object;
        hit.face = t.face;
        hit.point = p;
        hit.normal = norm(f64s(item.geo.faces[t.face as usize].0));
        hit.uv = std::array::from_fn(|a| (0..3).map(|c| w[c] * f64::from(t.uv[c][a])).sum());
        hit.distance = dot(sub(p, lens.eye), lens.ahead);
        let eval = crate::eval::evaluated(space, item.object)?;
        let corners = eval.mesh.verts_of(t.face as usize);
        let screen: Vec<V2> = corners
            .iter()
            .map(|&c| {
                let v = lens.view(f64s(item.geo.pos[c as usize]));
                lens.screen([v[0], v[1], v[2].max(lens.near)])
            })
            .collect();
        let n = corners.len();
        let far = |p: &V2| (p[0] - x).hypot(p[1] - y);
        if let Some(j) = (0..n).min_by(|&a, &b| far(&screen[a]).total_cmp(&far(&screen[b]))) {
            hit.vertex = corners[j];
        }
        let to_edge = |j: usize| segment_distance(pixel, screen[j], screen[(j + 1) % n]);
        if let Some(j) = (0..n).min_by(|&a, &b| to_edge(a).total_cmp(&to_edge(b))) {
            hit.edge = [corners[j], corners[(j + 1) % n]];
        }
    }
    // Bones are drawn over everything, so they are found through everything.
    let mut nearest = 10.0;
    for (&id, o) in &space.state.objects {
        let Some(skel) = &o.skel else { continue };
        if !space.shown(id) || o.locked {
            continue;
        }
        let world = space.world(id);
        for (b, place) in crate::rig::bone_world(space, id).iter().enumerate() {
            let head = project(space, view, world.point(place.t));
            let tail = project(space, view, world.point(place.point(skel.bones[b].tail)));
            if let (Some((a, _)), Some((c, _))) = (head, tail) {
                let d = segment_distance(pixel, a, c);
                if d < nearest {
                    nearest = d;
                    hit.bone = b as i32;
                    hit.bone_object = id;
                }
            }
        }
    }
    Ok(hit)
}

/// Kinds of the overlay lines.
pub const EDGE: u8 = 100;
pub const EDGE_CHOSEN: u8 = 101;
pub const VERTEX: u8 = 102;
pub const VERTEX_CHOSEN: u8 = 103;
pub const FACE_CHOSEN: u8 = 104;
pub const BONE: u8 = 105;

/// The edges, points and chosen parts of an object on the picture, and its
/// bones: for the viewport to draw over the rendering. `object` of each line
/// is the number of the vertex, face or bone it shows (edges: 0).
pub fn overlay(space: &Space, view: &View, id: u32) -> Result<Vec<Line>, String> {
    let lens = view.lens(space);
    let o = space.object(id)?;
    let mut out = Vec::new();
    let screen = |p: V3| {
        let v = lens.view(p);
        (lens.ortho || v[2] > lens.near).then(|| {
            let s = lens.screen(v);
            [s[0] as f32, s[1] as f32]
        })
    };
    let line = |points: Vec<[f32; 2]>, kind: u8, number: u32| Line {
        widths: vec![1.0; points.len()],
        points,
        kind,
        object: number,
    };
    if o.mesh != 0 {
        let posed = crate::eval::posed(space, id)?;
        let mesh = &posed.eval.mesh;
        if mesh.corner.len() > 400_000 {
            return Err("too detailed to show its edges".into());
        }
        let sel = &space.state.sel;
        // The chosen numbers are those of the mesh without modifiers.
        let chosen = sel.obj == id && o.mods.is_empty();
        let points: Vec<Option<[f32; 2]>> = posed.pos.iter().map(|&p| screen(p)).collect();
        if chosen && sel.mode == crate::model::SelMode::Face {
            for &f in &sel.items {
                if (f as usize) < mesh.faces() {
                    let ring: Vec<_> = mesh
                        .verts_of(f as usize)
                        .iter()
                        .filter_map(|&v| points[v as usize])
                        .collect();
                    out.push(line(ring, FACE_CHOSEN, f));
                }
            }
        }
        for e in mesh.edges().list {
            if let (Some(a), Some(b)) = (points[e.a as usize], points[e.b as usize]) {
                let on = chosen && sel.edges.contains(&(e.a, e.b));
                out.push(line(vec![a, b], if on { EDGE_CHOSEN } else { EDGE }, 0));
            }
        }
        if chosen && sel.mode == crate::model::SelMode::Vert {
            for (v, p) in points.iter().enumerate() {
                if let Some(p) = p {
                    let on = sel.items.contains(&(v as u32));
                    out.push(line(vec![*p], if on { VERTEX_CHOSEN } else { VERTEX }, v as u32));
                }
            }
        }
    }
    if let Some(skel) = &o.skel {
        let world = space.world(id);
        for (b, place) in crate::rig::bone_world(space, id).iter().enumerate() {
            if let (Some(a), Some(c)) =
                (screen(world.point(place.t)), screen(world.point(place.point(skel.bones[b].tail))))
            {
                out.push(line(vec![a, c], BONE, b as u32));
            }
        }
    }
    Ok(out)
}
