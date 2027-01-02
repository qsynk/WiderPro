//! Value noise from hashed numbers, and the outlines of a field.

pub fn hash(a: u32, b: u32, c: u32) -> u32 {
    let mut h = a.wrapping_mul(0x9E37_79B1) ^ b.wrapping_mul(0x85EB_CA77);
    h = (h ^ c.wrapping_mul(0xC2B2_AE3D)).wrapping_add(0x1656_67B1);
    h = (h ^ (h >> 15)).wrapping_mul(0x2545_F491);
    h = (h ^ (h >> 13)).wrapping_mul(0x8229_6D2D);
    h ^ (h >> 16)
}

/// 0..1 for one thing of one particle.
pub fn rnd(seed: u32, i: u32, salt: u32) -> f64 {
    f64::from(hash(seed, i, salt) >> 8) / f64::from(1u32 << 24)
}

pub fn fract(v: f64) -> f64 {
    v - v.floor()
}

pub fn smooth(t: f64) -> f64 {
    let t = t.clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

/// -1..1.
pub fn noise(x: f64, y: f64, seed: u32) -> f64 {
    let (xi, yi) = (x.floor(), y.floor());
    let (u, v) = (smooth(x - xi), smooth(y - yi));
    let (xi, yi) = (xi as i64 as u32, yi as i64 as u32);
    let at = |dx: u32, dy: u32| rnd(seed, xi.wrapping_add(dx), yi.wrapping_add(dy)) * 2.0 - 1.0;
    let top = at(0, 0) + (at(1, 0) - at(0, 0)) * u;
    let low = at(0, 1) + (at(1, 1) - at(0, 1)) * u;
    top + (low - top) * v
}

/// A field on a grid of `nx` x `ny` points, `cell` pixels apart from `origin`.
pub struct Field {
    pub nx: usize,
    pub ny: usize,
    pub cell: f64,
    pub origin: [f64; 2],
    pub v: Vec<f32>,
}

impl Field {
    pub fn new(area: [f64; 4], cell: f64, f: impl Fn(f64, f64) -> f64) -> Field {
        let mut cell = cell.max(1.0);
        let (w, h) = ((area[2] - area[0]).max(1.0), (area[3] - area[1]).max(1.0));
        cell = cell.max((w * h / 60_000.0).sqrt());
        let (nx, ny) = ((w / cell) as usize + 3, (h / cell) as usize + 3);
        let origin = [area[0] - cell, area[1] - cell];
        let mut v = vec![-1.0f32; nx * ny];
        // The border stays outside, so that every outline closes.
        for y in 1..ny - 1 {
            for x in 1..nx - 1 {
                v[y * nx + x] = f(origin[0] + x as f64 * cell, origin[1] + y as f64 * cell) as f32;
            }
        }
        Field { nx, ny, cell, origin, v }
    }

    /// Closed, rounded outlines where the field passes `level`.
    pub fn outlines(&self, level: f32) -> Vec<Vec<[f32; 2]>> {
        let (nx, ny) = (self.nx, self.ny);
        // Edges are numbered: 2 * point for the one to the right, + 1 down.
        let mut next = vec![usize::MAX; nx * ny * 2];
        let mut starts = Vec::new();
        for y in 0..ny - 1 {
            for x in 0..nx - 1 {
                let i = y * nx + x;
                let c = [self.v[i], self.v[i + 1], self.v[i + nx + 1], self.v[i + nx]];
                let mut k = 0;
                for (bit, value) in c.iter().enumerate() {
                    k |= usize::from(*value > level) << bit;
                }
                if k == 0 || k == 15 {
                    continue;
                }
                let (top, right, bottom, left) = (2 * i, 2 * (i + 1) + 1, 2 * (i + nx), 2 * i + 1);
                let mut join = |a: usize, b: usize| {
                    next[a] = b;
                    starts.push(a);
                };
                match k {
                    1 => join(top, left),
                    2 => join(right, top),
                    3 => join(right, left),
                    4 => join(bottom, right),
                    5 => {
                        join(top, right);
                        join(bottom, left);
                    }
                    6 => join(bottom, top),
                    7 => join(bottom, left),
                    8 => join(left, bottom),
                    9 => join(top, bottom),
                    10 => {
                        join(right, bottom);
                        join(left, top);
                    }
                    11 => join(right, bottom),
                    12 => join(left, right),
                    13 => join(top, right),
                    14 => join(left, top),
                    _ => {}
                }
            }
        }
        let point = |e: usize| {
            let (i, down) = (e / 2, e % 2 == 1);
            let j = if down { i + nx } else { i + 1 };
            let (a, b) = (self.v[i], self.v[j]);
            let t = f64::from(((level - a) / (b - a)).clamp(0.0, 1.0));
            let (x, y) = ((i % nx) as f64, (i / nx) as f64);
            let (x, y) = if down { (x, y + t) } else { (x + t, y) };
            [(self.origin[0] + x * self.cell) as f32, (self.origin[1] + y * self.cell) as f32]
        };
        let mut out = Vec::new();
        for s in starts {
            let mut e = s;
            let mut line = Vec::new();
            while next[e] != usize::MAX {
                line.push(point(e));
                e = std::mem::replace(&mut next[e], usize::MAX);
            }
            if line.len() >= 6 {
                out.push(round(&round(&thin(&line))));
            }
        }
        out
    }
}

/// Every second point: the grid's steps are not drawn.
fn thin(line: &[[f32; 2]]) -> Vec<[f32; 2]> {
    if line.len() < 12 {
        return line.to_vec();
    }
    line.iter().step_by(2).copied().collect()
}

/// Corners cut once (Chaikin).
fn round(line: &[[f32; 2]]) -> Vec<[f32; 2]> {
    let n = line.len();
    let mut out = Vec::with_capacity(n * 2);
    for i in 0..n {
        let (a, b) = (line[i], line[(i + 1) % n]);
        out.push([a[0] * 0.75 + b[0] * 0.25, a[1] * 0.75 + b[1] * 0.25]);
        out.push([a[0] * 0.25 + b[0] * 0.75, a[1] * 0.25 + b[1] * 0.75]);
    }
    out
}
