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
}

/// Edge functions and the depth plane, relative to a tile corner.
pub struct Setup {
    pub a: [f32; 3],
    pub b: [f32; 3],
    pub c: [f32; 3],
    /// Whether a sample exactly on the edge belongs to the triangle.
    own: [bool; 3],
    z: [f32; 3],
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
        let mut own = [false; 3];
        for i in 0..3 {
            let (j, k) = ((i + 1) % 3, (i + 2) % 3);
            let ea = (y[j] - y[k]) * s;
            let eb = (x[k] - x[j]) * s;
            let ec = (x[j] * y[k] - x[k] * y[j]) * s + ea * f64::from(ox) + eb * f64::from(oy);
            a[i] = ea as f32;
            b[i] = eb as f32;
            c[i] = ec as f32;
            own[i] = ea > 0.0 || (ea == 0.0 && eb > 0.0);
        }
        Some(Setup { a, b, c, own, z: t.z, inv_area: (1.0 / (area * s)) as f32 })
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

/// Rows x0..x1, y0..y1 of the tile (in tile pixels).
#[inline(always)]
fn fill(tile: &mut Tile, s: &Setup, id: u32, x0: usize, x1: usize, y0: usize, y1: usize) {
    let [a0, a1, a2] = s.a;
    let [o0, o1, o2] = s.own;
    let [z0, z1, z2] = s.z.map(|z| z * s.inv_area);
    // Whole groups of eight pixels, so that the compiler works on them at
    // once; what lies outside the triangle fails the test anyway.
    const GROUP: usize = 8;
    let (x0, x1) = (x0 & !(GROUP - 1), x1.next_multiple_of(GROUP).min(TILE));
    for (k, offset) in SAMPLES.iter().enumerate() {
        let column: [f32; GROUP] = std::array::from_fn(|i| i as f32 + offset[0]);
        for y in y0..y1 {
            let py = y as f32 + offset[1];
            let r0 = s.b[0] * py + s.c[0];
            let r1 = s.b[1] * py + s.c[1];
            let r2 = s.b[2] * py + s.c[2];
            let row = k * PIXELS + y * TILE;
            let zs = tile.z[row + x0..row + x1].chunks_exact_mut(GROUP);
            let ids = tile.id[row + x0..row + x1].chunks_exact_mut(GROUP);
            for (g, (z, slot)) in zs.zip(ids).enumerate() {
                let (Ok(z), Ok(slot)) =
                    (<&mut [f32; GROUP]>::try_from(z), <&mut [u32; GROUP]>::try_from(slot))
                else {
                    continue;
                };
                let start = (x0 + g * GROUP) as f32;
                let mut pass = [false; GROUP];
                let mut depth = [0.0f32; GROUP];
                for i in 0..GROUP {
                    let px = start + column[i];
                    let e0 = a0 * px + r0;
                    let e1 = a1 * px + r1;
                    let e2 = a2 * px + r2;
                    let inside = ((e0 > 0.0) | (o0 & (e0 == 0.0)))
                        & ((e1 > 0.0) | (o1 & (e1 == 0.0)))
                        & ((e2 > 0.0) | (o2 & (e2 == 0.0)));
                    depth[i] = e0 * z0 + e1 * z1 + e2 * z2;
                    pass[i] = inside & (depth[i] > z[i]);
                }
                for i in 0..GROUP {
                    z[i] = if pass[i] { depth[i] } else { z[i] };
                }
                for i in 0..GROUP {
                    slot[i] = if pass[i] { id } else { slot[i] };
                }
            }
        }
    }
}

#[cfg(target_arch = "x86_64")]
#[target_feature(enable = "avx2")]
fn fill_avx2(tile: &mut Tile, s: &Setup, id: u32, x0: usize, x1: usize, y0: usize, y1: usize) {
    fill(tile, s, id, x0, x1, y0, y1);
}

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
