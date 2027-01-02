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
