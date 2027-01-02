//! The finished picture alone, which is what a canvas asks for: whole runs of
//! pixels that one triangle covers are coloured together, without the passes
//! nobody looks at. Gives the same colours as `Scene::surface`.

use super::*;

/// Pixels that are worked out together.
const WIDE: usize = 8;

impl ShadowMap {
    /// The light on all points from `a` to `b` (places in the map), if it is the
    /// same plainly: nothing stands between them and the sun, or something does
    /// everywhere.
    #[inline(always)]
    fn between(&self, a: [f32; 3], b: [f32; 3], soft: f32) -> Option<f32> {
        let r = 1 + (soft * 3.0) as i64;
        let last = self.size as i64 - 1;
        let blocks = self.size.div_ceil(BLOCK);
        let mut outside = false;
        let mut range = |k: usize| {
            let from = a[k].min(b[k]).floor() as i64 - r;
            let to = a[k].max(b[k]).floor() as i64 + r + 1;
            outside |= from < 0 || to > last;
            (from.clamp(0, last) as usize / BLOCK, to.clamp(0, last) as usize / BLOCK)
        };
        let ((x0, x1), (y0, y1)) = (range(0), range(1));
        if (x1 - x0 + 1) * (y1 - y0 + 1) > 64 {
            return None;
        }
        // A little off, to be on the safe side of rounding.
        let (low, high) = (a[2].min(b[2]), a[2].max(b[2]));
        let (low, high) = (low - low.abs() * 1e-6, high + high.abs() * 1e-6);
        let all = |list: &[f32], good: &dyn Fn(f32) -> bool| {
            (y0..=y1).all(|y| list[y * blocks + x0..=y * blocks + x1].iter().all(|&v| good(v)))
        };
        if all(&self.most, &|m| m <= low) {
            Some(1.0)
        } else if !outside && all(&self.least, &|m| m > high) {
            Some(0.0)
        } else {
            None
        }
    }
}

#[inline(always)]
fn solid(c: [f32; 3]) -> u32 {
    let b = |v: f32| (v.clamp(0.0, 1.0) * 255.0 + 0.5) as u32;
    0xff00_0000 | (b(c[0]) << 16) | (b(c[1]) << 8) | b(c[2])
}

impl Scene<'_> {
    /// Like `surface`, of which only the colour and the distance are wanted.
    #[inline(always)]
    fn point(&self, c: &Context, x: f32, y: f32) -> ([f32; 3], f32) {
        let paint = c.paint;
        if !self.lamps.is_empty() || self.lens.ortho || paint.picture.is_some() || paint.special {
            let f = self.surface(c, x, y);
            return (f.color, f.distance);
        }
        let (x, y) = (x - c.corner[0], y - c.corner[1]);
        let l0 = c.edge[0][0] * x + c.edge[0][1] * y;
        let l1 = c.edge[1][0] * x + c.edge[1][1] * y;
        let mut l = [l0, l1, 1.0 - l0 - l1];
        if !(l[0] >= 0.0 && l[1] >= 0.0 && l[2] >= 0.0) {
            l = l.map(|v| if v.is_finite() { v.max(0.0) } else { 1.0 / 3.0 });
            let sum = (l[0] + l[1] + l[2]).max(1e-9);
            l = l.map(|v| v / sum);
        }
        let q = [l[0] * c.w[0], l[1] * c.w[1], l[2] * c.w[2]];
        let distance = 1.0 / (q[0] + q[1] + q[2]).max(1e-12);
        let q = q.map(|v| v * distance);
        let mix = |v: &[[f32; 3]; 3]| -> [f32; 3] {
            std::array::from_fn(|i| q[0] * v[0][i] + q[1] * v[1][i] + q[2] * v[2][i])
        };
        let plain = paint.emit || paint.mode == ShadeMode::Flat;
        let cast = |ndl: f32| match (&self.shadows, self.sun) {
            (Some(map), Some((_, _, true))) if !plain && ndl > -0.1 => {
                1.0 - (1.0 - map.lit_at(mix(&c.spots), self.soft)) * self.strength
            }
            _ => 1.0,
        };
        if let Some((full, dark, ndl)) = &c.flat {
            let cast = cast(*ndl);
            if cast >= 1.0 {
                return (full.color, distance);
            }
            let level = level_of_cast(paint, full, cast);
            let color = std::array::from_fn(|i| dark[i] + (full.color[i] - dark[i]) * level);
            return (color, distance);
        }
        let Some((sun, light, _)) = self.sun.filter(|_| !plain) else {
            return (paint.base, distance);
        };
        let (n, sun) = (mix(&c.normal), f32s(sun));
        let long = (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]).max(1e-24).sqrt();
        let turn = if c.back { -1.0 } else { 1.0 };
        let ndl = turn * (n[0] * sun[0] + n[1] * sun[1] + n[2] * sun[2]) / long;
        let (lit, cast) = (self.level_at(paint, ndl), cast(ndl));
        let color = std::array::from_fn(|i| {
            if paint.mode == ShadeMode::Smooth {
                let k = self.ambient + (1.0 - self.ambient) * lit * cast;
                paint.base[i] * k * light[i]
            } else {
                let low = (paint.base[i] * paint.shade[i]).min(1.0);
                low + (paint.base[i] * light[i] - low) * lit.min(cast)
            }
            .clamp(0.0, 1.0)
        });
        (color, distance)
    }

    /// Colours `color.len()` pixels of row `y` from column `x0` on, all of them
    /// within the triangle.
    #[allow(clippy::too_many_arguments)]
    #[inline(always)]
    fn span(
        &self,
        c: &Context,
        x0: usize,
        y: usize,
        spot: [f32; 2],
        color: &mut [u32],
        near: &mut [f32],
        far: &mut [f32],
    ) {
        let n = color.len();
        if !self.lamps.is_empty() || c.paint.special {
            for i in 0..n {
                let f = self.surface(c, (x0 + i) as f32 + spot[0], y as f32 + spot[1]);
                color[i] = solid(f.color);
                near[i] = f.distance;
                far[i] = f.distance;
            }
            return;
        }
        let paint = c.paint;
        let (x, yy) = (x0 as f32 + spot[0] - c.corner[0], y as f32 + spot[1] - c.corner[1]);
        let at = |e: [f32; 2]| e[0] * x + e[1] * yy;
        let (l0, l1) = (at(c.edge[0]), at(c.edge[1]));
        let (d0, d1) = (c.edge[0][0], c.edge[1][0]);
        // Corner weights times 1 / depth, all linear along the row.
        let from = [l0 * c.w[0], l1 * c.w[1], (1.0 - l0 - l1) * c.w[2]];
        let step = [d0 * c.w[0], d1 * c.w[1], -(d0 + d1) * c.w[2]];
        let (sum, more) = (from[0] + from[1] + from[2], step[0] + step[1] + step[2]);
        let lens = &self.lens;
        if !lens.ortho {
            for i in 0..n {
                near[i] = 1.0 / (sum + more * i as f32).max(1e-12);
            }
            far.copy_from_slice(near);
        }

        let plain = paint.emit || paint.mode == ShadeMode::Flat;
        let map = match (&self.shadows, self.sun) {
            (Some(map), Some((_, _, true))) if !plain => Some(map),
            _ => None,
        };
        let dimmed = |lit: f32| 1.0 - (1.0 - lit) * self.strength;
        let mix = |q: [f32; 3], v: &[[f32; 3]; 3]| -> [f32; 3] {
            std::array::from_fn(|a| q[0] * v[0][a] + q[1] * v[1][a] + q[2] * v[2][a])
        };
        let at = |t: f32| -> [f32; 3] {
            let over = 1.0 / (sum + more * t).max(1e-12);
            std::array::from_fn(|j| (from[j] + step[j] * t) * over)
        };
        // In full light or in full shadow all along, as most places are?
        let mut whole_run = None;
        if let Some(map) = map {
            let (a, b) = (mix(at(0.0), &c.spots), mix(at((n - 1) as f32), &c.spots));
            whole_run = map.between(a, b, self.soft);
        }
        let map = map.filter(|_| whole_run.is_none());
        // What falls on all of the run, if not each pixel has to be asked.
        let all = dimmed(whole_run.unwrap_or(1.0));
        let mut even = None;
        if let Some((full, dark, ndl)) = &c.flat {
            let under = |cast: f32| {
                if cast >= 1.0 {
                    return solid(full.color);
                }
                let level = level_of_cast(paint, full, cast);
                solid(std::array::from_fn(|j| dark[j] + (full.color[j] - dark[j]) * level))
            };
            if map.is_none() || *ndl <= -0.1 {
                color.fill(under(if *ndl <= -0.1 { 1.0 } else { all }));
                if !lens.ortho {
                    return;
                }
            }
            even = Some((under, ndl));
        }

        let (sun, light) = self.sun.map_or(([0.0; 3], [1.0; 3]), |s| (f32s(s.0), s.1));
        let light = if plain { [1.0; 3] } else { light };
        let turn = if c.back { -1.0f32 } else { 1.0 };
        let steps = paint.steps.clamp(1, 4);
        let soft = paint.soft.max(0.004);
        let base: [f32; 3] = paint.base;
        let under: [f32; 3] = std::array::from_fn(|i| (base[i] * paint.shade[i]).min(1.0));

        let mut k = 0;
        while k < n {
            let m = WIDE.min(n - k);
            let mut q = [[0.0f32; WIDE]; 3];
            for i in 0..WIDE {
                let t = (k + i) as f32;
                let over = 1.0 / (sum + more * t).max(1e-12);
                for j in 0..3 {
                    q[j][i] = (from[j] + step[j] * t) * over;
                }
            }
            let corner = |i: usize| [q[0][i], q[1][i], q[2][i]];
            if lens.ortho {
                for i in 0..m {
                    let p = f64s(mix(corner(i), &c.pos));
                    near[k + i] = dot(sub(p, lens.eye), lens.ahead) as f32;
                    far[k + i] = near[k + i];
                }
            }
            let out = &mut color[k..k + m];
            let mut dim = [all; WIDE];
            let mut shaded = None;
            if let Some(map) = map {
                // A short run was looked at as a whole already.
                let same = if n <= WIDE {
                    None
                } else {
                    let (a, b) = (mix(corner(0), &c.spots), mix(corner(m - 1), &c.spots));
                    map.between(a, b, self.soft)
                };
                match same {
                    Some(lit) => dim = [dimmed(lit); WIDE],
                    None => shaded = Some(map),
                }
            }
            if let Some((under, ndl)) = &even {
                if map.is_some() && **ndl > -0.1 {
                    match shaded {
                        None => out.fill(under(dim[0])),
                        Some(map) => {
                            for (i, o) in out.iter_mut().enumerate() {
                                let lit = map.lit_at(mix(corner(i), &c.spots), self.soft);
                                *o = under(dimmed(lit));
                            }
                        }
                    }
                }
                k += m;
                continue;
            }

            let mut lit = [1.0f32; WIDE];
            let mut ndl = [1.0f32; WIDE];
            if self.sun.is_some() && !plain {
                for i in 0..WIDE {
                    let v: [f32; 3] = std::array::from_fn(|a| {
                        q[0][i] * c.normal[0][a]
                            + q[1][i] * c.normal[1][a]
                            + q[2][i] * c.normal[2][a]
                    });
                    let long = (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]).max(1e-24).sqrt();
                    ndl[i] = turn * (v[0] * sun[0] + v[1] * sun[1] + v[2] * sun[2]) / long;
                }
                if paint.mode == ShadeMode::Smooth {
                    for i in 0..WIDE {
                        lit[i] = ndl[i].max(0.0);
                    }
                } else if steps > 1 {
                    lit = [0.0; WIDE];
                    for s in 0..steps - 1 {
                        let at = 0.08 + f32::from(s) * 0.72 / f32::from(steps - 1);
                        for i in 0..WIDE {
                            lit[i] += smoothstep(at - soft, at + soft, ndl[i] - paint.bias * 0.9);
                        }
                    }
                    for v in &mut lit {
                        *v /= f32::from(steps - 1);
                    }
                }
            }
            for i in 0..m {
                if ndl[i] <= -0.1 {
                    dim[i] = 1.0;
                } else if let Some(map) = shaded {
                    dim[i] = dimmed(map.lit_at(mix(corner(i), &c.spots), self.soft));
                }
            }
            let smooth = paint.mode == ShadeMode::Smooth && !paint.emit;
            for (i, o) in out.iter_mut().enumerate() {
                let (mut flat, mut low) = (base, under);
                if let Some(picture) = &paint.picture {
                    let uv: [f32; 2] = std::array::from_fn(|a| {
                        q[0][i] * c.uv[0][a] + q[1][i] * c.uv[1][a] + q[2][i] * c.uv[2][a]
                    });
                    let t = sample_picture(picture, uv);
                    for a in 0..3 {
                        flat[a] *= t[a];
                        low[a] = (flat[a] * paint.shade[a]).min(1.0);
                    }
                }
                *o = if smooth {
                    let k = self.ambient + (1.0 - self.ambient) * lit[i] * dim[i];
                    solid(std::array::from_fn(|a| flat[a] * k * light[a]))
                } else {
                    let level = lit[i].min(dim[i]);
                    solid(std::array::from_fn(|a| low[a] + (flat[a] * light[a] - low[a]) * level))
                };
            }
            k += m;
        }
    }
}

/// Like `render_tile`, for a tile without see-through surfaces of which only the
/// picture and the distances are wanted.
#[allow(clippy::too_many_arguments)]
#[inline(always)]
fn draw_tile(
    scene: &Scene,
    screen: &Screen,
    index: usize,
    across: usize,
    samples: usize,
    wide: bool,
    tile: &mut Tile,
    band: &mut Band,
) {
    let list = &screen.solid[index];
    if list.is_empty() {
        return;
    }
    let (ox, oy) = ((index % across) * TILE, (index / across) * TILE);
    tile.z.fill(0.0);
    tile.id.fill(0);
    for &i in list {
        raster::draw(tile, &screen.tris[i as usize], i + 1, ox, oy, wide);
    }
    const KEPT: usize = 64;
    let mut known: [Option<(u32, Context)>; KEPT] = [const { None }; KEPT];
    let w = screen.width;
    let rows = band.near.len() / w;
    let columns = TILE.min(w - ox);
    let share = 1.0 / samples as f32;
    for y in 0..rows {
        let ids: [&[u32]; 4] = std::array::from_fn(|s| {
            let s = if s < samples { s } else { 0 };
            &tile.id[s * PIXELS + y * TILE..][..columns]
        });
        // Where all samples see the same triangle.
        let mut one = [false; TILE];
        for (x, o) in one[..columns].iter_mut().enumerate() {
            let i = ids[0][x];
            *o = (ids[1][x] == i) & (ids[2][x] == i) & (ids[3][x] == i);
        }
        let row = y * w + ox;
        let mut x = 0;
        while x < columns {
            let id = ids[0][x];
            if one[x] {
                let mut end = x + 1;
                while end < columns && one[end] && ids[0][end] == id {
                    end += 1;
                }
                if id != 0 && end - x < 4 {
                    let c = kept(&mut known, scene, screen, id);
                    let spot = spot(samples);
                    for i in x..end {
                        let (cx, cy) = ((ox + i) as f32 + spot[0], (oy + y) as f32 + spot[1]);
                        let (color, distance) = scene.point(c, cx, cy);
                        band.color[row + i] = solid(color);
                        band.near[row + i] = distance;
                        band.far[row + i] = distance;
                    }
                } else if id != 0 {
                    let c = kept(&mut known, scene, screen, id);
                    let to = row + x..row + end;
                    scene.span(
                        c,
                        ox + x,
                        oy + y,
                        spot(samples),
                        &mut band.color[to.clone()],
                        &mut band.near[to.clone()],
                        &mut band.far[to],
                    );
                }
                x = end;
                continue;
            }
            // Between two triangles of one smooth surface the colour goes on as it
            // is: once is enough.
            let all: [u32; 4] = std::array::from_fn(|s| ids[s][x]);
            let (cx, cy) = ((ox + x) as f32 + 0.5, (oy + y) as f32 + 0.5);
            // (Without perspective `z` is no ratio of distances.)
            if !scene.lens.ortho && all.iter().all(|&i| i != 0) {
                let z = |s: usize| tile.z[s * PIXELS + y * TILE + x];
                let most = z(0).max(z(1)).max(z(2).max(z(3)));
                let least = z(0).min(z(1)).min(z(2).min(z(3)));
                let first = &screen.tris[all[0] as usize - 1];
                if most - least < most * 0.01
                    && !first.even
                    && all[1..].iter().all(|&i| {
                        let t = &screen.tris[i as usize - 1];
                        i == all[0] || (t.like == first.like && !t.even)
                    })
                {
                    let often = |id: u32| all.iter().filter(|&&i| i == id).count();
                    let id = if often(all[1]) > often(all[0]) { all[1] } else { all[0] };
                    let c = kept(&mut known, scene, screen, id);
                    let (color, distance) = scene.point(c, cx, cy);
                    band.color[row + x] = solid(color);
                    band.near[row + x] = distance;
                    band.far[row + x] = distance;
                    x += 1;
                    continue;
                }
            }
            // A border: the colours by the samples that see them.
            let mut sum = [0.0f32; 4];
            let (mut closest, mut furthest, mut open) = (f32::INFINITY, 0.0f32, false);
            for s in 0..samples {
                let id = ids[s][x];
                if id == 0 {
                    open = true;
                    continue;
                }
                if (0..s).any(|t| ids[t][x] == id) {
                    continue;
                }
                let count = (s..samples).filter(|&t| ids[t][x] == id).count();
                let c = kept(&mut known, scene, screen, id);
                let (color, distance) = scene.point(c, cx, cy);
                let k = count as f32 * share;
                for a in 0..3 {
                    sum[a] += color[a] * k;
                }
                sum[3] += k;
                closest = closest.min(distance);
                furthest = furthest.max(distance);
            }
            band.color[row + x] = pack(sum);
            band.near[row + x] = closest;
            band.far[row + x] = if open { f32::INFINITY } else { furthest };
            x += 1;
        }
    }
}

#[cfg(target_arch = "x86_64")]
#[allow(clippy::too_many_arguments)]
#[target_feature(enable = "avx2")]
fn draw_tile_avx2(
    scene: &Scene,
    screen: &Screen,
    index: usize,
    across: usize,
    samples: usize,
    wide: bool,
    tile: &mut Tile,
    band: &mut Band,
) {
    draw_tile(scene, screen, index, across, samples, wide, tile, band)
}

/// Like the other `render_tile`; the same sums on every processor.
#[allow(clippy::too_many_arguments)]
pub(super) fn render_tile(
    scene: &Scene,
    screen: &Screen,
    index: usize,
    across: usize,
    samples: usize,
    wide: bool,
    tile: &mut Tile,
    band: &mut Band,
) {
    #[cfg(target_arch = "x86_64")]
    if wide {
        // SAFETY: `wide` is only set after the processor said it has AVX2.
        return unsafe { draw_tile_avx2(scene, screen, index, across, samples, wide, tile, band) };
    }
    draw_tile(scene, screen, index, across, samples, wide, tile, band)
}

#[inline(always)]
fn kept<'s, 'k>(
    known: &'k mut [Option<(u32, Context<'s>)>],
    scene: &'s Scene,
    screen: &Screen,
    id: u32,
) -> &'k Context<'s> {
    let slot = &mut known[id as usize % known.len()];
    if !slot.as_ref().is_some_and(|(k, _)| *k == id) {
        *slot = Some((id, scene.context(&screen.tris[id as usize - 1])));
    }
    &slot.as_ref().unwrap().1
}
