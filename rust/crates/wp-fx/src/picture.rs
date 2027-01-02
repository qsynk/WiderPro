//! Pictures and the tools the effects share: parallel rows, sampling, blur.
//!
//! Pixels are `0xAARRGGBB`, premultiplied, as in a Qt picture.

use rayon::prelude::*;

pub type Rgba = [f32; 4];

/// The pixels an effect changes in place.
pub struct Picture<'a> {
    pub px: &'a mut [u32],
    pub w: usize,
    pub h: usize,
}

/// How the picture lies on the stage, and when it is shown.
#[derive(Clone, Copy, Debug)]
pub struct View {
    /// Pixels in one stage unit.
    pub ppu: f64,
    /// Stage to pixel: `x' = m[0]*x + m[2]*y + m[4]`, `y' = m[1]*x + m[3]*y + m[5]`.
    pub to_pixel: [f64; 6],
    /// Counted from 0.
    pub frame: f64,
    pub fps: f64,
    /// The result stays inside the art's own shape. Otherwise it covers the
    /// complete picture, as on an adjustment layer.
    pub keep_alpha: bool,
}

impl View {
    /// The stage origin in the middle of a picture at one pixel per unit.
    pub fn centred(w: usize, h: usize) -> View {
        View {
            ppu: 1.0,
            to_pixel: [1.0, 0.0, 0.0, 1.0, w as f64 / 2.0, h as f64 / 2.0],
            frame: 0.0,
            fps: 24.0,
            keep_alpha: false,
        }
    }
    /// A stage point in pixels. Pixel centres are at .5.
    pub fn pixel(&self, x: f64, y: f64) -> (f32, f32) {
        let m = &self.to_pixel;
        ((m[0] * x + m[2] * y + m[4]) as f32, (m[1] * x + m[3] * y + m[5]) as f32)
    }
    /// A length in stage units in pixels.
    pub fn px(&self, stage: f64) -> f32 {
        (stage * self.ppu) as f32
    }
    /// Pixel to stage. Patterns are computed in stage units, so they keep
    /// their place on the art when the view moves or zooms.
    pub fn to_stage(&self) -> Affine {
        let m = &self.to_pixel;
        let det = m[0] * m[3] - m[1] * m[2];
        if det.abs() < 1e-12 || !det.is_finite() {
            return Affine([1.0, 0.0, 0.0, 1.0, 0.0, 0.0]);
        }
        let (a, b, c, d) = (m[3] / det, -m[1] / det, -m[2] / det, m[0] / det);
        let (e, f) = (-(a * m[4] + c * m[5]), -(b * m[4] + d * m[5]));
        Affine([a as f32, b as f32, c as f32, d as f32, e as f32, f as f32])
    }
    /// The angle of a stage direction, in radians on the picture. Degrees are
    /// clockwise on screen, 0 points right.
    pub fn angle(&self, degrees: f64) -> f32 {
        let (s, c) = degrees.to_radians().sin_cos();
        let m = &self.to_pixel;
        (m[1] * c + m[3] * s).atan2(m[0] * c + m[2] * s) as f32
    }
    pub fn seconds(&self) -> f32 {
        (self.frame / self.fps.max(1.0)) as f32
    }
}

#[derive(Clone, Copy, Debug)]
pub struct Affine(pub [f32; 6]);

impl Affine {
    #[inline]
    pub fn map(&self, x: f32, y: f32) -> (f32, f32) {
        let m = &self.0;
        (m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5])
    }
}

// ---- Pixels ------------------------------------------------------------------

/// Red, green, blue, alpha in 0..255, still premultiplied.
#[inline]
pub fn unpack(c: u32) -> Rgba {
    [((c >> 16) & 255) as f32, ((c >> 8) & 255) as f32, (c & 255) as f32, (c >> 24) as f32]
}

/// Rounds and limits. Colour never exceeds alpha.
#[inline]
pub fn pack(c: Rgba) -> u32 {
    let a = (c[3] + 0.5).clamp(0.0, 255.0) as u32;
    let limit = a as f32;
    let [r, g, b] = [c[0], c[1], c[2]].map(|v| (v + 0.5).clamp(0.0, limit) as u32);
    a << 24 | r << 16 | g << 8 | b
}

/// Straight colour in 0..1 with alpha in 0..1.
#[inline]
pub fn straight(c: u32) -> Rgba {
    let [r, g, b, a] = unpack(c);
    if a <= 0.0 {
        return [0.0; 4];
    }
    let k = 1.0 / a;
    [r * k, g * k, b * k, a / 255.0]
}

/// The pixel of a straight colour in 0..1. Values outside are limited.
#[inline]
pub fn premultiply(c: Rgba) -> u32 {
    let a = c[3].clamp(0.0, 1.0) * 255.0;
    pack([c[0].clamp(0.0, 1.0) * a, c[1].clamp(0.0, 1.0) * a, c[2].clamp(0.0, 1.0) * a, a])
}

/// Brightness of a colour, in its own units.
#[inline]
pub fn luma(r: f32, g: f32, b: f32) -> f32 {
    0.2126 * r + 0.7152 * g + 0.0722 * b
}

#[inline]
pub fn mix(a: f32, b: f32, t: f32) -> f32 {
    a + (b - a) * t
}

#[inline]
pub fn mix4(a: Rgba, b: Rgba, t: f32) -> Rgba {
    [mix(a[0], b[0], t), mix(a[1], b[1], t), mix(a[2], b[2], t), mix(a[3], b[3], t)]
}

/// 0 below `lo`, 1 above `hi`, smooth between.
#[inline]
pub fn smoothstep(lo: f32, hi: f32, v: f32) -> f32 {
    if hi <= lo {
        return if v < lo { 0.0 } else { 1.0 };
    }
    let t = ((v - lo) / (hi - lo)).clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

// ---- Cells and fields -----------------------------------------------------------

/// What can be averaged: one number or four.
pub trait Cell: Copy + Send + Sync + Default {
    fn add(self, o: Self) -> Self;
    fn sub(self, o: Self) -> Self;
    fn mul(self, k: f32) -> Self;
}
impl Cell for f32 {
    #[inline]
    fn add(self, o: f32) -> f32 {
        self + o
    }
    #[inline]
    fn sub(self, o: f32) -> f32 {
        self - o
    }
    #[inline]
    fn mul(self, k: f32) -> f32 {
        self * k
    }
}
impl Cell for Rgba {
    #[inline]
    fn add(self, o: Rgba) -> Rgba {
        [self[0] + o[0], self[1] + o[1], self[2] + o[2], self[3] + o[3]]
    }
    #[inline]
    fn sub(self, o: Rgba) -> Rgba {
        [self[0] - o[0], self[1] - o[1], self[2] - o[2], self[3] - o[3]]
    }
    #[inline]
    fn mul(self, k: f32) -> Rgba {
        [self[0] * k, self[1] * k, self[2] * k, self[3] * k]
    }
}

/// What lies outside a picture.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Edge {
    Transparent,
    /// The outer pixels repeat.
    Clamp,
    Wrap,
    Mirror,
}

impl Edge {
    #[inline]
    fn index(self, i: i32, n: usize) -> Option<usize> {
        let m = n as i32;
        if (0..m).contains(&i) {
            return Some(i as usize);
        }
        match self {
            Edge::Transparent => None,
            Edge::Clamp => Some(i.clamp(0, m - 1) as usize),
            Edge::Wrap => Some(i.rem_euclid(m) as usize),
            Edge::Mirror => {
                let j = i.rem_euclid(2 * m);
                Some(if j < m { j } else { 2 * m - 1 - j } as usize)
            }
        }
    }
}

/// A picture of numbers in memory. `Field<Rgba>` holds premultiplied colour in
/// 0..255, a [`Plane`] one number for each pixel.
#[derive(Clone)]
pub struct Field<T> {
    pub w: usize,
    pub h: usize,
    pub data: Vec<T>,
}
pub type Plane = Field<f32>;

impl<T: Cell> Field<T> {
    pub fn new(w: usize, h: usize) -> Field<T> {
        Field { w, h, data: vec![T::default(); w * h] }
    }

    /// Fills a new field, rows in parallel. `f(x, y)`.
    pub fn from_fn(w: usize, h: usize, f: impl Fn(usize, usize) -> T + Sync) -> Field<T> {
        let mut out = Field::new(w, h);
        rows(&mut out.data, w, |y, row| {
            for (x, v) in row.iter_mut().enumerate() {
                *v = f(x, y);
            }
        });
        out
    }

    #[inline]
    pub fn row(&self, y: usize) -> &[T] {
        &self.data[y * self.w..(y + 1) * self.w]
    }

    #[inline]
    pub fn at(&self, x: i32, y: i32, edge: Edge) -> T {
        match (edge.index(x, self.w), edge.index(y, self.h)) {
            (Some(x), Some(y)) => self.data[y * self.w + x],
            _ => T::default(),
        }
    }

    /// Bilinear value at a place in pixels, where pixel centres are at .5.
    #[inline]
    pub fn sample(&self, x: f32, y: f32, edge: Edge) -> T {
        if !(x.abs() < 1e7 && y.abs() < 1e7) {
            return T::default();
        }
        let (x, y) = (x - 0.5, y - 0.5);
        let (fx, fy) = (x.floor(), y.floor());
        let (tx, ty) = (x - fx, y - fy);
        let (ix, iy) = (fx as i32, fy as i32);
        let (a, b, c, d) =
            if ix >= 0 && iy >= 0 && (ix as usize) + 1 < self.w && (iy as usize) + 1 < self.h {
                let i = iy as usize * self.w + ix as usize;
                let (top, below) = (&self.data[i..i + 2], &self.data[i + self.w..i + self.w + 2]);
                (top[0], top[1], below[0], below[1])
            } else {
                (
                    self.at(ix, iy, edge),
                    self.at(ix + 1, iy, edge),
                    self.at(ix, iy + 1, edge),
                    self.at(ix + 1, iy + 1, edge),
                )
            };
        let top = a.mul(1.0 - tx).add(b.mul(tx));
        let below = c.mul(1.0 - tx).add(d.mul(tx));
        top.mul(1.0 - ty).add(below.mul(ty))
    }

    /// Gaussian blur with this standard deviation in pixels, made of three box
    /// passes. Its cost does not depend on the size. It reaches `3 * sigma`.
    pub fn blur(&mut self, sigma: f32, edge: Edge) {
        self.blur_xy(sigma, sigma, edge);
    }

    pub fn blur_xy(&mut self, sigma_x: f32, sigma_y: f32, edge: Edge) {
        if self.data.is_empty() {
            return;
        }
        let mut tmp = Field::new(self.w, self.h);
        if let Some(b) = BoxPass::new(sigma_x) {
            if b.r == 0 {
                Small::of(&b).horizontal(self, &mut tmp, edge);
                std::mem::swap(self, &mut tmp);
            } else {
                for _ in 0..3 {
                    b.horizontal(self, &mut tmp, edge);
                    std::mem::swap(self, &mut tmp);
                }
            }
        }
        if let Some(b) = BoxPass::new(sigma_y) {
            if b.r == 0 {
                Small::of(&b).vertical(self, &mut tmp, edge);
                std::mem::swap(self, &mut tmp);
            } else {
                for _ in 0..3 {
                    b.vertical(self, &mut tmp, edge);
                    std::mem::swap(self, &mut tmp);
                }
            }
        }
    }

    /// Half the size, each value the mean of four.
    pub fn half(&self) -> Field<T> {
        let (w, h) = (self.w.div_ceil(2).max(1), self.h.div_ceil(2).max(1));
        Field::from_fn(w, h, |x, y| {
            let (x, y) = (2 * x as i32, 2 * y as i32);
            let e = Edge::Clamp;
            self.at(x, y, e)
                .add(self.at(x + 1, y, e))
                .add(self.at(x, y + 1, e))
                .add(self.at(x + 1, y + 1, e))
                .mul(0.25)
        })
    }
}

/// One box pass with a fractional radius, so small and growing blurs change
/// smoothly.
struct BoxPass {
    r: usize,
    /// Weight of the two outer samples.
    outer: f32,
    k: f32,
}

impl BoxPass {
    fn new(sigma: f32) -> Option<BoxPass> {
        if sigma.is_nan() || sigma <= 0.01 {
            return None;
        }
        // Each of three passes adds a third of the variance. `r` whole samples to
        // each side and two outer ones with the weight that gives it exactly.
        let part = sigma.min(2000.0) * sigma.min(2000.0) / 3.0;
        let r = (0.5 * (12.0 * part + 1.0).sqrt() - 0.5).floor();
        let outer =
            (2.0 * r + 1.0) * (r * (r + 1.0) - 3.0 * part) / (6.0 * (part - (r + 1.0) * (r + 1.0)));
        Some(BoxPass { r: r as usize, outer, k: 1.0 / (2.0 * r + 1.0 + 2.0 * outer) })
    }

    fn horizontal<T: Cell>(&self, src: &Field<T>, dst: &mut Field<T>, edge: Edge) {
        let r = self.r as i32;
        rows(&mut dst.data, src.w, |y, out| {
            let row = src.row(y);
            let get = |i: i32| edge.index(i, row.len()).map_or(T::default(), |i| row[i]);
            let mut sum = T::default();
            for i in -r..=r {
                sum = sum.add(get(i));
            }
            for (x, v) in out.iter_mut().enumerate() {
                let x = x as i32;
                let next = get(x + r + 1);
                *v = sum.add(get(x - r - 1).add(next).mul(self.outer)).mul(self.k);
                sum = sum.add(next).sub(get(x - r));
            }
        });
    }

    fn vertical<T: Cell>(&self, src: &Field<T>, dst: &mut Field<T>, edge: Edge) {
        let (w, h, r) = (src.w, src.h, self.r as i32);
        // Every block of rows starts its own sums, so blocks are independent.
        let block = h.div_ceil(rayon::current_num_threads()).max(16);
        let get = |y: i32| edge.index(y, h).map(|y| src.row(y));
        dst.data.par_chunks_mut(block * w).enumerate().for_each(|(b, out)| {
            let first = (b * block) as i32;
            let mut sum = vec![T::default(); w];
            for y in first - r..=first + r {
                if let Some(row) = get(y) {
                    for (s, v) in sum.iter_mut().zip(row) {
                        *s = s.add(*v);
                    }
                }
            }
            let none = vec![T::default(); w];
            for (i, line) in out.chunks_exact_mut(w).enumerate() {
                let y = first + i as i32;
                let before = get(y - r - 1).unwrap_or(&none);
                let next = get(y + r + 1).unwrap_or(&none);
                let last = get(y - r).unwrap_or(&none);
                for x in 0..w {
                    line[x] = sum[x].add(before[x].add(next[x]).mul(self.outer)).mul(self.k);
                    sum[x] = sum[x].add(next[x]).sub(last[x]);
                }
            }
        });
    }
}

/// The three passes of a very small blur, each of three samples, as one pass
/// of seven: the same weights for a third of the memory traffic. (Only within
/// three pixels of the border does the edge rule act once and not three times.)
struct Small {
    /// Weights of the samples 0, 1, 2 and 3 away.
    k: [f32; 4],
}

impl Small {
    fn of(b: &BoxPass) -> Small {
        let (a, o) = (b.k, b.outer * b.k);
        Small {
            k: [
                a * a * a + 6.0 * a * o * o,
                3.0 * a * a * o + 3.0 * o * o * o,
                3.0 * a * o * o,
                o * o * o,
            ],
        }
    }

    #[inline(always)]
    fn sum<T: Cell>(&self, at: impl Fn(i32) -> T) -> T {
        at(0)
            .mul(self.k[0])
            .add(at(-1).add(at(1)).mul(self.k[1]))
            .add(at(-2).add(at(2)).mul(self.k[2]))
            .add(at(-3).add(at(3)).mul(self.k[3]))
    }

    fn horizontal<T: Cell>(&self, src: &Field<T>, dst: &mut Field<T>, edge: Edge) {
        rows(&mut dst.data, src.w, |y, out| {
            let row = src.row(y);
            let w = row.len();
            let near = |x: usize| {
                self.sum(|i| edge.index(x as i32 + i, w).map_or(T::default(), |i| row[i]))
            };
            if w < 7 {
                out.iter_mut().enumerate().for_each(|(x, v)| *v = near(x));
                return;
            }
            for x in 0..3 {
                out[x] = near(x);
                out[w - 1 - x] = near(w - 1 - x);
            }
            for (v, part) in out[3..w - 3].iter_mut().zip(row.windows(7)) {
                *v = self.sum(|i| part[(3 + i) as usize]);
            }
        });
    }

    fn vertical<T: Cell>(&self, src: &Field<T>, dst: &mut Field<T>, edge: Edge) {
        let h = src.h;
        let none = vec![T::default(); src.w];
        rows(&mut dst.data, src.w, |y, out| {
            let line: [&[T]; 7] = std::array::from_fn(|i| {
                edge.index(y as i32 + i as i32 - 3, h).map_or(&none[..], |y| src.row(y))
            });
            for (x, v) in out.iter_mut().enumerate() {
                *v = self.sum(|i| line[(3 + i) as usize][x]);
            }
        });
    }
}

// ---- Rows ------------------------------------------------------------------------

/// Runs `f` compiled for the widest vectors this processor has. Loops that are
/// inlined into it are turned into AVX2 where the compiler can; nothing is
/// fused or reordered, so every processor gets the same numbers.
#[inline(always)]
pub fn widest<R>(f: impl FnOnce() -> R) -> R {
    #[cfg(target_arch = "x86_64")]
    if is_x86_feature_detected!("avx2") {
        #[target_feature(enable = "avx2")]
        unsafe fn run<R>(f: impl FnOnce() -> R) -> R {
            f()
        }
        // SAFETY: the processor has AVX2.
        return unsafe { run(f) };
    }
    f()
}

/// Calls `f(y, row)` for all rows, in parallel.
pub fn rows<T: Send>(data: &mut [T], w: usize, f: impl Fn(usize, &mut [T]) + Sync) {
    if w == 0 || data.is_empty() {
        return;
    }
    // Small pictures are done before other threads wake up.
    if data.len() < 1 << 14 {
        widest(|| data.chunks_exact_mut(w).enumerate().for_each(|(y, row)| f(y, row)));
        return;
    }
    let at_least = (1usize << 13).div_ceil(w);
    data.par_chunks_exact_mut(w)
        .with_min_len(at_least)
        .enumerate()
        .for_each(|(y, row)| widest(|| f(y, row)));
}

impl Picture<'_> {
    /// Changes every pixel by itself. Clear pixels stay clear and are skipped.
    pub fn each_visible(&mut self, f: impl Fn(u32) -> u32 + Sync) {
        rows(self.px, self.w, |_, row| {
            for p in row.iter_mut().filter(|p| **p >> 24 != 0) {
                *p = f(*p);
            }
        });
    }

    /// `f(x, y, pixel)` for every pixel, clear ones too.
    pub fn each(&mut self, f: impl Fn(usize, usize, u32) -> u32 + Sync) {
        rows(self.px, self.w, |y, row| {
            for (x, p) in row.iter_mut().enumerate() {
                *p = f(x, y, *p);
            }
        });
    }

    /// Premultiplied colour in 0..255.
    pub fn to_field(&self) -> Field<Rgba> {
        self.map(unpack)
    }

    pub fn map<T: Cell>(&self, f: impl Fn(u32) -> T + Sync) -> Field<T> {
        let (px, w) = (&*self.px, self.w);
        Field::from_fn(self.w, self.h, |x, y| f(px[y * w + x]))
    }

    pub fn set(&mut self, field: &Field<Rgba>) {
        assert_eq!((field.w, field.h), (self.w, self.h));
        self.each(|x, y, _| pack(field.data[y * field.w + x]));
    }

    /// Moves pixels: the result at each place is the picture at `from(x, y)`,
    /// in pixels with centres at .5. The premultiplied source is read
    /// bilinearly.
    pub fn warp(&mut self, edge: Edge, from: impl Fn(f32, f32) -> (f32, f32) + Sync) {
        let src = self.to_field();
        self.each(|x, y, _| {
            let (sx, sy) = from(x as f32 + 0.5, y as f32 + 0.5);
            pack(src.sample(sx, sy, edge))
        });
    }
}

// ---- Flat places ---------------------------------------------------------------

/// The side of the squares in which [`Picture::calm`] answers.
pub const CALM: usize = 16;

impl Picture<'_> {
    /// For each square of [`CALM`] pixels, row by row: true when all pixels in
    /// it and within `reach` of it are one and the same. An effect that only
    /// moves or averages colour within that reach leaves such a square as it
    /// is. Most of a drawing is flat, so most of it can be passed over.
    pub fn calm(&self, reach: usize) -> Vec<bool> {
        let (w, h) = (self.w, self.h);
        let (tw, th) = (w.div_ceil(CALM), h.div_ceil(CALM));
        // The one colour of each square, if it has one.
        let mut one: Vec<Option<u32>> = vec![None; tw * th];
        rows(&mut one, tw.max(1), |ty, out| {
            for (tx, v) in out.iter_mut().enumerate() {
                let x = tx * CALM..(tx * CALM + CALM).min(w);
                let first = self.px[ty * CALM * w + x.start];
                let same = (ty * CALM..(ty * CALM + CALM).min(h))
                    .all(|y| self.px[y * w + x.start..y * w + x.end].iter().all(|&p| p == first));
                *v = same.then_some(first);
            }
        });
        let around = reach.div_ceil(CALM).min(tw.max(th));
        (0..tw * th)
            .map(|i| {
                let (tx, ty) = (i % tw, i / tw);
                let Some(colour) = one[i] else { return false };
                (ty.saturating_sub(around)..(ty + around + 1).min(th)).all(|y| {
                    (tx.saturating_sub(around)..(tx + around + 1).min(tw))
                        .all(|x| one[y * tw + x] == Some(colour))
                })
            })
            .collect()
    }
}

// ---- Compositing -------------------------------------------------------------------

/// How a colour goes over what is there.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Blend {
    Normal,
    Multiply,
    Screen,
    Overlay,
    Add,
}
pub const BLENDS: &[&str] = &["Normal", "Multiply", "Screen", "Overlay", "Add"];

impl Blend {
    pub fn from_index(i: usize) -> Blend {
        [Blend::Normal, Blend::Multiply, Blend::Screen, Blend::Overlay, Blend::Add][i.min(4)]
    }

    /// `over` on `base`, both premultiplied in 0..255. With `keep_alpha` the
    /// result keeps the shape of `base`.
    #[inline]
    pub fn mix(self, base: Rgba, over: Rgba, keep_alpha: bool) -> Rgba {
        let (ba, oa) = (base[3] / 255.0, over[3] / 255.0);
        let mut out = [0.0; 4];
        for i in 0..3 {
            let (b, o) = (base[i], over[i]);
            // The part where both are present, premultiplied by both alphas.
            let both = match self {
                Blend::Normal => o * ba,
                Blend::Multiply => b * o / 255.0,
                Blend::Screen => b * oa + o * ba - b * o / 255.0,
                Blend::Add => (b * oa + o * ba).min(255.0 * ba * oa),
                Blend::Overlay => {
                    if 2.0 * b <= base[3] {
                        2.0 * b * o / 255.0
                    } else {
                        base[3] * oa - 2.0 * (base[3] - b) * (over[3] - o) / 255.0
                    }
                }
            };
            let outside = if keep_alpha { 0.0 } else { o * (1.0 - ba) };
            out[i] = both + b * (1.0 - oa) + outside;
        }
        out[3] = if keep_alpha { base[3] } else { base[3] + over[3] * (1.0 - ba) };
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn spot(w: usize, h: usize) -> Plane {
        let mut p = Plane::new(w, h);
        p.data[h / 2 * w + w / 2] = 1000.0;
        p
    }

    #[test]
    fn packing_keeps_every_valid_pixel() {
        for c in [0u32, 0xffff_ffff, 0x8040_2010, 0xff00_0000, 0x0101_0001] {
            assert_eq!(pack(unpack(c)), c);
            assert_eq!(premultiply(straight(c)), c);
        }
        assert_eq!(pack([900.0, -4.0, f32::NAN, 128.0]), 0x8080_0000);
    }

    #[test]
    fn blur_keeps_the_sum_and_has_the_asked_width() {
        for sigma in [0.3f32, 0.7, 1.5, 6.0, 11.3] {
            let mut p = spot(161, 141);
            p.blur(sigma, Edge::Transparent);
            let sum: f32 = p.data.iter().sum();
            assert!((sum - 1000.0).abs() < 1.0, "{sigma}: {sum}");
            let var: f32 = (0..p.data.len())
                .map(|i| ((i % 161) as f32 - 80.0).powi(2) * p.data[i])
                .sum::<f32>()
                / sum;
            assert!((var.sqrt() - sigma).abs() < 0.02 * sigma.max(0.5), "{sigma}: {}", var.sqrt());
        }
    }

    #[test]
    fn blur_of_one_colour_changes_nothing_at_a_repeating_edge() {
        let mut f = Field::from_fn(90, 70, |_, _| [200.0, 100.0, 50.0, 255.0]);
        f.blur(9.0, Edge::Clamp);
        assert!(f.data.iter().all(|&c| pack(c) == 0xffc8_6432));
    }

    #[test]
    fn a_move_by_whole_pixels_is_exact() {
        let mut px: Vec<u32> = (0..64 * 40).map(|i| 0xff00_0000 | (i * 97 % 0xff_ffff)).collect();
        let before = px.clone();
        Picture { px: &mut px, w: 64, h: 40 }.warp(Edge::Transparent, |x, y| (x + 3.0, y - 2.0));
        assert_eq!(px[2 * 64], before[3]);
        assert_eq!(px[10 * 64 + 7], before[8 * 64 + 10]);
        assert_eq!(px[0], 0);
        assert_eq!(px[10 * 64 + 63], 0);
    }

    #[test]
    fn stage_and_pixels_convert_both_ways() {
        let a = 0.3f64;
        let v = View {
            ppu: 2.0,
            to_pixel: [2.0 * a.cos(), 2.0 * a.sin(), -2.0 * a.sin(), 2.0 * a.cos(), 50.0, 20.0],
            ..View::centred(10, 10)
        };
        let (x, y) = v.pixel(12.0, -7.0);
        let (sx, sy) = v.to_stage().map(x, y);
        assert!((sx - 12.0).abs() < 1e-3 && (sy + 7.0).abs() < 1e-3);
        assert!((v.angle(90.0) - (std::f64::consts::FRAC_PI_2 + a) as f32).abs() < 1e-5);
    }

    #[test]
    fn blends_keep_the_shape_when_asked() {
        let base = unpack(0x8040_2010);
        let over = unpack(0xc060_9020);
        for i in 0..5 {
            let b = Blend::from_index(i);
            let kept = b.mix(base, over, true);
            assert_eq!(kept[3], base[3]);
            for c in [kept, b.mix(base, over, false)] {
                assert!((0..3).all(|k| c[k] >= -0.01 && c[k] <= c[3] + 0.01), "{b:?} {c:?}");
            }
        }
        let opaque = Blend::Multiply.mix(unpack(0xff80_8080), unpack(0xff80_8080), false);
        assert_eq!(pack(opaque), 0xff40_4040);
    }
}
