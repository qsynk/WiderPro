//! Repeatable noise: the same on every platform and at every run.

#[inline]
pub fn hash(mut x: u32) -> u32 {
    x ^= x >> 16;
    x = x.wrapping_mul(0x7feb_352d);
    x ^= x >> 15;
    x = x.wrapping_mul(0x846c_a68b);
    x ^ (x >> 16)
}

#[inline]
pub fn hash2(x: i32, y: i32, seed: u32) -> u32 {
    let s = hash((y as u32).wrapping_add(seed.wrapping_mul(0x85eb_ca6b)).wrapping_add(0x123_4567));
    hash((x as u32).wrapping_mul(0x9e37_79b1) ^ s)
}

#[inline]
pub fn hash3(x: i32, y: i32, z: i32, seed: u32) -> u32 {
    hash(hash2(x, y, seed).wrapping_add((z as u32).wrapping_mul(0xc2b2_ae35)))
}

/// Evenly spread in 0..1.
#[inline]
pub fn unit(h: u32) -> f32 {
    (h >> 8) as f32 / 16_777_216.0
}

/// Bell-shaped around 0 with a deviation of 1.
#[inline]
pub fn gaussian(h: u32) -> f32 {
    let (a, b) = (unit(h).max(1e-7), unit(hash(h ^ 0x9e37_79b9)));
    (-2.0 * a.ln()).sqrt() * (b * std::f32::consts::TAU).cos()
}

#[inline]
fn fade(t: f32) -> f32 {
    t * t * t * (t * (t * 6.0 - 15.0) + 10.0)
}

#[inline]
fn slope(h: u32, x: f32, y: f32, z: f32) -> f32 {
    let (u, v) = match h % 12 {
        0..4 => (x, y),
        4..8 => (x, z),
        _ => (y, z),
    };
    (if h & 1 == 0 { u } else { -u }) + if h & 2 == 0 { v } else { -v }
}

/// Smooth gradient noise in about -1..1. `z` is usually time.
pub fn perlin(x: f32, y: f32, z: f32, seed: u32) -> f32 {
    let (x, y, z) = (x.clamp(-1e6, 1e6), y.clamp(-1e6, 1e6), z.clamp(-1e6, 1e6));
    let (fx, fy, fz) = (x.floor(), y.floor(), z.floor());
    let (ix, iy, iz) = (fx as i32, fy as i32, fz as i32);
    let (dx, dy, dz) = (x - fx, y - fy, z - fz);
    let (u, v, w) = (fade(dx), fade(dy), fade(dz));
    let corner = |cx: i32, cy: i32, cz: i32| {
        let h = hash3(ix + cx, iy + cy, iz + cz, seed);
        slope(h, dx - cx as f32, dy - cy as f32, dz - cz as f32)
    };
    let lerp = |a: f32, b: f32, t: f32| a + (b - a) * t;
    let plane = |cz: i32| {
        let top = lerp(corner(0, 0, cz), corner(1, 0, cz), u);
        let below = lerp(corner(0, 1, cz), corner(1, 1, cz), u);
        lerp(top, below, v)
    };
    let near = plane(0);
    if w == 0.0 { near } else { lerp(near, plane(1), w) }
}

/// Several sizes of [`perlin`] on top of each other, still in about -1..1.
/// `rough` is the weight of each finer size, 0..1.
pub fn fractal(x: f32, y: f32, z: f32, octaves: u32, rough: f32, seed: u32) -> f32 {
    let (mut sum, mut weight, mut total, mut scale) = (0.0, 1.0, 0.0, 1.0);
    for i in 0..octaves.clamp(1, 10) {
        sum += weight * perlin(x * scale, y * scale, z, seed.wrapping_add(i * 1013));
        total += weight;
        weight *= rough.clamp(0.0, 1.0);
        scale *= 2.0;
    }
    sum / total
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn noise_is_smooth_even_and_repeatable() {
        let (mut lo, mut hi, mut sum) = (f32::MAX, f32::MIN, 0.0);
        for i in 0..40_000 {
            let (x, y) = ((i % 200) as f32 * 0.137, (i / 200) as f32 * 0.171);
            let v = fractal(x, y, 0.4, 4, 0.5, 9);
            assert!((v - fractal(x + 1e-3, y, 0.4, 4, 0.5, 9)).abs() < 0.03);
            lo = lo.min(v);
            hi = hi.max(v);
            sum += v;
        }
        assert!(lo > -1.1 && lo < -0.4 && hi < 1.1 && hi > 0.4, "{lo} {hi}");
        assert!((sum / 40_000.0f32).abs() < 0.05);
        assert_eq!(hash2(3, 4, 5), hash2(3, 4, 5));
        assert_ne!(hash2(3, 4, 5), hash2(4, 3, 5));
    }
}
