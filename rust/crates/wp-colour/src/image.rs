use super::{Triple, pack, unpack};
use rayon::prelude::*;

fn bin([r, g, b]: Triple) -> usize {
    let q = |c: f64| (c * 15. + 0.5).clamp(0., 15.) as usize;
    q(r) * 256 + q(g) * 16 + q(b)
}

/// Sort occupied bins by visible coverage, breaking ties by RGB index.
pub fn palette(pixels: &[u32], count: usize) -> Vec<u32> {
    let mut bins = vec![[0u64; 4]; 4096];
    for &p in pixels {
        if p >> 24 == 0 {
            continue;
        }
        let key = bin(unpack(p));
        for (sum, x) in bins[key].iter_mut().zip(p.to_be_bytes()) {
            *sum += u64::from(x)
        }
    }
    bins.sort_by_key(|b| std::cmp::Reverse(b[0]));
    bins.into_iter()
        .take(count)
        .take_while(|b| b[0] != 0)
        .map(|[a, r, g, b]| pack([r, g, b].map(|v| v as f64 / a as f64), 255))
        .collect()
}

fn statistics(pixels: &[u32]) -> Option<(Triple, Triple)> {
    let mut s = [0.; 3];
    let mut sq = [0.; 3];
    let mut n = 0.;
    for &p in pixels {
        let a = (p >> 24) as f64;
        if a == 0. {
            continue;
        }
        n += a;
        for (i, c) in unpack(p).into_iter().enumerate() {
            s[i] += c * a;
            sq[i] += c * c * a
        }
    }
    if n == 0. {
        return None;
    }
    let mean = s.map(|x| x / n);
    Some((mean, std::array::from_fn(|i| libm::sqrt((sq[i] / n - mean[i] * mean[i]).max(0.)))))
}

/// Match channel moments, optionally steering towards the nearest reference
/// swatch. All reductions have a fixed order, independent of the worker count.
pub fn transfer(pixels: &mut [u32], reference: &[u32], strength: f64, flags: u32) {
    if strength <= 0. {
        return;
    }
    let (Some((mean, sd)), Some((target, spread))) = (statistics(pixels), statistics(reference))
    else {
        return;
    };
    let mut lookup = Vec::new();
    if flags & 1 != 0 {
        let swatches: Vec<_> = palette(reference, 24).into_iter().map(unpack).collect();
        lookup = (0usize..4096)
            .map(|i| {
                let c = [i >> 8, (i >> 4) & 15, i & 15].map(|v| v as f64 / 15.);
                let mut best = f64::MAX;
                let mut nearest = c;
                for &s in &swatches {
                    let mut d = 0.;
                    for j in 0..3 {
                        let t = c[j] - s[j];
                        d += t * t
                    }
                    if d < best {
                        best = d;
                        nearest = s
                    }
                }
                nearest
            })
            .collect();
    }
    pixels.par_chunks_mut(16384).for_each(|part| {
        for p in part {
            let alpha = *p >> 24;
            if alpha == 0 {
                continue;
            }
            let rgb = unpack(*p);
            let [r, g, b] = rgb;
            if (flags & 2 != 0 && r > 0.35 && r > g && g > b && r - b > 0.08 && r - g < 0.35)
                || (flags & 4 != 0 && r.max(g).max(b) < 0.22)
            {
                continue;
            }
            let mut mapped = std::array::from_fn(|i| {
                target[i] + (rgb[i] - mean[i]) * spread[i] / sd[i].max(0.01)
            });
            if !lookup.is_empty() {
                let s = lookup[bin(mapped)];
                for i in 0..3 {
                    mapped[i] = 0.25 * mapped[i] + 0.75 * s[i]
                }
            }
            *p = pack(std::array::from_fn(|i| rgb[i] + strength * (mapped[i] - rgb[i])), alpha)
        }
    });
}

/// Chamfer distance in fifths of a pixel. Diagonal travel costs seven
/// units, so sloping outlines cast a continuous band of shade.
/// The gradient of the clipped height field defines the surface normal.
pub fn shade(
    pixels: &[u32],
    width: usize,
    angle: f64,
    steps: usize,
    soft: bool,
) -> Option<(Vec<u32>, Vec<u32>)> {
    let n = pixels.len();
    if width == 0
        || n == 0
        || n > super::LIMIT
        || n % width != 0
        || !(1..=64).contains(&steps)
        || !angle.is_finite()
    {
        return None;
    }
    let mut heights = vec![0u16; n];
    for back in [false, true] {
        for k in 0..n {
            let i = if back { n - 1 - k } else { k };
            if pixels[i] >> 24 == 0 {
                continue;
            }
            if i < width || i + width >= n || i % width == 0 || i % width == width - 1 {
                heights[i] = 5;
                continue;
            }
            let mut h = if back { heights[i] } else { 320 };
            for (j, cost) in [(1, 5), (width, 5), (width - 1, 7), (width + 1, 7)] {
                let p = if back { i + j } else { i - j };
                h = h.min(if pixels[i] == pixels[p] { heights[p] + cost } else { cost })
            }
            heights[i] = h;
        }
    }
    let x = libm::cos(angle.to_radians());
    let y = libm::sin(angle.to_radians());
    let mut dark = vec![0; n];
    let mut light = vec![0; n];
    dark.par_iter_mut().zip(light.par_iter_mut()).enumerate().for_each(|(i, (d, l))| {
        let h = heights[i] as usize;
        if h == 0 {
            return;
        }
        // Smooth the normal even for stepped shade. Quantising a one-pixel
        // derivative would turn individual stair steps into long stripes.
        let radius = if soft { 6 } else { 3 };
        let sample = |p: usize| if pixels[p] == pixels[i] { heights[p] as f64 } else { 0. };
        let mut nx = 0.;
        let mut ny = 0.;
        for k in 1..=radius {
            if i % width >= k {
                nx += sample(i - k)
            }
            if i % width + k < width {
                nx -= sample(i + k)
            }
            if i >= k * width {
                ny += sample(i - k * width)
            }
            if i + k * width < n {
                ny -= sample(i + k * width)
            }
        }
        let v = (x * nx + y * ny) / (5 * radius * (radius + 1)) as f64;
        let value = if soft {
            v.abs().min(1.)
        } else {
            libm::round(v.abs().min(1.) * steps as f64) / steps as f64
        };
        let a = (value * 0.6 * (pixels[i] >> 24) as f64 + 0.5) as u32;
        if v < 0. { *d = a << 24 } else { *l = a * 0x01010101 }
    });
    Some((dark, light))
}

/// Smallest alpha that still permits the chosen backdrop to be removed
/// without taking a foreground component outside the RGB cube.
pub fn remove_colour(p: u32, key: Triple) -> u32 {
    let rgb = unpack(p);
    let mut keep = 0.0f64;
    for (c, k) in rgb.into_iter().zip(key) {
        if c < k {
            keep = keep.max((k - c) / k)
        } else if c > k {
            keep = keep.max((c - k) / (1. - k))
        }
    }
    if keep == 0. {
        return 0;
    }
    pack(
        std::array::from_fn(|i| key[i] + (rgb[i] - key[i]) / keep),
        ((p >> 24) as f64 * keep + 0.5) as u32,
    )
}
