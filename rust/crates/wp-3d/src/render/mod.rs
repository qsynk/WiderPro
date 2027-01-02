//! The renderer. It runs on the processor, tile by tile on all cores, and
//! gives the same picture on every system.

pub mod camera;
pub mod geo;
pub mod lines;
pub mod raster;
mod span;

pub use camera::Lens;
pub use geo::{Cached, Geo, geometry};
pub use lines::Line;

use crate::math::*;
use crate::model::{Camera, Light, Material, Picture, Rgb, ShadeMode, Space};
use raster::{SAMPLES, STri, TILE, Tile};
use rayon::prelude::*;
use std::collections::BTreeMap;
use std::sync::Arc;

pub const MAX_SIDE: usize = 8192;
pub const MAX_PIXELS: usize = 40_000_000;

/// Which pictures are wanted.
pub const COLOR: u32 = 1;
/// The base colours alone.
pub const FLAT: u32 = 2;
/// The toon shade alone, to multiply over the flat colours: white where lit.
pub const SHADE: u32 = 4;
/// Cast shadows alone, to multiply: white where none.
pub const SHADOW: u32 = 8;
/// The ink lines alone.
pub const LINES: u32 = 16;
pub const DEPTH: u32 = 32;
pub const NORMAL: u32 = 64;
/// The object number at each pixel.
pub const ID: u32 = 128;
/// Screen space occlusion, grey, to multiply.
pub const AO: u32 = 256;

pub const NO_LINES: u32 = 1;
pub const NO_SHADOW: u32 = 2;
pub const GRID: u32 = 4;
pub const NO_SKY: u32 = 8;
/// One sample per pixel: rough edges, about twice as fast.
pub const DRAFT: u32 = 16;

#[derive(Clone, Debug)]
pub struct View {
    pub width: usize,
    pub height: usize,
    pub flags: u32,
    /// None: the camera of the space.
    pub camera: Option<Camera>,
    /// Line widths are multiplied by this (render size over page size).
    pub line_scale: f64,
}

impl View {
    pub fn new(width: usize, height: usize) -> View {
        View { width, height, flags: 0, camera: None, line_scale: 1.0 }
    }
    pub fn lens(&self, space: &Space) -> Lens {
        Lens::new(self.camera.as_ref().unwrap_or(&space.state.camera), self.width, self.height)
    }
    pub fn check(&self) -> Result<(), String> {
        let ok = (1..=MAX_SIDE).contains(&self.width)
            && (1..=MAX_SIDE).contains(&self.height)
            && self.width * self.height <= MAX_PIXELS;
        ok.then_some(()).ok_or("the picture size is out of range".into())
    }
}

/// Pictures are 0xAARRGGBB with colours multiplied by alpha, rows from the
/// top. Only those asked for are filled.
#[derive(Default)]
pub struct Frame {
    pub color: Vec<u32>,
    pub flat: Vec<u32>,
    pub shade: Vec<u32>,
    pub shadow: Vec<u32>,
    pub lines: Vec<u32>,
    pub normal: Vec<u32>,
    pub id: Vec<u32>,
    pub ao: Vec<u32>,
    /// Metres from the camera; infinite where nothing is.
    pub depth: Vec<f32>,
    /// The lines as paths.
    pub paths: Vec<Line>,
}

pub struct Item {
    pub object: u32,
    pub geo: Arc<Geo>,
    pub lines: bool,
    pub casts: bool,
    /// Number of its first triangle among all.
    first: u32,
}

/// The visible objects as geometry.
pub fn collect(space: &Space) -> Result<Vec<Item>, String> {
    let mut items = Vec::new();
    let mut first = 0u32;
    for (&id, o) in &space.state.objects {
        if o.mesh == 0 || !space.shown(id) {
            continue;
        }
        let geo = geometry(space, id)?;
        let count = geo.tris.len() as u32;
        items.push(Item { object: id, geo, lines: o.lines, casts: o.shadow, first });
        first = first.checked_add(count).ok_or("too many triangles")?;
        if first > 6_000_000 {
            return Err("more than six million triangles".into());
        }
    }
    Ok(items)
}

type Rgba = [f32; 4];

struct Paint {
    base: [f32; 3],
    /// Shade over base.
    shade: [f32; 3],
    alpha: f32,
    mode: ShadeMode,
    steps: u8,
    soft: f32,
    bias: f32,
    emit: bool,
    picture: Option<Arc<Picture>>,
    /// Drawn after the solid ones, mixed with what is behind.
    through: bool,
    /// Its colour depends on more than the sun: every pixel is worked out.
    special: bool,
}

pub(crate) fn rgb(c: u32) -> [f32; 3] {
    [(c >> 16) & 255, (c >> 8) & 255, c & 255].map(|v| v as f32 / 255.0)
}

fn paint(space: &Space, m: &Material, sun_dark: Option<Rgb>) -> Paint {
    let base = rgb(m.color);
    // The usual shade: darker and a little towards blue.
    let shade = match m.shade {
        Some(s) => {
            let s = rgb(s);
            std::array::from_fn(|i| s[i] / base[i].max(1.0 / 255.0))
        }
        // The sun may give the shaded side a colour of its own.
        None => sun_dark.map_or([0.70, 0.67, 0.79], rgb),
    };
    let picture = space.pictures.get(&m.picture).cloned();
    let holes = picture.as_ref().is_some_and(|p| p.px.iter().any(|&p| p >> 24 != 255));
    Paint {
        base,
        shade,
        alpha: m.alpha as f32,
        mode: m.mode,
        steps: m.steps,
        soft: m.soft as f32,
        bias: m.bias as f32,
        emit: m.emit,
        through: holes || m.alpha < 0.999 || m.mode == ShadeMode::Glass,
        special: space.state.env.rim > 0.0 || matches!(m.mode, ShadeMode::Metal | ShadeMode::Glass),
        picture,
    }
}

fn sample_picture(p: &Picture, uv: [f32; 2]) -> Rgba {
    let (w, h) = (p.w as i64, p.h as i64);
    // Texture coordinates run up, picture rows down.
    let x = (uv[0] - uv[0].floor()) * w as f32 - 0.5;
    let v = 1.0 - uv[1];
    let y = (v - v.floor()) * h as f32 - 0.5;
    let (x0, y0) = (x.floor(), y.floor());
    let (fx, fy) = (x - x0, y - y0);
    let at = |x: i64, y: i64| {
        let c = p.px[(y.rem_euclid(h) * w + x.rem_euclid(w)) as usize];
        [(c >> 16) & 255, (c >> 8) & 255, c & 255, c >> 24].map(|v| v as f32 / 255.0)
    };
    let (x0, y0) = (x0 as i64, y0 as i64);
    let (a, b, c, d) = (at(x0, y0), at(x0 + 1, y0), at(x0, y0 + 1), at(x0 + 1, y0 + 1));
    let mix: Rgba = std::array::from_fn(|i| {
        (a[i] * (1.0 - fx) + b[i] * fx) * (1.0 - fy) + (c[i] * (1.0 - fx) + d[i] * fx) * fy
    });
    let al = mix[3].max(1e-6);
    [mix[0] / al, mix[1] / al, mix[2] / al, mix[3]]
}

/// The last shadow map and what it was made of: moving only the camera keeps it.
pub struct KeptShadow {
    casters: Vec<Arc<Geo>>,
    towards: V3,
    size: usize,
    map: Arc<ShadowMap>,
}

fn shadow_map(space: &Space, items: &[Item], towards: V3, size: usize) -> Option<Arc<ShadowMap>> {
    let casters: Vec<Arc<Geo>> = items.iter().filter(|i| i.casts).map(|i| i.geo.clone()).collect();
    if let Ok(kept) = space.cache.shadow.lock()
        && let Some(k) = kept.as_ref()
        && k.size == size
        && k.towards == towards
        && k.casters.len() == casters.len()
        && k.casters.iter().zip(&casters).all(|(a, b)| Arc::ptr_eq(a, b))
    {
        return Some(k.map.clone());
    }
    let map = Arc::new(ShadowMap::new(items, towards, size)?);
    if let Ok(mut kept) = space.cache.shadow.lock() {
        *kept = Some(KeptShadow { casters, towards, size, map: map.clone() });
    }
    Some(map)
}

/// Depth seen from a sun, for cast shadows.
pub struct ShadowMap {
    x: V3,
    y: V3,
    z: V3,
    origin: V2,
    /// Texels per metre.
    scale: f64,
    size: usize,
    /// How far towards the light, per texel; the largest wins.
    depth: Vec<f32>,
    /// The largest and the smallest of each block of texels: most places are
    /// plainly in the light or in the shadow.
    most: Vec<f32>,
    least: Vec<f32>,
}

const BLOCK: usize = 8;

impl ShadowMap {
    fn new(items: &[Item], towards: V3, size: usize) -> Option<ShadowMap> {
        let z = norm(towards);
        let x = perpendicular(z);
        let y = cross(z, x);
        let project = |p: [f32; 3]| {
            let p = f64s(p);
            [dot(p, x), dot(p, y), dot(p, z)]
        };
        let casters: Vec<&Item> = items.iter().filter(|i| i.casts).collect();
        let corners = casters.iter().flat_map(|i| {
            let (lo, hi) = i.geo.bounds;
            (0..8).map(move |k| {
                let p = std::array::from_fn(|a| if k & (1 << a) == 0 { lo[a] } else { hi[a] });
                [dot(p, x), dot(p, y), dot(p, z)]
            })
        });
        let (lo, hi) = crate::mesh::bounds(corners)?;
        let span = (hi[0] - lo[0]).max(hi[1] - lo[1]).max(1e-3);
        let scale = (size as f64 - 4.0) / span;
        let origin = [lo[0] - 2.0 / scale, lo[1] - 2.0 / scale];
        // Triangles sorted into bands of rows, then filled band by band.
        const BAND: usize = 64;
        let mut bands: Vec<Vec<[[f32; 3]; 3]>> = vec![Vec::new(); size.div_ceil(BAND)];
        for item in casters {
            let pts: Vec<[f32; 3]> = item
                .geo
                .pos
                .par_iter()
                .with_min_len(4096)
                .map(|&p| {
                    let q = project(p);
                    [
                        ((q[0] - origin[0]) * scale) as f32,
                        ((q[1] - origin[1]) * scale) as f32,
                        q[2] as f32,
                    ]
                })
                .collect();
            for t in &item.geo.tris {
                let v = t.v.map(|i| pts[i as usize]);
                let low = v[0][1].min(v[1][1]).min(v[2][1]).max(0.0) as usize / BAND;
                let high = v[0][1].max(v[1][1]).max(v[2][1]).max(0.0) as usize / BAND;
                for b in low..=high.min(bands.len() - 1) {
                    bands[b].push(v);
                }
            }
        }
        let mut depth = vec![f32::MIN; size * size];
        depth.par_chunks_mut(size * BAND).enumerate().for_each(|(band, rows)| {
            let top = band * BAND;
            let height = rows.len() / size;
            for t in &bands[band] {
                let tri = STri {
                    x: [t[0][0], t[1][0], t[2][0]],
                    y: [t[0][1], t[1][1], t[2][1]],
                    z: [t[0][2], t[1][2], t[2][2]],
                    w: [1.0; 3],
                    bary: [[0.0; 3]; 3],
                    source: 0,
                    like: 0,
                    even: true,
                };
                let Some(s) = raster::Setup::new(&tri, 0.0, top as f32) else { continue };
                let lo = |v: [f32; 3]| v[0].min(v[1]).min(v[2]).floor().max(0.0);
                let hi = |v: [f32; 3]| v[0].max(v[1]).max(v[2]).ceil().max(0.0);
                let (x0, x1) = (lo(tri.x), hi(tri.x).min(size as f32));
                let y0 = (lo(tri.y) as usize).saturating_sub(top);
                let y1 = (hi(tri.y) as usize).saturating_sub(top).min(height);
                let z = tri.z.map(|z| z * s.inv_area);
                let step = s.a[0] * z[0] + s.a[1] * z[1] + s.a[2] * z[2];
                for y in y0..y1 {
                    let py = y as f32 + 0.5;
                    let r: [f32; 3] = std::array::from_fn(|i| s.b[i] * py + s.c[i]);
                    // Where all three edge functions are positive in this row.
                    let (mut from, mut to) = (x0, x1);
                    for i in 0..3 {
                        if s.a[i] > 0.0 {
                            from = from.max(-r[i] / s.a[i] - 0.5);
                        } else if s.a[i] < 0.0 {
                            to = to.min(-r[i] / s.a[i] + 0.5);
                        } else if r[i] < 0.0 {
                            to = 0.0;
                        }
                    }
                    let (from, to) = (from.max(0.0).ceil() as usize, to.max(0.0) as usize);
                    if from >= to.min(size) {
                        continue;
                    }
                    let px = from as f32 + 0.5;
                    let base: f32 = (0..3).map(|i| (s.a[i] * px + r[i]) * z[i]).sum();
                    let row = &mut rows[y * size + from..y * size + to.min(size)];
                    for (k, slot) in row.iter_mut().enumerate() {
                        *slot = slot.max(base + step * k as f32);
                    }
                }
            }
        });
        let blocks = size.div_ceil(BLOCK);
        let mut most = vec![f32::MIN; blocks * blocks];
        most.par_chunks_mut(blocks).enumerate().for_each(|(by, row)| {
            let rows = depth.chunks(size).skip(by * BLOCK).take(BLOCK);
            for line in rows {
                for (m, texels) in row.iter_mut().zip(line.chunks(BLOCK)) {
                    *m = texels.iter().fold(*m, |a, &b| a.max(b));
                }
            }
        });
        let mut least = vec![f32::MAX; blocks * blocks];
        least.par_chunks_mut(blocks).enumerate().for_each(|(by, row)| {
            let rows = depth.chunks(size).skip(by * BLOCK).take(BLOCK);
            for line in rows {
                for (m, texels) in row.iter_mut().zip(line.chunks(BLOCK)) {
                    *m = texels.iter().fold(*m, |a, &b| a.min(b));
                }
            }
        });
        Some(ShadowMap { x, y, z, origin, scale, size, depth, most, least })
    }

    /// Column and row in the map and the distance towards the light.
    fn spot(&self, p: V3, normal: V3) -> [f32; 3] {
        let texel = 1.0 / self.scale;
        // Off the surface, so that it does not shade itself.
        let p = add(p, mul(normal, texel * 1.5));
        [
            ((dot(p, self.x) - self.origin[0]) * self.scale - 0.5) as f32,
            ((dot(p, self.y) - self.origin[1]) * self.scale - 0.5) as f32,
            (dot(p, self.z) + texel * 1.5) as f32,
        ]
    }

    /// 1 in the light, 0 in shadow.
    fn lit(&self, p: V3, normal: V3, soft: f32) -> f32 {
        self.lit_at(self.spot(p, normal), soft)
    }

    #[inline(always)]
    fn lit_at(&self, [u, v, z]: [f32; 3], soft: f32) -> f32 {
        let r = 1 + (soft * 3.0) as i64;
        let (u0, v0) = (u.floor(), v.floor());
        let (fx, fy) = (u - u0, v - v0);
        let (u0, v0) = (u0 as i64, v0 as i64);
        let n = self.size as i64;
        // Nothing near stands between this point and the sun.
        let block = |v: i64| (v.clamp(0, n - 1) as usize) / BLOCK;
        let blocks = self.size.div_ceil(BLOCK);
        if [block(v0 - r), block(v0 + r + 1)].iter().all(|&by| {
            [block(u0 - r), block(u0 + r + 1)].iter().all(|&bx| self.most[by * blocks + bx] <= z)
        }) {
            return 1.0;
        }
        let open = |x: i64, y: i64| {
            x < 0 || y < 0 || x >= n || y >= n || self.depth[(y * n + x) as usize] <= z
        };
        // Far from a shadow's border the corners of the patch agree.
        let probes = [
            open(u0 - r, v0 - r),
            open(u0 + r + 1, v0 - r),
            open(u0 - r, v0 + r + 1),
            open(u0 + r + 1, v0 + r + 1),
            open(u0, v0),
        ];
        if probes.iter().all(|&p| p) {
            return 1.0;
        }
        if probes.iter().all(|&p| !p) {
            return 0.0;
        }
        let (mut sum, mut total) = (0.0f32, 0.0f32);
        for dy in -r..=r + 1 {
            let wy = if dy == -r {
                1.0 - fy
            } else if dy == r + 1 {
                fy
            } else {
                1.0
            };
            for dx in -r..=r + 1 {
                let wx = if dx == -r {
                    1.0 - fx
                } else if dx == r + 1 {
                    fx
                } else {
                    1.0
                };
                let (x, y) = (u0 + dx, v0 + dy);
                let open =
                    x < 0 || y < 0 || x >= n || y >= n || self.depth[(y * n + x) as usize] <= z;
                sum += if open { wx * wy } else { 0.0 };
                total += wx * wy;
            }
        }
        // Back to a clear border, as drawn, with `soft` for its width.
        let k = (soft * 0.5).max(0.12);
        smoothstep(0.5 - k, 0.5 + k, sum / total)
    }
}

fn smoothstep(a: f32, b: f32, x: f32) -> f32 {
    let t = ((x - a) / (b - a).max(1e-6)).clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

struct Lamp {
    pos: V3,
    range: f64,
    color: [f32; 3],
    /// Of a spot: where it looks, and the cosines of the outer and inner edge.
    spot: Option<(V3, f32, f32)>,
    /// Of a window: across, up, the way it faces, and half its size.
    window: Option<(V3, V3, V3, f64, f64)>,
    only: Vec<u32>,
    dark: Option<[f32; 3]>,
}

impl Lamp {
    fn new(l: &Light) -> Lamp {
        let k = l.strength as f32;
        let spot = (l.cone > 0.0).then(|| {
            let half = rad(l.cone * 0.5);
            (norm(sub(l.aim, l.pos)), cos(half) as f32, cos(half * 0.75) as f32)
        });
        let window = (l.window[0] > 0.0 && l.window[1] > 0.0).then(|| {
            let face = l.towards();
            let flat = [face[0], 0.0, face[2]];
            let across =
                if len(flat) > 1e-6 { norm(cross([0.0, 1.0, 0.0], flat)) } else { [1.0, 0.0, 0.0] };
            (across, cross(face, across), face, l.window[0] * 0.5, l.window[1] * 0.5)
        });
        Lamp {
            pos: l.pos,
            range: l.range,
            color: rgb(l.color).map(|v| v * k),
            spot,
            window,
            only: l.only.clone(),
            dark: l.dark.map(rgb),
        }
    }

    /// Adds this light to a surface of colour `flat` at `p` with normal `n`.
    fn shine(&self, color: &mut [f32; 3], flat: [f32; 3], n: V3, p: V3, paint: &Paint) {
        // A window shines from its nearest point, and only forwards.
        let from = match self.window {
            Some((across, up, face, w, h)) => {
                let d = sub(p, self.pos);
                if dot(d, face) <= 0.0 {
                    return;
                }
                let x = dot(d, across).clamp(-w, w);
                let y = dot(d, up).clamp(-h, h);
                add(self.pos, add(mul(across, x), mul(up, y)))
            }
            None => self.pos,
        };
        let to = sub(from, p);
        let d = len(to);
        if d >= self.range {
            return;
        }
        let way = norm(to);
        let mut beam = 1.0;
        if let Some((look, outer, inner)) = self.spot {
            beam = smoothstep(outer, inner, -dot(way, look) as f32);
            if beam <= 0.0 {
                return;
            }
        }
        let mut k = dot(n, way) as f32;
        // A wide light reaches a little round a form.
        if self.window.is_some() {
            k = (k + 0.3) / 1.3;
        }
        k = k.max(0.0);
        if paint.mode == ShadeMode::Toon {
            k = smoothstep(0.05 - paint.soft, 0.05 + paint.soft.max(0.004), k);
        }
        let fade = (1.0 - (d / self.range) * (d / self.range)) as f32;
        if let Some(dark) = self.dark {
            let away = (1.0 - k) * fade * beam;
            for i in 0..3 {
                color[i] += (color[i] * dark[i] - color[i]) * away;
            }
        }
        for i in 0..3 {
            color[i] += flat[i] * self.color[i] * k * fade * beam;
        }
    }
}

struct Scene<'a> {
    items: &'a [Item],
    paints: BTreeMap<u32, Paint>,
    plain: Paint,
    lens: Lens,
    sun: Option<(V3, [f32; 3], bool)>,
    lamps: Vec<Lamp>,
    shadows: Option<Arc<ShadowMap>>,
    ambient: f32,
    soft: f32,
    strength: f32,
    rim: (f32, f32, [f32; 3]),
}

/// What a surface looks like at a point.
#[derive(Clone, Copy, Default)]
struct Surface {
    color: [f32; 3],
    flat: [f32; 3],
    shade: [f32; 3],
    shadow: [f32; 3],
    alpha: f32,
    normal: [f32; 3],
    distance: f32,
    object: u32,
}

/// What is the same all over one screen triangle.
#[derive(Clone, Copy)]
struct Context<'a> {
    /// The three corners in the shadow map.
    spots: [[f32; 3]; 3],
    /// Screen barycentrics for corners 0 and 1: `a * x + b * y`, counted from
    /// corner 2, where both are 0. (From the corner of the picture the numbers
    /// of a small triangle would lose their last digits.)
    edge: [[f32; 2]; 2],
    corner: [f32; 2],
    w: [f32; 3],
    object: u32,
    paint: &'a Paint,
    /// At the three screen corners.
    pos: [[f32; 3]; 3],
    normal: [[f32; 3]; 3],
    uv: [[f32; 2]; 3],
    /// Of the flat face, towards the eye.
    face: V3,
    /// Normals turn round: the face is seen from behind.
    back: bool,
    /// When nothing but the cast shadow changes from pixel to pixel.
    flat: Option<(Surface, [f32; 3], f32)>,
}

impl<'a> Scene<'a> {
    fn locate(&self, source: u32) -> (&'a Item, &'a geo::Tri) {
        let i = self.items.partition_point(|i| i.first <= source) - 1;
        let item = &self.items[i];
        (item, &item.geo.tris[(source - item.first) as usize])
    }

    fn context<'s>(&'s self, t: &STri) -> Context<'s>
    where
        'a: 's,
    {
        let [x0, x1, x2] = t.x;
        let [y0, y1, y2] = t.y;
        let area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
        let k = 1.0 / area;
        let edge = [[(y1 - y2) * k, (x2 - x1) * k], [(y2 - y0) * k, (x0 - x2) * k]];
        let (item, tri) = self.locate(t.source);
        let paint = self.paints.get(&tri.mat).unwrap_or(&self.plain);
        let mix = |b: [f32; 3], v: [[f32; 3]; 3]| -> [f32; 3] {
            std::array::from_fn(|i| b[0] * v[0][i] + b[1] * v[1][i] + b[2] * v[2][i])
        };
        let corners = tri.v.map(|v| item.geo.pos[v as usize]);
        let pos = t.bary.map(|b| mix(b, corners));
        let normal = t.bary.map(|b| mix(b, tri.n));
        let uv = t.bary.map(|b| -> [f32; 2] {
            std::array::from_fn(|i| b[0] * tri.uv[0][i] + b[1] * tri.uv[1][i] + b[2] * tri.uv[2][i])
        });
        let lens = &self.lens;
        let mut face = f64s(item.geo.faces[tri.face as usize].0);
        let to_eye =
            if lens.ortho { mul(lens.ahead, -1.0) } else { sub(lens.eye, f64s(corners[0])) };
        let back = dot(face, to_eye) < 0.0;
        if back {
            face = mul(face, -1.0);
        }
        let spots = match &self.shadows {
            Some(map) => pos.map(|p| map.spot(f64s(p), face)),
            None => [[0.0; 3]; 3],
        };
        let mut c = Context {
            spots,
            edge,
            corner: [x2, y2],
            w: t.w,
            object: item.object,
            paint,
            pos,
            normal,
            uv,
            face,
            back,
            flat: None,
        };
        let even = tri.n[0] == tri.n[1] && tri.n[1] == tri.n[2];
        if even && paint.picture.is_none() && self.lamps.is_empty() && !paint.special {
            let mut n = norm(f64s(tri.n[0]));
            if back {
                n = mul(n, -1.0);
            }
            // The colour in the light and in a cast shadow.
            let lit = self.level(paint, n);
            let full = self.compose(&c, n, None, paint.base, paint.alpha, lit, 1.0);
            let dark = self.compose(&c, n, None, paint.base, paint.alpha, lit, 0.0);
            let ndl = self.sun.map_or(0.0, |(dir, ..)| dot(n, dir) as f32);
            c.flat = Some((full, dark.color, ndl));
        }
        c
    }

    /// How much light a surface with normal `n` gets from the sun: 0 to 1, in
    /// steps for drawn shading.
    fn level(&self, paint: &Paint, n: V3) -> f32 {
        let Some((dir, ..)) = self.sun else { return 1.0 };
        if paint.emit {
            return 1.0;
        }
        self.level_at(paint, dot(n, dir) as f32)
    }

    /// The same for the cosine of the angle to the sun.
    #[inline(always)]
    fn level_at(&self, paint: &Paint, ndl: f32) -> f32 {
        match paint.mode {
            ShadeMode::Flat => 1.0,
            ShadeMode::Smooth => ndl.max(0.0),
            ShadeMode::Metal | ShadeMode::Glass => {
                let x = ndl - paint.bias * 0.9;
                smoothstep(0.05, 0.11, x)
            }
            ShadeMode::Toon => {
                let steps = paint.steps.clamp(1, 4);
                if steps == 1 {
                    return 1.0;
                }
                let x = ndl - paint.bias * 0.9;
                let soft = paint.soft.max(0.004);
                let sum: f32 = (0..steps - 1)
                    .map(|k| {
                        let at = 0.08 + f32::from(k) * 0.72 / f32::from(steps - 1);
                        smoothstep(at - soft, at + soft, x)
                    })
                    .sum();
                sum / f32::from(steps - 1)
            }
        }
    }

    /// Bands as drawn on metal, from the way the eye's ray is thrown back: sky
    /// above, a dark horizon, a little light from below, and the sun's glint.
    fn metal(
        &self,
        flat: [f32; 3],
        dark: [f32; 3],
        n: V3,
        to_eye: V3,
        light: [f32; 3],
        cast: f32,
    ) -> [f32; 3] {
        let back = sub(mul(n, 2.0 * dot(n, to_eye)), to_eye);
        let t = back[1] as f32;
        let sky = smoothstep(0.38, 0.44, t);
        let horizon = smoothstep(-0.28, -0.22, t) * (1.0 - smoothstep(-0.01, 0.05, t));
        let glint =
            self.sun.map_or(0.0, |(dir, ..)| smoothstep(0.93, 0.95, dot(back, dir) as f32) * cast);
        std::array::from_fn(|i| {
            let mut v = flat[i] * light[i];
            v += (1.0 - v) * 0.5 * sky;
            v += (dark[i] * 0.6 - v) * horizon;
            v += (dark[i] - v) * (1.0 - cast);
            v + (1.0 - v) * glint
        })
    }

    /// Glass as drawn: nearly clear in the middle, stronger towards the rim,
    /// with two slanting streaks and the sun's glint.
    fn glass(
        &self,
        flat: [f32; 3],
        alpha: f32,
        n: V3,
        p: V3,
        to_eye: V3,
        facing: f32,
    ) -> ([f32; 3], f32) {
        let lens = &self.lens;
        let turned = 1.0 - facing.abs().min(1.0);
        let across = (dot(p, lens.right) + dot(p, lens.up)) as f32 * 1.1;
        let at = across - across.floor();
        let band =
            |a: f32, b: f32| smoothstep(a - 0.01, a, at) * (1.0 - smoothstep(b, b + 0.01, at));
        let back = sub(mul(n, 2.0 * dot(n, to_eye)), to_eye);
        let glint = self.sun.map_or(0.0, |(dir, ..)| smoothstep(0.93, 0.95, dot(back, dir) as f32));
        let shine = (band(0.10, 0.22) * 0.7 + band(0.28, 0.32) * 0.7).max(glint);
        let color = std::array::from_fn(|i| {
            let v = flat[i] + (1.0 - flat[i]) * 0.35;
            v + (1.0 - v) * shine
        });
        let see = 0.18 + 0.65 * turned * turned;
        (color, alpha * (see + (0.85 - see).max(0.0) * shine))
    }

    /// The surface for a light level and a cast shadow (1: none). `p`: for the
    /// lamps.
    #[allow(clippy::too_many_arguments)]
    fn compose(
        &self,
        c: &Context,
        n: V3,
        p: Option<V3>,
        flat: [f32; 3],
        mut alpha: f32,
        mut lit: f32,
        mut cast: f32,
    ) -> Surface {
        let paint = c.paint;
        let mut light = self.sun.map_or([1.0; 3], |s| s.1);
        if paint.emit || paint.mode == ShadeMode::Flat {
            lit = 1.0;
            cast = 1.0;
            light = [1.0; 3];
        }
        // Under a dim sun the shaded side is no brighter than the lit one.
        let dim = light[0].max(light[1]).max(light[2]).min(1.0);
        let shade_color: [f32; 3] =
            std::array::from_fn(|i| (flat[i] * paint.shade[i]).min(1.0) * dim);
        let mut color: [f32; 3] = match paint.mode {
            ShadeMode::Smooth if !paint.emit => {
                let k = self.ambient + (1.0 - self.ambient) * lit * cast;
                std::array::from_fn(|i| flat[i] * k * light[i])
            }
            _ => {
                let level = lit.min(cast);
                std::array::from_fn(|i| {
                    shade_color[i] + (flat[i] * light[i] - shade_color[i]) * level
                })
            }
        };
        if let Some(p) = p.filter(|_| !paint.emit) {
            let lens = &self.lens;
            let to_eye = if lens.ortho { mul(lens.ahead, -1.0) } else { norm(sub(lens.eye, p)) };
            let facing = dot(n, to_eye) as f32;
            match paint.mode {
                ShadeMode::Metal => {
                    color = self.metal(flat, shade_color, n, to_eye, light, cast);
                }
                ShadeMode::Glass => {
                    (color, alpha) = self.glass(flat, alpha, n, p, to_eye, facing);
                }
                _ => {}
            }
            for lamp in &self.lamps {
                if lamp.only.is_empty() || lamp.only.contains(&c.object) {
                    lamp.shine(&mut color, flat, n, p, paint);
                }
            }
            let (rim, width, tint) = self.rim;
            if rim > 0.0 && paint.mode != ShadeMode::Glass {
                let edge = rim * (1.0 - smoothstep(width - 0.03, width + 0.03, facing.abs()));
                for i in 0..3 {
                    color[i] += (tint[i] - color[i]) * edge;
                }
            }
        }
        let ratio = |k: f32| -> [f32; 3] {
            std::array::from_fn(|i| paint.shade[i].min(1.0) + (1.0 - paint.shade[i].min(1.0)) * k)
        };
        let lens = &self.lens;
        let view_n = [dot(n, lens.right), dot(n, lens.up), -dot(n, lens.ahead)];
        Surface {
            color: color.map(|v| v.clamp(0.0, 1.0)),
            flat,
            shade: ratio(lit.clamp(0.0, 1.0)),
            shadow: ratio(cast),
            alpha,
            normal: f32s(view_n),
            distance: 0.0,
            object: c.object,
        }
    }

    /// The surface of a screen triangle at pixel position (x, y).
    fn surface(&self, c: &Context, x: f32, y: f32) -> Surface {
        let (x, y) = (x - c.corner[0], y - c.corner[1]);
        let at = |e: [f32; 2]| e[0] * x + e[1] * y;
        let (l0, l1) = (at(c.edge[0]), at(c.edge[1]));
        let mut l = [l0, l1, 1.0 - l0 - l1];
        // A pixel centre beside a sliver takes the nearest point of it.
        if !(l[0] >= 0.0 && l[1] >= 0.0 && l[2] >= 0.0) {
            l = l.map(|v| if v.is_finite() { v.max(0.0) } else { 1.0 / 3.0 });
            let sum = (l[0] + l[1] + l[2]).max(1e-9);
            l = l.map(|v| v / sum);
        }
        let mut q: [f32; 3] = std::array::from_fn(|i| l[i] * c.w[i]);
        let w = (q[0] + q[1] + q[2]).max(1e-12);
        q = q.map(|v| v / w);
        let mix = |v: &[[f32; 3]; 3]| -> [f32; 3] {
            std::array::from_fn(|i| q[0] * v[0][i] + q[1] * v[1][i] + q[2] * v[2][i])
        };
        let lens = &self.lens;
        let point = || f64s(mix(&c.pos));
        let distance =
            if lens.ortho { dot(sub(point(), lens.eye), lens.ahead) as f32 } else { 1.0 / w };
        let cast_at = |p: V3| match (&self.shadows, self.sun) {
            (Some(map), Some((_, _, true))) => {
                1.0 - (1.0 - map.lit(p, c.face, self.soft)) * self.strength
            }
            _ => 1.0,
        };
        if let Some((full, dark, ndl)) = c.flat {
            let mut s = full;
            if self.shadows.is_some() && ndl > -0.1 {
                let cast = cast_at(point());
                if cast < 1.0 && c.paint.mode != ShadeMode::Flat && !c.paint.emit {
                    // Between the two colours worked out for this triangle.
                    let level = level_of_cast(c.paint, &full, cast);
                    s.color = std::array::from_fn(|i| dark[i] + (full.color[i] - dark[i]) * level);
                    let shade = c.paint.shade.map(|v| v.min(1.0));
                    s.shadow = std::array::from_fn(|i| shade[i] + (1.0 - shade[i]) * cast);
                }
            }
            s.distance = distance;
            return s;
        }
        let paint = c.paint;
        let p = point();
        let mut n = norm(f64s(mix(&c.normal)));
        if c.back {
            n = mul(n, -1.0);
        }
        let mut flat = paint.base;
        let mut alpha = paint.alpha;
        if let Some(picture) = &paint.picture {
            let uv: [f32; 2] =
                std::array::from_fn(|i| q[0] * c.uv[0][i] + q[1] * c.uv[1][i] + q[2] * c.uv[2][i]);
            let t = sample_picture(picture, uv);
            flat = std::array::from_fn(|i| flat[i] * t[i]);
            alpha *= t[3];
        }
        let casts = self.sun.is_some_and(|(dir, ..)| dot(n, dir) > -0.1);
        let cast = if casts { cast_at(p) } else { 1.0 };
        let mut s = self.compose(c, n, Some(p), flat, alpha, self.level(paint, n), cast);
        s.distance = distance;
        s
    }
}

/// Where between the colour in full shadow and in full light a partly cast
/// shadow lies.
fn level_of_cast(paint: &Paint, full: &Surface, cast: f32) -> f32 {
    if paint.mode == ShadeMode::Smooth {
        return cast;
    }
    // Toon shading takes the darker of its own level and the shadow.
    let shade = paint.shade[0].min(1.0);
    let lit = if shade < 1.0 { (full.shade[0] - shade) / (1.0 - shade) } else { 1.0 };
    if lit <= 0.0 { 1.0 } else { (cast / lit).min(1.0) }
}

/// Screen triangles of the solid and of the see-through surfaces.
#[derive(Default)]
struct Screen {
    tris: Vec<STri>,
    /// Width of the picture.
    width: usize,
    /// Per tile: numbers into `tris`.
    solid: Vec<Vec<u32>>,
    through: Vec<Vec<u32>>,
}

/// Transforms, culls, clips and sorts the triangles into tiles.
fn setup(scene: &Scene, across: usize, down: usize) -> Screen {
    let lens = &scene.lens;
    let mut screen = Screen {
        tris: Vec::new(),
        width: lens.width,
        solid: vec![Vec::new(); across * down],
        through: vec![Vec::new(); across * down],
    };
    // Objects and materials in numbers that fit together into one.
    let kinds: BTreeMap<u32, u32> = scene.paints.keys().copied().zip(1..).collect();
    for (number, item) in scene.items.iter().enumerate() {
        let geo = &item.geo;
        let view: Vec<V3> =
            geo.pos.par_iter().with_min_len(4096).map(|&p| lens.view(f64s(p))).collect();
        let (lo, hi) = geo.bounds;
        let outside = lens.ortho || (0..3).any(|i| lens.eye[i] < lo[i] || lens.eye[i] > hi[i]);
        let cull = geo.closed && outside;
        type Found = (STri, [usize; 4], bool);
        let parts: Vec<Vec<Found>> = geo
            .tris
            .par_chunks(2048)
            .enumerate()
            .map(|(chunk, tris)| {
                let mut out: Vec<Found> = Vec::with_capacity(tris.len());
                for (k, tri) in tris.iter().enumerate() {
                    let source = item.first + (chunk * 2048 + k) as u32;
                    let paint = scene.paints.get(&tri.mat).unwrap_or(&scene.plain);
                    if cull && !paint.through {
                        let (n, p) = geo.faces[tri.face as usize];
                        let away = if lens.ortho {
                            dot(f64s(n), lens.ahead) >= 0.0
                        } else {
                            dot(f64s(n), sub(lens.eye, f64s(p))) <= 0.0
                        };
                        if away {
                            continue;
                        }
                    }
                    let v = tri.v.map(|i| view[i as usize]);
                    // Cut away what is nearer than the near plane.
                    let mut room = [([0.0; 3], [0.0f32; 3]); 4];
                    let mut count = 0;
                    let mut push = |p: (V3, [f32; 3])| {
                        room[count] = p;
                        count += 1;
                    };
                    for i in 0..3 {
                        let j = (i + 1) % 3;
                        let mut bi = [0.0; 3];
                        bi[i] = 1.0;
                        let (a, b) = (v[i], v[j]);
                        if a[2] >= lens.near {
                            push((a, bi));
                        }
                        if (a[2] >= lens.near) != (b[2] >= lens.near) {
                            let t = (lens.near - a[2]) / (b[2] - a[2]);
                            let mut bm = [0.0; 3];
                            bm[i] = 1.0 - t as f32;
                            bm[j] = t as f32;
                            push((lerp(a, b, t), bm));
                        }
                    }
                    let poly = &room[..count];
                    for i in 1..poly.len().saturating_sub(1) {
                        let c = [poly[0], poly[i], poly[i + 1]];
                        let s = c.map(|c| lens.screen(c.0));
                        let t = STri {
                            x: s.map(|s| s[0] as f32),
                            y: s.map(|s| s[1] as f32),
                            z: c.map(|c| lens.depth(c.0[2])),
                            w: c.map(|c| if lens.ortho { 1.0 } else { (1.0 / c.0[2]) as f32 }),
                            bary: c.map(|c| c.1),
                            source,
                            like: (number * (kinds.len() + 1)) as u32
                                + kinds.get(&tri.mat).copied().unwrap_or(0),
                            even: tri.n[0] == tri.n[1] && tri.n[1] == tri.n[2],
                        };
                        let min = |v: [f32; 3]| v[0].min(v[1]).min(v[2]);
                        let max = |v: [f32; 3]| v[0].max(v[1]).max(v[2]);
                        let (x0, x1, y0, y1) = (min(t.x), max(t.x), min(t.y), max(t.y));
                        if !(x1 > 0.0 && y1 > 0.0)
                            || x0 >= lens.width as f32
                            || y0 >= lens.height as f32
                        {
                            continue;
                        }
                        let tile = |v: f32, n: usize| ((v.max(0.0) as usize) / TILE).min(n - 1);
                        let range =
                            [tile(x0, across), tile(x1, across), tile(y0, down), tile(y1, down)];
                        out.push((t, range, paint.through));
                    }
                }
                out
            })
            .collect();
        for (t, [x0, x1, y0, y1], through) in parts.into_iter().flatten() {
            let n = screen.tris.len() as u32;
            screen.tris.push(t);
            let bins = if through { &mut screen.through } else { &mut screen.solid };
            for y in y0..=y1 {
                for x in x0..=x1 {
                    bins[y * across + x].push(n);
                }
            }
        }
    }
    screen
}

const PIXELS: usize = TILE * TILE;

/// Where within a pixel its colour is worked out: in the middle of the samples,
/// so that it lies within every triangle that all of them see.
fn spot(samples: usize) -> [f32; 2] {
    if samples == 1 { SAMPLES[0] } else { [0.5; 2] }
}

/// The buffers one tile is worked out in. Each thread keeps one set, so that
/// drawing does not ask the system for memory again and again.
struct Scratch {
    tile: Tile,
    color: Vec<[f32; 4]>,
    flat: Vec<[f32; 4]>,
    shade: Vec<[f32; 4]>,
    shadow: Vec<[f32; 4]>,
    normal: Vec<[f32; 3]>,
    object: Vec<u32>,
    near: Vec<f32>,
    far: Vec<f32>,
    coverage: Vec<f32>,
    /// Colours per sample, only where see-through surfaces are mixed in.
    layered: Vec<[f32; 4]>,
}

impl Scratch {
    fn new() -> Scratch {
        Scratch {
            tile: Tile::default(),
            color: vec![[0.0; 4]; PIXELS],
            flat: vec![[0.0; 4]; PIXELS],
            shade: vec![[0.0; 4]; PIXELS],
            shadow: vec![[0.0; 4]; PIXELS],
            normal: vec![[0.0; 3]; PIXELS],
            object: vec![0; PIXELS],
            near: vec![0.0; PIXELS],
            far: vec![0.0; PIXELS],
            coverage: vec![0.0; PIXELS],
            layered: Vec::new(),
        }
    }
}

thread_local! {
    static SCRATCH: std::cell::RefCell<Option<Box<Scratch>>> =
        const { std::cell::RefCell::new(None) };
}

/// A row of tiles of the output pictures. Lists that are not wanted are empty.
struct Band<'a> {
    color: &'a mut [u32],
    flat: &'a mut [u32],
    shade: &'a mut [u32],
    shadow: &'a mut [u32],
    normal: &'a mut [u32],
    id: &'a mut [u32],
    near: &'a mut [f32],
    far: &'a mut [f32],
    normals: &'a mut [[f32; 3]],
}

#[allow(clippy::too_many_arguments)]
fn render_tile(
    scene: &Scene,
    screen: &Screen,
    index: usize,
    across: usize,
    samples: usize,
    wide: bool,
    scratch: &mut Scratch,
    band: &mut Band,
) {
    let (solid, through) = (&screen.solid[index], &screen.through[index]);
    if solid.is_empty() && through.is_empty() {
        return;
    }
    let (ox, oy) = ((index % across) * TILE, (index / across) * TILE);
    scratch.tile.z.fill(0.0);
    scratch.tile.id.fill(0);
    let Scratch { tile, color, flat, shade, shadow, normal, object, near, far, coverage, layered } =
        scratch;
    for &i in solid {
        raster::draw(tile, &screen.tris[i as usize], i + 1, ox, oy, wide);
    }
    layered.clear();
    if !through.is_empty() {
        layered.resize(PIXELS * samples, [0.0; 4]);
    }
    let share = 1.0 / samples as f32;
    let spot = spot(samples);
    // The last triangles seen, by number.
    const KEPT: usize = 128;
    let mut known: Vec<Option<(u32, Context)>> = vec![None; KEPT];
    let mut seen = |id: u32, x: f32, y: f32| {
        let slot = &mut known[id as usize % KEPT];
        let context = match slot {
            Some((known, c)) if *known == id => c,
            _ => {
                let c = scene.context(&screen.tris[id as usize - 1]);
                &mut slot.insert((id, c)).1
            }
        };
        scene.surface(context, x, y)
    };
    let four = |c: [f32; 3], a: f32| [c[0] * a, c[1] * a, c[2] * a, a];
    for y in 0..TILE {
        for x in 0..TILE {
            let p = y * TILE + x;
            let mut ids = [0u32; 4];
            for (s, id) in ids.iter_mut().enumerate().take(samples) {
                *id = tile.id[s * PIXELS + p];
            }
            let (cx, cy) = ((ox + x) as f32 + spot[0], (oy + y) as f32 + spot[1]);
            let first = ids[0];
            // Most pixels lie within one triangle, or none.
            if ids[1..samples].iter().all(|&i| i == first) {
                if first == 0 {
                    color[p] = [0.0; 4];
                    flat[p] = [0.0; 4];
                    shade[p] = [0.0; 4];
                    shadow[p] = [0.0; 4];
                    normal[p] = [0.0; 3];
                    object[p] = 0;
                    near[p] = f32::INFINITY;
                    far[p] = f32::INFINITY;
                    coverage[p] = 0.0;
                } else {
                    let f = seen(first, cx, cy);
                    color[p] = four(f.color, 1.0);
                    flat[p] = four(f.flat, 1.0);
                    shade[p] = four(f.shade, 1.0);
                    shadow[p] = four(f.shadow, 1.0);
                    normal[p] = f.normal;
                    object[p] = f.object;
                    near[p] = f.distance;
                    far[p] = f.distance;
                    coverage[p] = 1.0;
                }
                if !layered.is_empty() {
                    for t in 0..samples {
                        layered[t * PIXELS + p] = color[p];
                    }
                }
                continue;
            }
            let mut sum = [[0.0f32; 4]; 4];
            let (mut n, mut owner) = ([0.0f32; 3], 0);
            let (mut closest, mut furthest) = (f32::INFINITY, 0.0f32);
            let mut used = [false; 4];
            let mut open = 0;
            for s in 0..samples {
                let id = ids[s];
                if used[s] {
                    continue;
                }
                if id == 0 {
                    open += 1;
                    if !layered.is_empty() {
                        layered[s * PIXELS + p] = [0.0; 4];
                    }
                    continue;
                }
                let mut count = 0;
                for t in s..samples {
                    if ids[t] == id {
                        used[t] = true;
                        count += 1;
                    }
                }
                let f = seen(id, cx, cy);
                let k = count as f32 * share;
                for (out, c) in sum.iter_mut().zip([f.color, f.flat, f.shade, f.shadow]) {
                    for (o, v) in out.iter_mut().zip(four(c, k)) {
                        *o += v;
                    }
                }
                for i in 0..3 {
                    n[i] += f.normal[i] * k;
                }
                if owner == 0 || count * 2 > samples {
                    owner = f.object;
                }
                closest = closest.min(f.distance);
                furthest = furthest.max(f.distance);
                if !layered.is_empty() {
                    for t in s..samples {
                        if ids[t] == id {
                            layered[t * PIXELS + p] = four(f.color, 1.0);
                        }
                    }
                }
            }
            [color[p], flat[p], shade[p], shadow[p]] = sum;
            normal[p] = n;
            object[p] = owner;
            near[p] = closest;
            far[p] = if open > 0 { f32::INFINITY } else { furthest };
            coverage[p] = 1.0 - open as f32 * share;
        }
    }
    if !through.is_empty() {
        // Far to near, each over what is behind it.
        let mut order: Vec<u32> = through.clone();
        let mean = |i: u32| screen.tris[i as usize].z.iter().sum::<f32>();
        order.sort_by(|&a, &b| mean(a).total_cmp(&mean(b)).then(a.cmp(&b)));
        for i in order {
            let t = &screen.tris[i as usize];
            let Some(s) = raster::Setup::new(t, ox as f32, oy as f32) else { continue };
            let context = scene.context(t);
            let lo = |v: [f32; 3], o: usize| (v[0].min(v[1]).min(v[2]) - o as f32).floor().max(0.0);
            let hi = |v: [f32; 3], o: usize| {
                (v[0].max(v[1]).max(v[2]) - o as f32).ceil().clamp(0.0, TILE as f32)
            };
            for y in lo(t.y, oy) as usize..hi(t.y, oy) as usize {
                for x in lo(t.x, ox) as usize..hi(t.x, ox) as usize {
                    let p = y * TILE + x;
                    let mut found: Option<Surface> = None;
                    let mut covered = 0;
                    for (k, off) in SAMPLES.iter().enumerate().take(samples) {
                        let (px, py) = (x as f32 + off[0], y as f32 + off[1]);
                        let e: [f32; 3] =
                            std::array::from_fn(|j| s.a[j] * px + s.b[j] * py + s.c[j]);
                        if e.iter().any(|&e| e < 0.0) {
                            continue;
                        }
                        let z = (e[0] * t.z[0] + e[1] * t.z[1] + e[2] * t.z[2]) * s.inv_area;
                        if z <= tile.z[k * PIXELS + p] {
                            continue;
                        }
                        let f = *found.get_or_insert_with(|| {
                            scene.surface(&context, (ox + x) as f32 + 0.5, (oy + y) as f32 + 0.5)
                        });
                        let under = &mut layered[k * PIXELS + p];
                        for c in 0..3 {
                            under[c] = f.color[c] * f.alpha + under[c] * (1.0 - f.alpha);
                        }
                        under[3] = f.alpha + under[3] * (1.0 - f.alpha);
                        covered += 1;
                    }
                    if let Some(f) = found {
                        let k = covered as f32 * share * f.alpha;
                        let over = |out: &mut Vec<[f32; 4]>, c: [f32; 3]| {
                            for i in 0..3 {
                                out[p][i] = c[i] * k + out[p][i] * (1.0 - k);
                            }
                            out[p][3] = k + out[p][3] * (1.0 - k);
                        };
                        over(flat, f.flat);
                        over(shade, f.shade);
                        over(shadow, f.shadow);
                        if f.alpha > 0.5 {
                            object[p] = f.object;
                            near[p] = near[p].min(f.distance);
                            if covered == samples {
                                far[p] = f.distance;
                            }
                        }
                    }
                }
            }
        }
        for p in 0..PIXELS {
            let mut sum = [0.0f32; 4];
            for k in 0..samples {
                for c in 0..4 {
                    sum[c] += layered[k * PIXELS + p][c] * share;
                }
            }
            color[p] = sum;
            coverage[p] = coverage[p].max(sum[3]);
        }
    }
    // Into the row of pictures.
    let w = screen.width;
    let rows = band.near.len() / w;
    let columns = TILE.min(w - ox);
    for y in 0..rows {
        let from = y * TILE..y * TILE + columns;
        let to = y * w + ox;
        let put = |out: &mut [u32], list: &[[f32; 4]]| {
            if !out.is_empty() {
                for (o, v) in out[to..to + columns].iter_mut().zip(&list[from.clone()]) {
                    *o = pack(*v);
                }
            }
        };
        put(band.color, color);
        put(band.flat, flat);
        put(band.shade, shade);
        put(band.shadow, shadow);
        for (i, p) in from.enumerate() {
            let q = to + i;
            band.near[q] = near[p];
            band.far[q] = if coverage[p] > 0.0 { far[p] } else { f32::INFINITY };
            if !band.id.is_empty() {
                band.id[q] = object[p];
            }
            if !band.normals.is_empty() {
                band.normals[q] = f32s(norm(f64s(normal[p])));
            }
            if !band.normal.is_empty() && coverage[p] > 0.0 {
                let (v, k) = (normal[p], coverage[p]);
                let c = |i: usize| (v[i] / k * 0.5 + 0.5) * k;
                band.normal[q] = pack([c(0), c(1), c(2), k]);
            }
        }
    }
}

pub fn pack(c: [f32; 4]) -> u32 {
    let b = |v: f32| (v.clamp(0.0, 1.0) * 255.0 + 0.5) as u32;
    (b(c[3]) << 24) | (b(c[0].min(c[3])) << 16) | (b(c[1].min(c[3])) << 8) | b(c[2].min(c[3]))
}

fn unpack(v: u32) -> [f32; 4] {
    [(v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24].map(|v| v as f32 / 255.0)
}

fn over(top: [f32; 4], under: [f32; 4]) -> [f32; 4] {
    std::array::from_fn(|i| top[i] + under[i] * (1.0 - top[3]))
}

/// Draws the pictures in `want`.
pub fn render(space: &Space, view: &View, want: u32) -> Result<Frame, String> {
    view.check()?;
    let items = collect(space)?;
    let lens = view.lens(space);
    let env = &space.state.env;
    let (w, h) = (view.width, view.height);
    let n = w * h;

    let sun = space.state.lights.values().find(|l| l.sun);
    let shadows_on = env.shadow && view.flags & NO_SHADOW == 0 && want & (COLOR | SHADOW) != 0;
    let shadows = sun.filter(|l| l.shadow && shadows_on).and_then(|l| {
        let size = (w.max(h) * 3 / 4).clamp(512, 2048);
        shadow_map(space, &items, l.towards(), size)
    });
    let colour_of = |c: u32, k: f64| rgb(c).map(|v| v * k as f32);
    let scene = Scene {
        items: &items,
        paints: space
            .state
            .materials
            .iter()
            .map(|(&id, m)| (id, paint(space, m, sun.and_then(|l| l.dark))))
            .collect(),
        plain: paint(space, &Material::default(), sun.and_then(|l| l.dark)),
        lens,
        sun: sun.map(|l| (l.towards(), colour_of(l.color, l.strength), l.shadow && shadows_on)),
        lamps: space.state.lights.values().filter(|l| !l.sun).map(Lamp::new).collect(),
        shadows,
        ambient: env.ambient as f32,
        soft: env.shadow_soft as f32,
        strength: env.shadow_strength as f32,
        rim: (env.rim as f32, env.rim_width as f32, rgb(env.rim_color)),
    };

    let (across, down) = (w.div_ceil(TILE), h.div_ceil(TILE));
    let screen = setup(&scene, across, down);
    let samples = if view.flags & DRAFT != 0 { 1 } else { 4 };
    let wide = raster::has_wide();
    // A row of tiles per task, each writing its own part of the pictures.
    let sized = |on: bool| vec![0u32; if on { n } else { 0 }];
    let ao_on = want & AO != 0 || (env.ao && want & COLOR != 0);
    let mut frame = Frame {
        flat: sized(want & FLAT != 0),
        shade: sized(want & SHADE != 0),
        shadow: sized(want & SHADOW != 0),
        normal: sized(want & NORMAL != 0),
        id: sized(want & ID != 0),
        ..Frame::default()
    };
    let mut color = vec![0u32; n];
    // Set to infinity by the threads that fill them.
    let mut near = vec![0.0f32; n];
    let mut far = vec![0.0f32; n];
    let mut normals: Vec<[f32; 3]> = vec![[0.0; 3]; if ao_on { n } else { 0 }];
    {
        fn rows<T>(v: &mut [T], len: usize, down: usize) -> Vec<&mut [T]> {
            if v.is_empty() {
                (0..down).map(|_| Default::default()).collect()
            } else {
                v.chunks_mut(len).collect()
            }
        }
        let len = w * TILE;
        let mut flat = rows(&mut frame.flat, len, down).into_iter();
        let mut shade = rows(&mut frame.shade, len, down).into_iter();
        let mut shadow = rows(&mut frame.shadow, len, down).into_iter();
        let mut normal = rows(&mut frame.normal, len, down).into_iter();
        let mut id = rows(&mut frame.id, len, down).into_iter();
        let mut facing = rows(&mut normals, len, down).into_iter();
        let bands: Vec<Band> = color
            .chunks_mut(len)
            .zip(near.chunks_mut(len))
            .zip(far.chunks_mut(len))
            .map(|((color, near), far)| Band {
                color,
                flat: flat.next().unwrap_or_default(),
                shade: shade.next().unwrap_or_default(),
                shadow: shadow.next().unwrap_or_default(),
                normal: normal.next().unwrap_or_default(),
                id: id.next().unwrap_or_default(),
                near,
                far,
                normals: facing.next().unwrap_or_default(),
            })
            .collect();
        bands.into_par_iter().enumerate().for_each(|(row, mut band)| {
            band.near.fill(f32::INFINITY);
            band.far.fill(f32::INFINITY);
            SCRATCH.with_borrow_mut(|kept| {
                let scratch = kept.get_or_insert_with(|| Box::new(Scratch::new()));
                let only_color = [&band.flat, &band.shade, &band.shadow, &band.normal, &band.id]
                    .iter()
                    .all(|b| b.is_empty())
                    && band.normals.is_empty();
                for x in 0..across {
                    let index = row * across + x;
                    if only_color && screen.through[index].is_empty() {
                        span::render_tile(
                            &scene,
                            &screen,
                            index,
                            across,
                            samples,
                            wide,
                            &mut scratch.tile,
                            &mut band,
                        );
                        continue;
                    }
                    render_tile(
                        &scene,
                        &screen,
                        row * across + x,
                        across,
                        samples,
                        wide,
                        scratch,
                        &mut band,
                    );
                }
            });
        });
    }

    if ao_on {
        let shading = ambient_occlusion(&scene.lens, &near, &normals, env.ao_radius);
        let strength = env.ao_strength as f32;
        if env.ao {
            color.par_iter_mut().zip(&shading).for_each(|(c, &a)| {
                let k = 1.0 - (1.0 - a) * strength;
                let v = unpack(*c);
                *c = pack([v[0] * k, v[1] * k, v[2] * k, v[3]]);
            });
        }
        if want & AO != 0 {
            frame.ao = shading
                .iter()
                .zip(&near)
                .map(|(&a, &d)| if d.is_finite() { pack([a, a, a, 1.0]) } else { 0 })
                .collect();
        }
    }

    // Behind everything: sky, the shadow on the ground, the grid.
    let sky = env.sky && view.flags & NO_SKY == 0;
    let grid = env.grid || view.flags & GRID != 0;
    let ground = env.ground_shadow && scene.shadows.is_some();
    // The disc goes under what is there, and the sky under the disc.
    if env.disc > 0.0 {
        if want & COLOR != 0 {
            disc(&scene, env, &mut color, w);
        }
        if want & FLAT != 0 && !frame.flat.is_empty() {
            disc(&scene, env, &mut frame.flat, w);
        }
    }
    if want & COLOR != 0 && (sky || grid || ground) {
        background(&scene, env, &mut color, w, sky, grid, ground);
    }

    let style = &env.line;
    let inked = style.on && view.flags & NO_LINES == 0;
    if inked && want & (COLOR | LINES) != 0 {
        frame.paths = lines::find(space, &items, &scene.lens, &far, view.line_scale);
        let cover = lines::coverage(&frame.paths, w, h);
        let ink = rgb(style.color);
        let layer = |a: f32| [ink[0] * a, ink[1] * a, ink[2] * a, a];
        if want & LINES != 0 {
            frame.lines = cover.par_iter().map(|&a| pack(layer(a))).collect();
        }
        color.par_iter_mut().zip(&cover).for_each(|(c, &a)| {
            if a > 0.0 {
                *c = pack(over(layer(a), unpack(*c)));
            }
        });
    } else if want & LINES != 0 {
        frame.lines = vec![0; n];
    }
    if want & COLOR != 0 {
        frame.color = color;
    }
    if want & DEPTH != 0 {
        frame.depth = near;
    }
    Ok(frame)
}

/// The sun or the moon, behind everything that is there.
fn disc(scene: &Scene, env: &crate::model::Env, color: &mut [u32], w: usize) {
    let Some((sun, ..)) = scene.sun else { return };
    let lens = &scene.lens;
    let tone = rgb(env.disc_color);
    let radius = rad(env.disc) as f32;
    // The crescent: what a second circle, up and to the right, leaves.
    let shade = norm(add(sun, mul(add(lens.right, lens.up), rad(env.disc) * 0.5)));
    color.par_chunks_mut(w).enumerate().for_each(|(y, row)| {
        for (x, c) in row.iter_mut().enumerate() {
            let (_, dir) = lens.ray(x as f64 + 0.5, y as f64 + 0.5);
            let far = |to| (dot(dir, to).clamp(-1.0, 1.0) as f32).acos();
            let edge = radius * 0.04;
            let mut cover = 1.0 - smoothstep(radius - edge, radius + edge, far(sun));
            if env.moon {
                cover *= smoothstep(radius - edge, radius + edge, far(shade));
            }
            if cover <= 0.0 {
                continue;
            }
            let lit = [tone[0] * cover, tone[1] * cover, tone[2] * cover, cover];
            *c = pack(over(unpack(*c), lit));
        }
    });
}

/// Darkening where surfaces come close together: for each pixel, how much of
/// a ring of neighbours stands above its surface.
fn ambient_occlusion(lens: &Lens, depth: &[f32], normals: &[[f32; 3]], radius: f64) -> Vec<f32> {
    let w = lens.width;
    // Twelve directions and distances, fixed.
    const RING: [[f32; 2]; 12] = [
        [1.0, 0.0],
        [0.43, 0.25],
        [0.35, 0.61],
        [0.0, 0.85],
        [-0.2, 0.35],
        [-0.61, 0.35],
        [-0.7, 0.0],
        [-0.52, -0.3],
        [-0.2, -0.35],
        [0.0, -0.55],
        [0.46, -0.8],
        [0.78, -0.45],
    ];
    let point = |x: f64, y: f64, d: f64| {
        let k = if lens.ortho { 1.0 } else { d };
        [(x - lens.centre[0]) / lens.scale * k, (lens.centre[1] - y) / lens.scale * k, -d]
    };
    (0..depth.len())
        .into_par_iter()
        .with_min_len(w)
        .map(|i| {
            let d = depth[i];
            if !d.is_finite() {
                return 1.0;
            }
            let (x, y) = (i % w, i / w);
            let p = point(x as f64 + 0.5, y as f64 + 0.5, f64::from(d));
            let n = f64s(normals[i]);
            let reach = (radius * lens.pixels_per_metre(f64::from(d))).clamp(2.0, 96.0) as f32;
            let mut hidden = 0.0;
            for o in RING {
                let sx = x as i64 + (o[0] * reach) as i64;
                let sy = y as i64 + (o[1] * reach) as i64;
                if sx < 0 || sy < 0 || sx >= w as i64 || sy >= lens.height as i64 {
                    continue;
                }
                let e = depth[sy as usize * w + sx as usize];
                if !e.is_finite() {
                    continue;
                }
                let q = point(sx as f64 + 0.5, sy as f64 + 0.5, f64::from(e));
                let v = sub(q, p);
                let l = len(v);
                if l > 1e-6 && l < radius * 1.5 {
                    hidden += (dot(v, n) / l - 0.1).max(0.0) * (1.0 - l / (radius * 1.5));
                }
            }
            (1.0 - hidden as f32 / 4.0).clamp(0.0, 1.0)
        })
        .collect()
}

fn background(
    scene: &Scene,
    env: &crate::model::Env,
    color: &mut [u32],
    w: usize,
    sky: bool,
    grid: bool,
    ground: bool,
) {
    let lens = &scene.lens;
    let (top, low) = (rgb(env.sky_top), rgb(env.sky_low));
    color.par_chunks_mut(w).enumerate().for_each(|(y, row)| {
        for (x, c) in row.iter_mut().enumerate() {
            let here = unpack(*c);
            if here[3] >= 0.999 {
                continue;
            }
            let (from, dir) = lens.ray(x as f64 + 0.5, y as f64 + 0.5);
            let mut back = [0.0f32; 4];
            if sky {
                let t = (dir[1] as f32 * 1.6).clamp(0.0, 1.0).sqrt();
                back = [
                    low[0] + (top[0] - low[0]) * t,
                    low[1] + (top[1] - low[1]) * t,
                    low[2] + (top[2] - low[2]) * t,
                    1.0,
                ];
            }
            let hit = -from[1] / dir[1];
            if (grid || ground) && dir[1].abs() > 1e-9 && hit > 0.0 {
                let p = add(from, mul(dir, hit));
                if ground
                    && let (Some(map), Some((sun, ..))) = (&scene.shadows, scene.sun)
                    && sun[1] > 0.0
                {
                    let dark =
                        (1.0 - map.lit(p, [0.0, 1.0, 0.0], scene.soft)) * 0.35 * scene.strength;
                    back = over([0.08 * dark, 0.06 * dark, 0.16 * dark, dark], back);
                }
                if grid {
                    // Lines every metre, fading with distance.
                    let depth = dot(sub(p, lens.eye), lens.ahead);
                    let pixel = 1.0 / lens.pixels_per_metre(depth.max(lens.near));
                    let slant = (dir[1].abs()).max(0.05);
                    let near = |v: f64| (v - v.round()).abs();
                    let width = (pixel / slant).max(1e-6);
                    let line = (1.0 - near(p[0]).min(near(p[2])) / width).clamp(0.0, 1.0);
                    let axis = p[0].abs() < width || p[2].abs() < width;
                    let fade = (1.0 - len(sub(p, lens.eye)) / 60.0).clamp(0.0, 1.0)
                        * (1.0 - (width * 2.0 - 0.6).clamp(0.0, 1.0));
                    let a = (line * fade) as f32 * if axis { 0.8 } else { 0.45 };
                    back = over([0.45 * a, 0.47 * a, 0.52 * a, a], back);
                }
            }
            *c = pack(over(here, back));
        }
    });
}
