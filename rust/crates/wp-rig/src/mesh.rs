//! Triangle scan conversion in pixel-edge coordinates. Both neighbours walk
//! a common edge top to bottom and use the same half-open span convention.
use super::*;
use rayon::prelude::*;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Raster {
    pub width: i32,
    pub height: i32,
    pub x: i32,
    pub y: i32,
}
impl Raster {
    pub fn size(self) -> Option<usize> {
        let n = i64::from(self.width) * i64::from(self.height);
        (self.width > 0 && self.height > 0 && n <= 134217728).then_some(n as usize)
    }
}
pub trait Channel: Copy + Send + Sync + Default + Into<u32> {
    fn from_int(x: u64) -> Self;
}
impl Channel for u8 {
    fn from_int(x: u64) -> Self {
        x as Self
    }
}
impl Channel for u16 {
    fn from_int(x: u64) -> Self {
        x as Self
    }
}
fn sample<T: Channel, const PRE: bool>(src: &[[T; 4]], r: Raster, x: f64, y: f64) -> [T; 4] {
    let fixed = |v: f64| {
        let d = (v - 0.5) * 256.;
        (d + libm::copysign(0.5, d)) as i64
    };
    let u = fixed(x);
    let v = fixed(y);
    let a = u >> 8;
    let b = v >> 8;
    if a < -1 || b < -1 || a >= i64::from(r.width) || b >= i64::from(r.height) {
        return [T::default(); 4];
    }
    let (a, b) = (a as i32, b as i32);
    let at = |x: i32, y: i32| {
        if x >= 0 && y >= 0 && x < r.width && y < r.height {
            src[(y * r.width + x) as usize]
        } else {
            [T::default(); 4]
        }
    };
    let fx = (u & 255) as u64;
    let fy = (v & 255) as u64;
    if fx == 0 && fy == 0 {
        return at(a, b);
    }
    let pixels = if a >= 0 && b >= 0 && a + 1 < r.width && b + 1 < r.height {
        let i = (b * r.width + a) as usize;
        let j = i + r.width as usize;
        [src[i], src[i + 1], src[j], src[j + 1]]
    } else {
        [at(a, b), at(a + 1, b), at(a, b + 1), at(a + 1, b + 1)]
    };
    let weights = [(256 - fx) * (256 - fy), fx * (256 - fy), (256 - fx) * fy, fx * fy];
    if PRE {
        return std::array::from_fn(|k| {
            let mut v = 32768u32;
            for j in 0..4 {
                v += pixels[j][k].into() * weights[j] as u32;
            }
            T::from_int(u64::from(v >> 16))
        });
    }
    let mut acc = [0_u64; 4];
    for (c, t) in pixels.into_iter().zip(weights) {
        let w = u64::from(c[3].into()) * t;
        acc[3] += w;
        for k in 0..3 {
            acc[k] += u64::from(c[k].into()) * w;
        }
    }
    let alpha = acc[3];
    if alpha < 32768 {
        return [T::default(); 4];
    }
    std::array::from_fn(|k| {
        T::from_int(if k == 3 { (alpha + 32768) >> 16 } else { (acc[k] + alpha / 2) / alpha })
    })
}
fn bound(t: f64, n: i32) -> usize {
    (libm::ceil(t - 0.5) as i32).clamp(0, n) as usize
}
const BAND: usize = 16;
pub fn warp<T: Channel>(
    src: &[[T; 4]],
    input: Raster,
    dst: &mut [[T; 4]],
    output: Raster,
    g: Grid,
    nodes: &[Point],
) -> Option<()> {
    warp_pixels::<T, false>(src, input, dst, output, g, nodes)
}
/// With premultiplied pixels each channel is linear, so the native surface can be used directly.
pub fn warp_pixels<T: Channel, const PRE: bool>(
    src: &[[T; 4]],
    input: Raster,
    dst: &mut [[T; 4]],
    output: Raster,
    g: Grid,
    nodes: &[Point],
) -> Option<()> {
    if src.len() != input.size()?
        || dst.len() != output.size()?
        || nodes.len() != g.count()?
        || !nodes.iter().all(|p| p.valid())
    {
        return None;
    }
    let origin = Point { x: f64::from(output.x), y: f64::from(output.y) };
    let w = g.width as usize;
    let cols = output.width as usize;
    let mut bins = vec![Vec::new(); (output.height as usize).div_ceil(BAND)];
    let mut entries = 0usize;
    // Adjacent stationary cells on a row have exactly the same inverse map.
    // Join their spans before binning, preserving row order across folds.
    let fixed = |i: usize| {
        let d = nodes[i] - g.point(i);
        d.x.abs() < 1e-10 && d.y.abs() < 1e-10
    };
    let mut next = 0;
    while next < nodes.len() - w {
        let i = next;
        next += 1;
        if next % w == 0 {
            continue;
        }
        if fixed(i) && fixed(i + w) && fixed(next) && fixed(next + w) {
            while (next + 1) % w != 0 && fixed(next + 1) && fixed(next + 1 + w) {
                next += 1;
            }
        }
        for ids in [[i, next, next + w], [i, next + w, i + w]] {
            let [a, b, c] = ids.map(|k| nodes[k] - origin);
            if a.x.min(b.x).min(c.x) >= f64::from(output.width) || a.x.max(b.x).max(c.x) <= 0. {
                continue;
            }
            let lo = bound(a.y.min(b.y).min(c.y), output.height);
            let hi = bound(a.y.max(b.y).max(c.y), output.height);
            if hi <= lo {
                continue;
            }
            for bin in &mut bins[lo / BAND..hi.div_ceil(BAND)] {
                entries += 1;
                if entries > 8_000_000 {
                    return None;
                }
                bin.push(ids);
            }
        }
    }
    dst.par_chunks_mut(cols * BAND).enumerate().for_each(|(index, band)| {
        band.fill([T::default(); 4]);
        let offset = BAND * index;
        for &ids in &bins[index] {
            let [a, b, c] = ids.map(|k| nodes[k] - origin);
            let [s, t, u] = ids.map(|k| g.point(k));
            let v = b - a;
            let z = c - a;
            let det = v.x * z.y - v.y * z.x;
            if det.abs() < 1e-10 {
                continue;
            }
            let dx = ((t - s) * z.y - (u - s) * v.y) * (1. / det);
            let dy = ((u - s) * v.x - (t - s) * z.x) * (1. / det);
            let mut edges = [a, b, c];
            edges.sort_unstable_by(|a, b| a.y.total_cmp(&b.y));
            let [top, mid, end] = edges;
            let low = offset.max(bound(top.y, output.height));
            let high = (offset + band.len() / cols).min(bound(end.y, output.height));
            for y in low..high {
                let py = y as f64 + 0.5;
                let cut = |a: Point, b: Point| a.x + (py - a.y) * (b.x - a.x) / (b.y - a.y);
                let left = cut(top, end);
                let right = if py < mid.y { cut(top, mid) } else { cut(mid, end) };
                let begin = bound(left.min(right), output.width);
                let finish = bound(left.max(right), output.width);
                let row = (y - offset) * cols;
                let span = &mut band[row + begin..row + finish];
                let mut p = s + dx * (begin as f64 + 0.5 - a.x) + dy * (py - a.y);
                if (dx.x - 1.).abs() < 1e-10
                    && dx.y.abs() < 1e-10
                    && (p.x.fract() - 0.5).abs() < 1e-8
                    && (p.y.fract() - 0.5).abs() < 1e-8
                    && p.y < f64::from(input.height)
                    && p.x as usize + span.len() <= input.width as usize
                {
                    let start = p.y as usize * input.width as usize + p.x as usize;
                    let source = &src[start..start + span.len()];
                    if PRE {
                        for (pixel, value) in span.iter_mut().zip(source) {
                            if value[3].into() != 0 {
                                *pixel = *value;
                            }
                        }
                    } else {
                        span.copy_from_slice(source);
                    }
                } else {
                    for pixel in span {
                        let value = sample::<T, PRE>(src, input, p.x, p.y);
                        // A transparent cell folded back over the silhouette must not cut it away.
                        if !PRE || value[3].into() != 0 {
                            *pixel = value;
                        }
                        p = p + dx;
                    }
                }
            }
        }
    });
    Some(())
}
