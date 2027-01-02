//! Triangles into tiles: for each of four samples of a pixel, how near and
//! which triangle. Colours come later, once per pixel and triangle.

pub const TILE: usize = 64;
const PIXELS: usize = TILE * TILE;
/// Where the samples lie within a pixel (a rotated square).
pub const SAMPLES: [[f32; 2]; 4] = [[0.375, 0.125], [0.875, 0.375], [0.125, 0.625], [0.625, 0.875]];

/// A triangle on the screen.
#[derive(Clone, Copy)]
pub struct STri {
    pub x: [f32; 3],
    pub y: [f32; 3],
    /// Larger is nearer.
    pub z: [f32; 3],
    /// For attributes: 1 / distance (1 without perspective).
    pub w: [f32; 3],
    /// Where the three corners lie in the source triangle.
    pub bary: [[f32; 3]; 3],
    /// Which source triangle.
    pub source: u32,
    /// Triangles of one object and material have the same.
    pub like: u32,
    /// The corners have the same normal: a flat face.
    pub even: bool,
}

/// Edge functions and the depth plane, relative to a tile corner.
pub struct Setup {
    pub a: [f32; 3],
    pub b: [f32; 3],
    pub c: [f32; 3],
    /// What an edge function has to be above: a sample exactly on an edge
    /// belongs to one of the two triangles.
    limit: [f32; 3],
    /// The distance: across, down, at the corner of the tile.
    plane: [f32; 3],
    pub inv_area: f32,
}

impl Setup {
    pub fn new(t: &STri, ox: f32, oy: f32) -> Option<Setup> {
        let x = t.x.map(f64::from);
        let y = t.y.map(f64::from);
        let area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if area.abs() < 1e-9 || !area.is_finite() {
            return None;
        }
        // Edge functions are positive inside, whichever way the triangle turns.
        let s = area.signum();
        let mut a = [0.0; 3];
        let mut b = [0.0; 3];
        let mut c = [0.0; 3];
        let mut limit = [0.0; 3];
        let mut plane = [0.0; 3];
        let over = 1.0 / (area * s);
        for i in 0..3 {
            let (j, k) = ((i + 1) % 3, (i + 2) % 3);
            let ea = (y[j] - y[k]) * s;
            let eb = (x[k] - x[j]) * s;
            let ec = (x[j] * y[k] - x[k] * y[j]) * s + ea * f64::from(ox) + eb * f64::from(oy);
            a[i] = ea as f32;
            b[i] = eb as f32;
            c[i] = ec as f32;
            if ea > 0.0 || (ea == 0.0 && eb > 0.0) {
                limit[i] = -f32::MIN_POSITIVE;
            }
            for (p, e) in plane.iter_mut().zip([ea, eb, ec]) {
                *p += e * over * f64::from(t.z[i]);
            }
        }
        let plane = plane.map(|p| p as f32);
        Some(Setup { a, b, c, limit, plane, inv_area: over as f32 })
    }
}

pub struct Tile {
    /// Per sample, then per pixel.
    pub z: Box<[f32]>,
    /// Number of the screen triangle plus 1; 0: nothing.
    pub id: Box<[u32]>,
}

impl Default for Tile {
    fn default() -> Tile {
        Tile {
            z: vec![0.0; PIXELS * 4].into_boxed_slice(),
            id: vec![0; PIXELS * 4].into_boxed_slice(),
        }
    }
}

/// Pixels that are tested together, in a row; also the side of a block.
const GROUP: usize = 8;

/// One group of eight pixels from column `x` on in rows y0..y1. `INSIDE`: the
/// triangle covers all of it, so that only the distance counts.
#[inline(always)]
fn block<const INSIDE: bool>(tile: &mut Tile, s: &Setup, id: u32, x: usize, y0: usize, y1: usize) {
    for (k, offset) in SAMPLES.iter().enumerate() {
        let column: [f32; GROUP] = std::array::from_fn(|i| (x + i) as f32 + offset[0]);
        for y in y0..y1 {
            let py = y as f32 + offset[1];
            let r: [f32; 3] = std::array::from_fn(|i| s.b[i] * py + s.c[i]);
            let rz = s.plane[1] * py + s.plane[2];
            let at = k * PIXELS + y * TILE + x;
            let (z, slot) = (&mut tile.z[at..at + GROUP], &mut tile.id[at..at + GROUP]);
            for i in 0..GROUP {
                let e = |j: usize| s.a[j] * column[i] + r[j];
                let d = s.plane[0] * column[i] + rz;
                let inside = (e(0) > s.limit[0]) & (e(1) > s.limit[1]) & (e(2) > s.limit[2]);
                if (d > z[i]) & (INSIDE | inside) {
                    z[i] = d;
                    slot[i] = id;
                }
            }
        }
    }
}

/// The same with the vector unit: the same sums in the same order.
#[cfg(target_arch = "x86_64")]
#[target_feature(enable = "avx2")]
#[inline]
fn block_avx2<const INSIDE: bool>(
    tile: &mut Tile,
    s: &Setup,
    id: u32,
    x: usize,
    y0: usize,
    y1: usize,
) {
    use std::arch::x86_64::*;
    assert!(x + GROUP <= TILE && y1 <= TILE);
    assert!(tile.z.len() == PIXELS * 4 && tile.id.len() == PIXELS * 4);
    let steps = _mm256_setr_ps(0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0);
    let number = _mm256_castsi256_ps(_mm256_set1_epi32(id as i32));
    for (k, offset) in SAMPLES.iter().enumerate() {
        let column = _mm256_add_ps(
            _mm256_add_ps(_mm256_set1_ps(x as f32), steps),
            _mm256_set1_ps(offset[0]),
        );
        let across: [__m256; 3] =
            std::array::from_fn(|i| _mm256_mul_ps(_mm256_set1_ps(s.a[i]), column));
        let deep = _mm256_mul_ps(_mm256_set1_ps(s.plane[0]), column);
        for y in y0..y1 {
            let py = y as f32 + offset[1];
            let d = _mm256_add_ps(deep, _mm256_set1_ps(s.plane[1] * py + s.plane[2]));
            let at = k * PIXELS + y * TILE + x;
            // SAFETY: `at + GROUP` is within both lists, by the lengths above.
            unsafe {
                let z = tile.z.as_mut_ptr().add(at);
                let old = _mm256_loadu_ps(z);
                let mut hit = _mm256_cmp_ps::<_CMP_GT_OQ>(d, old);
                if !INSIDE {
                    for i in 0..3 {
                        let e = _mm256_add_ps(across[i], _mm256_set1_ps(s.b[i] * py + s.c[i]));
                        let limit = _mm256_set1_ps(s.limit[i]);
                        hit = _mm256_and_ps(hit, _mm256_cmp_ps::<_CMP_GT_OQ>(e, limit));
                    }
                }
                if _mm256_testz_ps(hit, hit) != 0 {
                    continue;
                }
                let slot = tile.id.as_mut_ptr().add(at).cast::<f32>();
                _mm256_storeu_ps(z, _mm256_blendv_ps(old, d, hit));
                _mm256_storeu_ps(slot, _mm256_blendv_ps(_mm256_loadu_ps(slot), number, hit));
            }
        }
    }
}

/// Rows x0..x1, y0..y1 of the tile (in tile pixels), for each kind of `block`.
macro_rules! filler {
    ($(#[$with:meta])* $name:ident, $block:ident) => {
        $(#[$with])*
        fn $name(tile: &mut Tile, s: &Setup, id: u32, x0: usize, x1: usize, y0: usize, y1: usize) {
            // Whole groups of eight pixels: what lies outside the triangle fails the
            // test anyway.
            let x0 = x0 & !(GROUP - 1);
            if x1 - x0 <= GROUP || y1 - y0 <= GROUP {
                for x in (x0..x1).step_by(GROUP) {
                    $block::<false>(tile, s, id, x, y0, y1);
                }
                return;
            }
            // A large one: whole blocks are left out or need no test of their edges.
            for from in (y0 & !(GROUP - 1)..y1).step_by(GROUP) {
                let (top, low) = (from.max(y0), (from + GROUP).min(y1));
                for x in (x0..x1).step_by(GROUP) {
                    let (mut out, mut inside) = (false, true);
                    for i in 0..3 {
                        let (left, right) = (s.a[i] * x as f32, s.a[i] * (x + GROUP) as f32);
                        let (up, down) = (s.b[i] * top as f32, s.b[i] * low as f32);
                        // Rounding of large numbers must not decide.
                        let slack =
                            (left.abs().max(right.abs()) + up.abs().max(down.abs()) + s.c[i].abs()) * 1e-5;
                        out |= left.max(right) + up.max(down) + s.c[i] < -slack;
                        inside &= left.min(right) + up.min(down) + s.c[i] > slack;
                    }
                    if inside {
                        $block::<true>(tile, s, id, x, top, low);
                    } else if !out {
                        $block::<false>(tile, s, id, x, top, low);
                    }
                }
            }
        }
    };
}
filler!(fill, block);
filler!(
    #[cfg(target_arch = "x86_64")]
    #[target_feature(enable = "avx2")]
    fill_avx2,
    block_avx2
);

/// Draws triangle `t` (number `id`, from 1) into the tile at (ox, oy).
pub fn draw(tile: &mut Tile, t: &STri, id: u32, ox: usize, oy: usize, wide: bool) {
    let lo = |v: &[f32; 3], o: usize| (v[0].min(v[1]).min(v[2]) - o as f32).floor().max(0.0);
    let hi = |v: &[f32; 3], o: usize| (v[0].max(v[1]).max(v[2]) - o as f32).ceil().min(TILE as f32);
    let (x0, x1, y0, y1) = (lo(&t.x, ox), hi(&t.x, ox), lo(&t.y, oy), hi(&t.y, oy));
    if x0 >= x1 || y0 >= y1 {
        return;
    }
    let Some(s) = Setup::new(t, ox as f32, oy as f32) else { return };
    let (x0, x1, y0, y1) = (x0 as usize, x1 as usize, y0 as usize, y1 as usize);
    #[cfg(target_arch = "x86_64")]
    if wide {
        // SAFETY: `wide` is only set after the processor said it has AVX2.
        return unsafe { fill_avx2(tile, &s, id, x0, x1, y0, y1) };
    }
    let _ = wide;
    fill(tile, &s, id, x0, x1, y0, y1);
}

pub fn has_wide() -> bool {
    #[cfg(target_arch = "x86_64")]
    {
        std::arch::is_x86_feature_detected!("avx2")
    }
    #[cfg(not(target_arch = "x86_64"))]
    {
        false
    }
}
