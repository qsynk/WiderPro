//! Painting on a model: what is painted over a picture of the scene is put
//! onto the textures of what shows there, part by part.

use crate::math::*;
use crate::model::{Picture, Space};
use crate::render::{self, View};
use std::collections::{BTreeMap, BTreeSet};
use std::sync::Arc;

/// The new paint for a texture: colours, and 2 inside a triangle, 1 just
/// beside one, 0 untouched.
type Texture = (Vec<[f32; 4]>, Vec<u8>);

/// Premultiplied colour of the painting at a point of the picture.
fn sample(paint: &[u32], w: usize, h: usize, x: f64, y: f64) -> [f32; 4] {
    let (x, y) = (x - 0.5, y - 0.5);
    let (x0, y0) = (x.floor(), y.floor());
    let (fx, fy) = ((x - x0) as f32, (y - y0) as f32);
    let at = |x: i64, y: i64| {
        let c = paint[y.clamp(0, h as i64 - 1) as usize * w + x.clamp(0, w as i64 - 1) as usize];
        [(c >> 16) & 255, (c >> 8) & 255, c & 255, c >> 24].map(|v| v as f32)
    };
    let (x0, y0) = (x0 as i64, y0 as i64);
    let (a, b, c, d) = (at(x0, y0), at(x0 + 1, y0), at(x0, y0 + 1), at(x0 + 1, y0 + 1));
    std::array::from_fn(|i| {
        (a[i] * (1.0 - fx) + b[i] * fx) * (1.0 - fy) + (c[i] * (1.0 - fx) + d[i] * fx) * fy
    })
}

/// Whether faces share places of the texture, seen on a coarse grid.
fn overlaps(m: &crate::mesh::Mesh) -> bool {
    const N: usize = 128;
    let Some(uv) = m.uvs.first() else { return true };
    let mut owner = vec![usize::MAX; N * N];
    let (mut used, mut twice) = (0usize, 0usize);
    let mut tris = Vec::new();
    for f in 0..m.faces() {
        tris.clear();
        m.triangulate(f, &mut tris);
        let start = m.range(f).start;
        for tri in &tris {
            let t = tri.map(|i| uv[start + i as usize].map(|v| f64::from(v) * N as f64));
            let area = (t[1][0] - t[0][0]) * (t[2][1] - t[0][1])
                - (t[2][0] - t[0][0]) * (t[1][1] - t[0][1]);
            if area.abs() < 1e-9 {
                continue;
            }
            let reach = |axis: usize| {
                let lo = t.iter().map(|c| c[axis]).fold(f64::MAX, f64::min);
                let hi = t.iter().map(|c| c[axis]).fold(f64::MIN, f64::max);
                (lo.clamp(0.0, N as f64 - 1.0) as usize, hi.clamp(0.0, N as f64 - 1.0) as usize)
            };
            let ((x0, x1), (y0, y1)) = (reach(0), reach(1));
            for y in y0..=y1 {
                for x in x0..=x1 {
                    let c = [x as f64 + 0.5, y as f64 + 0.5];
                    let inside = (0..3).all(|i| {
                        let (a, b) = (t[i], t[(i + 1) % 3]);
                        ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])) * area > 0.0
                    });
                    if !inside {
                        continue;
                    }
                    let o = &mut owner[y * N + x];
                    if *o == usize::MAX {
                        *o = f;
                        used += 1;
                    } else if *o != f {
                        twice += 1;
                    }
                }
            }
        }
    }
    twice * 50 > used
}

/// Paints `paint` (premultiplied, of the view's size) onto what is seen under
/// it. Objects get a texture of `side` pixels where they have none. Gives the
/// number of objects that took paint.
pub fn paint_onto(
    space: &mut Space,
    view: &View,
    paint: &[u32],
    side: u32,
) -> Result<usize, String> {
    let (w, h) = (view.width, view.height);
    if paint.len() != w * h {
        return Err("the painting is not of the view's size".into());
    }
    let side = side.clamp(64, 4096) as usize;
    let mut plain = view.clone();
    plain.flags = render::NO_LINES | render::NO_SHADOW | render::DRAFT;
    let seen = render::render(space, &plain, render::ID | render::DEPTH)?;
    let touched: BTreeSet<u32> =
        seen.id.iter().zip(paint).filter(|&(_, &p)| p >> 24 > 0).map(|(&i, _)| i).collect();
    let touched: Vec<u32> =
        touched.into_iter().filter(|id| space.state.objects.contains_key(id)).collect();
    // Every painted object needs a place for each point of it in the texture.
    for &id in &touched {
        let now = crate::eval::modified(space, id)?;
        let o = space.object(id)?;
        let textured = std::iter::once(&o.mat).chain(&o.slots).any(|m| {
            space.state.materials.get(m).is_some_and(|m| space.pictures.contains_key(&m.picture))
        });
        // Places used twice would show every stroke twice (a cube's faces all
        // take the whole picture). A texture that is there keeps its layout.
        if !now.uvs.is_empty() && (textured || !overlaps(&now)) {
            continue;
        }
        let mesh = space.object(id)?.mesh;
        // A mesh of its own, so that copies are not painted with it.
        if space.state.objects.values().filter(|o| o.mesh == mesh).count() > 1 {
            let own = space.mesh_of(id)?.clone();
            let own = space.add_mesh(own);
            space.object_mut(id)?.mesh = own;
        }
        crate::uv::unwrap(space.mesh_mut(id)?, 60.0);
        space.touch();
        if crate::eval::modified(space, id)?.uvs.is_empty() {
            let name = &space.object(id)?.name;
            return Err(format!("apply the modifiers of {name} before painting on it"));
        }
    }
    let lens = view.lens(space);
    let items = render::collect(space)?;
    let mut painted = 0;
    let mut changes: Vec<(u32, u32, Texture)> = Vec::new();
    for item in items.iter().filter(|i| touched.contains(&i.object)) {
        // (colour, 2 inside a triangle, 1 just beside one) per material.
        let mut textures: BTreeMap<u32, Texture> = BTreeMap::new();
        for tri in &item.geo.tris {
            let mat = tri.mat;
            let size = space
                .state
                .materials
                .get(&mat)
                .and_then(|m| space.pictures.get(&m.picture))
                .map_or((side, side), |p| (p.w as usize, p.h as usize));
            let t = tri
                .uv
                .map(|[u, v]| [f64::from(u) * size.0 as f64, (1.0 - f64::from(v)) * size.1 as f64]);
            let area = (t[1][0] - t[0][0]) * (t[2][1] - t[0][1])
                - (t[2][0] - t[0][0]) * (t[1][1] - t[0][1]);
            if area.abs() < 1e-9 {
                continue;
            }
            let p = tri.v.map(|i| f64s(item.geo.pos[i as usize]));
            let reach = |axis: usize, top: usize| {
                let lo = t.iter().map(|c| c[axis]).fold(f64::MAX, f64::min) - 2.0;
                let hi = t.iter().map(|c| c[axis]).fold(f64::MIN, f64::max) + 2.0;
                (lo.max(0.0) as usize, (hi.max(0.0) as usize).min(top))
            };
            let ((x0, x1), (y0, y1)) = (reach(0, size.0 - 1), reach(1, size.1 - 1));
            for y in y0..=y1 {
                for x in x0..=x1 {
                    let c = [x as f64 + 0.5, y as f64 + 0.5];
                    // Barycentric coordinates, and how far outside in texels.
                    let mut q = [0.0; 3];
                    let mut out = 0.0f64;
                    for i in 0..3 {
                        let (a, b) = (t[(i + 1) % 3], t[(i + 2) % 3]);
                        let e = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
                        q[i] = e / area;
                        let length = (b[0] - a[0]).hypot(b[1] - a[1]).max(1e-9);
                        out = out.max(-e * area.signum() / length);
                    }
                    if out > 1.5 {
                        continue;
                    }
                    let rank = if out <= 1e-9 { 2 } else { 1 };
                    let world = add(add(mul(p[0], q[0]), mul(p[1], q[1])), mul(p[2], q[2]));
                    let v = lens.view(world);
                    if v[2] <= lens.near {
                        continue;
                    }
                    let s = lens.screen(v);
                    if !(s[0] >= 0.0 && s[1] >= 0.0 && s[0] < w as f64 && s[1] < h as f64) {
                        continue;
                    }
                    let at = s[1] as usize * w + s[0] as usize;
                    // Only what is in front there.
                    let front = f64::from(seen.depth[at]);
                    if seen.id[at] != item.object || v[2] > front * 1.01 + 0.01 {
                        continue;
                    }
                    let colour = sample(paint, w, h, s[0], s[1]);
                    if colour[3] <= 0.0 {
                        continue;
                    }
                    let texture = textures.entry(mat).or_insert_with(|| {
                        (vec![[0.0; 4]; size.0 * size.1], vec![0; size.0 * size.1])
                    });
                    let n = y * size.0 + x;
                    if rank > texture.1[n] {
                        texture.0[n] = colour;
                        texture.1[n] = rank;
                    }
                }
            }
        }
        if !textures.is_empty() {
            painted += 1;
        }
        changes.extend(textures.into_iter().map(|(mat, t)| (item.object, mat, t)));
    }
    drop(items);
    for (object, mat, (colour, rank)) in changes {
        apply(space, object, mat, side, &colour, &rank)?;
    }
    space.touch();
    Ok(painted)
}

/// Lays the new paint over the texture of one material of one object, giving
/// the object a material and a texture of its own where it shares them.
fn apply(
    space: &mut Space,
    object: u32,
    mat: u32,
    side: usize,
    colour: &[[f32; 4]],
    rank: &[u8],
) -> Result<(), String> {
    let mut m = space.state.materials.get(&mat).cloned().unwrap_or_default();
    let uses = |o: &crate::model::Object| o.mat == mat || o.slots.contains(&mat);
    let shared = space.state.objects.iter().any(|(&id, o)| id != object && o.mesh != 0 && uses(o));
    let old = space.pictures.get(&m.picture).cloned();
    let (pw, ph, mut px) = match &old {
        Some(p) => (p.w, p.h, p.px.clone()),
        None => {
            // The colour goes into the texture; the material turns white, and
            // a shade colour of its own keeps its proportion.
            let base = m.color;
            if let Some(shade) = m.shade {
                let part = |s: u32| {
                    let (a, b) = ((shade >> s) & 255, (base >> s) & 255);
                    (a * 255 / b.max(1)).min(255) << s
                };
                m.shade = Some(part(16) | part(8) | part(0));
            }
            m.color = 0xffffff;
            (side as u32, side as u32, vec![0xff00_0000 | base; side * side])
        }
    };
    if colour.len() != px.len() {
        return Err("the texture changed size".into());
    }
    for ((to, c), &r) in px.iter_mut().zip(colour).zip(rank) {
        if r == 0 {
            continue;
        }
        let keep = 1.0 - c[3] / 255.0;
        let mix = |v: f32, s: u32| {
            ((v + ((*to >> s) & 255) as f32 * keep).round().clamp(0.0, 255.0) as u32) << s
        };
        *to = mix(c[3], 24) | mix(c[0], 16) | mix(c[1], 8) | mix(c[2], 0);
    }
    let picture = if old.is_some() && !shared { m.picture } else { space.new_id() };
    space.pictures.insert(picture, Arc::new(Picture { w: pw, h: ph, px }));
    m.picture = picture;
    if shared {
        let name = space.object(object)?.name.clone();
        let own = space.new_id();
        m.name = format!("{name} paint");
        space.state.materials.insert(own, m);
        let o = space.object_mut(object)?;
        if o.mat == mat {
            o.mat = own;
        }
        for slot in &mut o.slots {
            if *slot == mat {
                *slot = own;
            }
        }
    } else {
        space.state.materials.insert(mat, m);
    }
    Ok(())
}
