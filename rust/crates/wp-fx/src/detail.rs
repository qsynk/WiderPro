//! Sharpening, noise and film.

use rayon::prelude::*;

use crate::catalog::{Fx, Group, Reach, SEED, Values, choice, col, flag, never, num, on_the_spot};
use crate::noise::{hash, hash2, hash3, unit};
use crate::picture::{
    BLENDS, Blend, Edge, Field, Picture, Rgba, View, luma, mix, pack, rows, smoothstep, straight,
    unpack,
};

pub const EFFECTS: &[Fx] = &[
    Fx {
        kind: 31,
        id: "sharpen",
        name: "Sharpen",
        group: Group::Detail,
        tip: "Makes edges crisper.",
        words: "crisp sharpness",
        params: &[num("amount", "Amount (%)", 0., 500., 0, 100.)],
        reach: sharpen_reach,
        moves: never,
        apply: Some(sharpen),
    },
    Fx {
        kind: 32,
        id: "unsharpMask",
        name: "Unsharp Mask",
        group: Group::Detail,
        tip: "Sharpens details of a chosen size.",
        words: "sharpness crisp local contrast clarity",
        params: &[
            num("amount", "Amount (%)", 0., 500., 0, 100.),
            num("radius", "Radius", 0.1, 100., 1, 2.),
            num("threshold", "Threshold", 0., 255., 0, 0.),
        ],
        reach: unsharp_reach,
        moves: never,
        apply: Some(unsharp_mask),
    },
    Fx {
        kind: 33,
        id: "reduceNoise",
        name: "Reduce Noise",
        group: Group::Detail,
        tip: "Removes grain and compression marks from scans and photos.",
        words: "denoise clean scan jpeg",
        params: &[
            num("strength", "Strength", 0., 1., 2, 0.5),
            num("detail", "Keep detail", 0., 1., 2, 0.5),
        ],
        reach: denoise_reach,
        moves: never,
        apply: Some(reduce_noise),
    },
    Fx {
        kind: 34,
        id: "removeDust",
        name: "Remove Dust",
        group: Group::Detail,
        tip: "Removes loose specks and fills small holes.",
        words: "scan speckle clean dirt",
        params: &[
            num("size", "Largest speck", 1., 60., 0, 6.),
            choice("what", "Remove", &["Specks", "Holes", "Both"], 2),
            num("threshold", "Contrast", 1., 255., 0, 48.),
        ],
        reach: dust_reach,
        moves: never,
        apply: Some(remove_dust),
    },
    Fx {
        kind: 35,
        id: "addNoise",
        name: "Add Noise",
        group: Group::Detail,
        tip: "Even or bell-shaped noise.",
        words: "grain random",
        params: &[
            num("amount", "Amount", 0., 1., 2, 0.12),
            num("size", "Size", 0.5, 40., 1, 1.),
            choice("spread", "Distribution", &["Even", "Bell curve"], 1),
            flag("monochrome", "Monochrome", true),
            flag("animated", "Animated", true),
            SEED,
        ],
        reach: on_the_spot,
        moves: noise_moves,
        apply: Some(add_noise),
    },
    Fx {
        kind: 36,
        id: "clouds",
        name: "Clouds (Perlin Noise)",
        group: Group::Film,
        tip: "Drifting clouds, fog and marbling.",
        words: "perlin fog smoke fractal mist",
        params: &[
            num("amount", "Amount", 0., 1., 2, 0.8),
            num("scale", "Scale", 4., 2000., 0, 160.),
            num("detail", "Detail", 1., 8., 0, 5.),
            num("roughness", "Roughness", 0., 1., 2, 0.5),
            num("contrast", "Contrast", 0., 1., 2, 0.4),
            num("stretch", "Stretch", 0.1, 10., 1, 1.),
            col("color1", "Colour 1", 0x00ff_ffff),
            col("color2", "Colour 2", 0xffff_ffff),
            choice("blend", "Blend", BLENDS, 0),
            num("driftX", "Drift X per second", -2000., 2000., 0, 0.),
            num("driftY", "Drift Y per second", -2000., 2000., 0, 0.),
            num("speed", "Change speed", 0., 10., 2, 0.),
            SEED,
        ],
        reach: clouds_reach,
        moves: clouds_moves,
        apply: Some(clouds),
    },
    Fx {
        kind: 37,
        id: "retroFilm",
        name: "Retro Film",
        group: Group::Film,
        tip: "The look of old film stock.",
        words: "vintage camera scratches dust sepia",
        params: &[
            choice("style", "Style", &["Vintage", "Modern", "Warm", "Black and white"], 0),
            num("amount", "Colour", 0., 1., 2, 0.7),
            num("fade", "Faded blacks", 0., 1., 2, 0.25),
            num("grain", "Grain", 0., 1., 2, 0.15),
            num("scratches", "Scratches", 0., 1., 2, 0.15),
            num("dust", "Dust", 0., 1., 2, 0.15),
            num("flicker", "Flicker", 0., 1., 2, 0.1),
            num("vignette", "Dark corners", 0., 1., 2, 0.3),
            flag("animated", "Animated", true),
            SEED,
        ],
        reach: film_reach,
        moves: film_moves,
        apply: Some(retro_film),
    },
];

// ---- Sharpening --------------------------------------------------------------

/// The blur behind "Sharpen": about one stage pixel.
const SHARPEN_SIGMA: f64 = 0.8;

fn blur_reach(sigma: f32) -> Reach {
    Reach::Pixels(4.0 * sigma.min(2000.0) + 6.0)
}
fn sharpen_reach(_: &Values, view: &View) -> Reach {
    blur_reach(view.px(SHARPEN_SIGMA))
}
fn unsharp_reach(v: &Values, view: &View) -> Reach {
    blur_reach(view.px(v.num("radius")))
}

fn sharpen(pic: &mut Picture, v: &Values, view: &View) {
    enhance(pic, view, view.px(SHARPEN_SIGMA), v.f("amount") / 100.0, 0.0);
}

fn unsharp_mask(pic: &mut Picture, v: &Values, view: &View) {
    let amount = v.f("amount") / 100.0;
    enhance(pic, view, view.px(v.num("radius")), amount, v.f("threshold"));
}

/// The Gaussian mean of the premultiplied colour around each pixel.
///
/// Small radii are convolved directly, a few rows at a time. Large ones are
/// blurred on a reduced copy, which looks the same and costs far less.
enum Mean {
    Near(Vec<f32>),
    Far { small: Field<Rgba>, step: f32, origin: (f32, f32) },
}

impl Mean {
    const DIRECT: f32 = 1.7;

    fn new(pic: &Picture, sigma: f32, view: &View) -> Mean {
        let sigma = sigma.min(2000.0);
        if sigma <= Self::DIRECT {
            let r = (2.8 * sigma).ceil().max(1.0) as i32;
            let mut k: Vec<f32> =
                (-r..=r).map(|i| (-0.5 * (i as f32 / sigma).powi(2)).exp()).collect();
            let total: f32 = k.iter().sum();
            k.iter_mut().for_each(|v| *v /= total);
            return Mean::Near(k);
        }
        let step = (sigma / 1.6).floor().max(2.0) as usize;
        // The blocks lie fixed to the stage, so a cut-out of the picture is
        // reduced the same way as the whole.
        let (ox, oy) = view.pixel(0.0, 0.0);
        let shift = |o: f32| (o.round() as i64).rem_euclid(step as i64) as usize;
        let (sx, sy) = (shift(ox), shift(oy));
        // Room for a partial block on both sides.
        let (lead_x, lead_y) = ((step - sx) % step, (step - sy) % step);
        let (w, h) = (pic.w, pic.h);
        let (sw, sh) = ((w + lead_x).div_ceil(step), (h + lead_y).div_ceil(step));
        let px = &*pic.px;
        let share = 1.0 / (step * step) as f32;
        let mut small = Field::from_fn(sw, sh, |i, j| {
            let range = |i: usize, lead: usize, n: usize| {
                (i * step).saturating_sub(lead)..((i + 1) * step).saturating_sub(lead).min(n)
            };
            let mut sum = [0u64; 4];
            for y in range(j, lead_y, h) {
                for &p in &px[y * w..][range(i, lead_x, w)] {
                    for (k, s) in sum.iter_mut().enumerate() {
                        *s += u64::from((p >> [16, 8, 0, 24][k]) & 255);
                    }
                }
            }
            sum.map(|v| v as f32 * share)
        });
        // Reducing and enlarging blur a little too: take that off.
        let small_sigma = (sigma / step as f32).powi(2) - 0.25;
        small.blur(small_sigma.max(0.0).sqrt(), Edge::Transparent);
        Mean::Far { small, step: step as f32, origin: (lead_x as f32, lead_y as f32) }
    }

    /// Fills `out` with the mean for row `y`. `near` holds the unpacked rows
    /// from `top` on that the direct convolution needs, each unpacked once.
    fn row(&self, (near, top): (&[Rgba], usize), y: usize, out: &mut [Rgba], tmp: &mut [Rgba]) {
        match self {
            Mean::Near(k) => {
                let (r, w) = (k.len() / 2, out.len());
                tmp.fill([0.0; 4]);
                for (i, &weight) in k.iter().enumerate() {
                    let Some(yy) = (y + i).checked_sub(r + top) else { continue };
                    let Some(line) = near.get(yy * w..(yy + 1) * w) else { continue };
                    for (t, c) in tmp[r..r + w].iter_mut().zip(line) {
                        for n in 0..4 {
                            t[n] += c[n] * weight;
                        }
                    }
                }
                out.fill([0.0; 4]);
                for (i, &weight) in k.iter().enumerate() {
                    for (o, t) in out.iter_mut().zip(&tmp[i..]) {
                        for n in 0..4 {
                            o[n] += t[n] * weight;
                        }
                    }
                }
            }
            Mean::Far { small, step, origin } => {
                let sy = (y as f32 + 0.5 + origin.1) / step;
                for (x, o) in out.iter_mut().enumerate() {
                    let sx = (x as f32 + 0.5 + origin.0) / step;
                    *o = small.sample(sx, sy, Edge::Transparent);
                }
            }
        }
    }

    fn margin(&self) -> usize {
        match self {
            Mean::Near(k) => k.len() / 2,
            Mean::Far { .. } => 0,
        }
    }
}

/// Pushes each colour away from the mean of the art around it. The mean counts
/// covered pixels only, so the rim of a layer gets no bright or dark fringe,
/// and the shape (alpha) stays as it is.
fn enhance(pic: &mut Picture, view: &View, sigma: f32, amount: f32, threshold: f32) {
    if amount <= 0.0 || sigma <= 0.01 {
        return;
    }
    let mean = Mean::new(pic, sigma, view);
    let w = pic.w;
    let src = pic.px.to_vec();
    // Bands of rows share their scratch buffers.
    const BAND: usize = 24;
    pic.px.par_chunks_mut(w * BAND).enumerate().for_each(|(band, chunk)| {
        let mut around = vec![[0.0f32; 4]; w];
        let margin = mean.margin();
        let mut tmp = vec![[0.0f32; 4]; w + 2 * margin];
        let top = (band * BAND).saturating_sub(margin);
        let near: Vec<Rgba> = if margin == 0 {
            Vec::new()
        } else {
            let end = (band * BAND + chunk.len() / w + margin).min(src.len() / w);
            src[top * w..end * w].iter().map(|&p| unpack(p)).collect()
        };
        for (i, row) in chunk.chunks_exact_mut(w).enumerate() {
            if row.iter().all(|&p| p >> 24 == 0) {
                continue;
            }
            mean.row((&near, top), band * BAND + i, &mut around, &mut tmp);
            for (p, m) in row.iter_mut().zip(&around) {
                let c = unpack(*p);
                if c[3] <= 0.0 || m[3] <= 0.01 {
                    continue;
                }
                let (to_straight, mean_straight) = (255.0 / c[3], 255.0 / m[3]);
                let now = [c[0] * to_straight, c[1] * to_straight, c[2] * to_straight];
                let d = [0, 1, 2].map(|i| now[i] - m[i] * mean_straight);
                // A soft threshold: a hard one leaves speckled borders.
                let gain = if threshold > 0.0 {
                    let size = d[0].abs().max(d[1].abs()).max(d[2].abs());
                    amount * smoothstep(0.75 * threshold, 1.25 * threshold, size)
                } else {
                    amount
                };
                let [r, g, b] =
                    [0, 1, 2].map(|i| (now[i] + gain * d[i]).clamp(0.0, 255.0) / to_straight);
                *p = pack([r, g, b, c[3]]);
            }
        }
    });
}

// ---- Noise reduction ------------------------------------------------------------

fn denoise_step(view: &View) -> i32 {
    view.px(1.0).round().clamp(1.0, 16.0) as i32
}
fn denoise_reach(_: &Values, view: &View) -> Reach {
    Reach::Pixels(3.0 * denoise_step(view) as f32 + 2.0)
}

#[inline]
fn median5(mut v: [f32; 5]) -> f32 {
    let mut order = |a: usize, b: usize| {
        let (lo, hi) = (v[a].min(v[b]), v[a].max(v[b]));
        v[a] = lo;
        v[b] = hi;
    };
    order(0, 1);
    order(3, 4);
    order(0, 3);
    order(1, 4);
    order(1, 2);
    order(2, 3);
    order(1, 2);
    v[2]
}

/// One pass of an edge-keeping average: nine samples `step` apart, each counted
/// only as far as its colour is near the reference. Two passes with growing
/// steps cover a wide area for the price of eighteen samples.
///
/// With `robust` the reference is the median of the pixel and its neighbours,
/// so a single bright grain does not protect itself.
fn smooth_pass(src: &Field<Rgba>, step: i32, h: f32, robust: bool) -> Field<Rgba> {
    let inv = 1.0 / (h * h);
    let (w, high) = (src.w, src.h);
    let mut out = Field::new(w, high);
    rows(&mut out.data, w, |y, line| {
        let row = |d: i32| src.row((y as i32 + d).clamp(0, high as i32 - 1) as usize);
        let at = |x: usize, d: i32| (x as i32 + d).clamp(0, w as i32 - 1) as usize;
        let around = [row(-step), row(0), row(step)];
        let (above, here, below) = (row(-1), row(0), row(1));
        for (x, o) in line.iter_mut().enumerate() {
            let c = here[x];
            *o = c;
            if c[3] <= 0.0 {
                continue;
            }
            let columns = [at(x, -step), x, at(x, step)];
            // Flat colour and soft gradients, most of a drawing, have nothing
            // to clean. (The median of a wider pass looks one pixel away.)
            let same = |n: Rgba| (0..3).all(|k| (n[k] - c[k]).abs() <= 1.5);
            if around.iter().all(|r| columns.iter().all(|&i| same(r[i]))) && (!robust || step == 1)
            {
                continue;
            }
            let mut r = c;
            if robust {
                let near = [here[at(x, -1)], here[at(x, 1)], above[x], below[x]]
                    .map(|n| if n[3] > 0.0 { n } else { c });
                for (i, v) in r.iter_mut().take(3).enumerate() {
                    let m = median5([c[i], near[0][i], near[1][i], near[2][i], near[3][i]]);
                    // Far from the median is a thin line or a corner, not grain.
                    if (m - c[i]).abs() < 0.8 * h {
                        *v = m;
                    }
                }
            }
            let first = 0.05;
            let mut sum = [r[0] * first, r[1] * first, r[2] * first];
            let mut total = first;
            for (line, wy) in around.iter().zip([1.0f32, 2.0, 1.0]) {
                for (&i, wx) in columns.iter().zip([1.0f32, 2.0, 1.0]) {
                    let n = line[i];
                    let d = [n[0] - r[0], n[1] - r[1], n[2] - r[2]];
                    let far = (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * (1.0 / 3.0) * inv;
                    let near = (1.0 - far).max(0.0);
                    let weight = wx * wy * near * near * n[3];
                    for k in 0..3 {
                        sum[k] += n[k] * weight;
                    }
                    total += weight;
                }
            }
            let k = 1.0 / total;
            *o = [sum[0] * k, sum[1] * k, sum[2] * k, c[3]];
        }
    });
    out
}

fn reduce_noise(pic: &mut Picture, v: &Values, view: &View) {
    let strength = v.f("strength");
    if strength <= 0.0 {
        return;
    }
    // The colour difference that still counts as noise.
    let h = strength * (50.0 + 90.0 * (1.0 - v.f("detail")));
    let step = denoise_step(view);
    // Bands of rows with their surroundings: small enough to stay in cache.
    const BAND: usize = 32;
    let (w, high) = (pic.w, pic.h);
    let margin = 3 * step as usize + 1;
    let src = pic.px.to_vec();
    pic.px.par_chunks_mut(w * BAND).enumerate().for_each(|(band, out)| {
        let top = (band * BAND).saturating_sub(margin);
        let bottom = ((band + 1) * BAND + margin).min(high);
        // Straight colour in 0..255 and coverage in 0..1.
        let part = Field::from_fn(w, bottom - top, |x, y| {
            let [r, g, b, a] = straight(src[(top + y) * w + x]);
            [r * 255.0, g * 255.0, b * 255.0, a]
        });
        let first = smooth_pass(&part, step, h, true);
        let second = smooth_pass(&first, 2 * step, 0.6 * h, false);
        let skip = (band * BAND - top) * w;
        for (p, c) in out.iter_mut().zip(&second.data[skip..]) {
            let a = (*p >> 24) as f32;
            let k = a / 255.0;
            *p = pack([c[0] * k, c[1] * k, c[2] * k, a]);
        }
    });
}

// ---- Dust ------------------------------------------------------------------------

fn dust_size(v: &Values, view: &View) -> usize {
    view.px(v.num("size")).round().clamp(0.0, 4096.0) as usize
}
fn dust_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(2.0 * dust_size(v, view) as f32 + 8.0)
}

/// The smallest (or largest) value within `r` of each place in a row. Short
/// windows compare shifted copies, many pixels at once; long ones use running
/// extremes in blocks, whose cost does not depend on `r`.
fn row_extreme(src: &[u8], dst: &mut [u8], r: usize, pick: impl Fn(u8, u8) -> u8 + Copy) {
    let n = src.len();
    let r = r.min(n);
    if r <= 24 {
        dst.copy_from_slice(src);
        for d in 1..=r.min(n - 1) {
            for (o, &v) in dst[d..].iter_mut().zip(src) {
                *o = pick(*o, v);
            }
            for (o, &v) in dst.iter_mut().zip(&src[d..]) {
                *o = pick(*o, v);
            }
        }
        return;
    }
    let size = 2 * r + 1;
    let mut ahead = src.to_vec();
    let mut behind = src.to_vec();
    for i in 1..n {
        if i % size != 0 {
            ahead[i] = pick(ahead[i - 1], src[i]);
        }
    }
    for i in (0..n.saturating_sub(1)).rev() {
        if (i + 1) % size != 0 {
            behind[i] = pick(behind[i + 1], src[i]);
        }
    }
    for (i, d) in dst.iter_mut().enumerate() {
        let (lo, hi) = (i.saturating_sub(r), (i + r).min(n - 1));
        *d = if lo / size != hi / size {
            pick(behind[lo], ahead[hi])
        } else if lo % size == 0 {
            ahead[hi]
        } else {
            behind[lo]
        };
    }
}

/// The same down the columns, a whole row at a time.
fn column_extreme(
    src: &[u8],
    w: usize,
    r: usize,
    pick: impl Fn(u8, u8) -> u8 + Copy + Sync,
) -> Vec<u8> {
    let h = src.len() / w;
    let r = r.min(h);
    let size = 2 * r + 1;
    let join = |into: &mut [u8], from: &[u8]| {
        for (o, &v) in into.iter_mut().zip(from) {
            *o = pick(*o, v);
        }
    };
    let mut ahead = src.to_vec();
    let mut behind = src.to_vec();
    ahead.par_chunks_mut(size * w).for_each(|block| {
        for y in 1..block.len() / w {
            let (done, rest) = block.split_at_mut(y * w);
            join(&mut rest[..w], &done[(y - 1) * w..]);
        }
    });
    behind.par_chunks_mut(size * w).for_each(|block| {
        for y in (0..(block.len() / w).saturating_sub(1)).rev() {
            let (rest, done) = block.split_at_mut((y + 1) * w);
            join(&mut rest[y * w..], &done[..w]);
        }
    });
    let mut out = vec![0u8; src.len()];
    rows(&mut out, w, |y, row| {
        let (lo, hi) = (y.saturating_sub(r), (y + r).min(h - 1));
        let (from_lo, to_hi) = (&behind[lo * w..(lo + 1) * w], &ahead[hi * w..(hi + 1) * w]);
        if lo / size != hi / size {
            row.copy_from_slice(from_lo);
            join(row, to_hi);
        } else if lo % size == 0 {
            row.copy_from_slice(to_hi);
        } else {
            row.copy_from_slice(from_lo);
        }
    });
    out
}

/// The same over a square.
fn square_extreme(
    src: &[u8],
    w: usize,
    r: usize,
    pick: impl Fn(u8, u8) -> u8 + Copy + Sync,
) -> Vec<u8> {
    let mut a = vec![0u8; src.len()];
    rows(&mut a, w, |y, row| row_extreme(&src[y * w..(y + 1) * w], row, r, pick));
    column_extreme(&a, w, r, pick)
}

fn neighbours(i: usize, w: usize, h: usize) -> impl Iterator<Item = usize> {
    let (x, y) = ((i % w) as isize, (i / w) as isize);
    [(-1, -1), (0, -1), (1, -1), (-1, 0), (1, 0), (-1, 1), (0, 1), (1, 1)].into_iter().filter_map(
        move |(dx, dy)| {
            let (x, y) = (x + dx, y + dy);
            (x >= 0 && y >= 0 && x < w as isize && y < h as isize)
                .then(|| y as usize * w + x as usize)
        },
    )
}

/// Marks the islands of high values that fit into `size` pixels and stand out
/// by `contrast`. A morphological opening finds where to look; a flood fill
/// then makes sure the island is really loose, so corners and ends of larger
/// shapes are left alone.
fn mark_islands(
    value: &[u8],
    (w, h): (usize, usize),
    size: usize,
    contrast: u8,
    grow: usize,
    mask: &mut [bool],
) {
    let (lo, hi) = value.iter().fold((255, 0), |(lo, hi), &v| (v.min(lo), v.max(hi)));
    if hi.saturating_sub(lo) < contrast {
        return;
    }
    let r = size / 2 + 1;
    let low = square_extreme(value, w, r, |a, b| a.min(b));
    let opened = square_extreme(&low, w, r, |a, b| a.max(b));
    // On a grainy scan the grain itself stands above the background. Islands
    // are cut off above it, or one speck would run into the next.
    let mut counts = [0usize; 256];
    for (&v, &o) in value.iter().zip(&opened) {
        counts[usize::from(v.saturating_sub(o))] += 1;
    }
    let mut below = 0;
    let typical = counts.iter().position(|&n| {
        below += n;
        4 * below >= 3 * value.len()
    });
    let noise = (typical.unwrap_or(0) * 3 / 2).min(128) as u8;
    let floor = (contrast - contrast / 4).max(noise);
    let contrast = contrast.max(floor.saturating_add(contrast / 4));
    // 0 not seen, 1 part of an island, 2 part of something large.
    let mut state = vec![0u8; value.len()];
    let mut island: Vec<usize> = Vec::new();
    for seed in 0..value.len() {
        if state[seed] != 0 || value[seed].saturating_sub(opened[seed]) < contrast {
            continue;
        }
        let level = opened[seed].saturating_add(floor);
        island.clear();
        island.push(seed);
        state[seed] = 1;
        let (mut x0, mut x1, mut y0, mut y1) = (seed % w, seed % w, seed / w, seed / w);
        let mut next = 0;
        let mut large = false;
        while next < island.len() && !large {
            let i = island[next];
            next += 1;
            for n in neighbours(i, w, h) {
                if value[n] <= level {
                    continue;
                }
                if state[n] == 2 {
                    large = true;
                } else if state[n] == 0 {
                    state[n] = 1;
                    island.push(n);
                    (x0, x1) = (x0.min(n % w), x1.max(n % w));
                    (y0, y1) = (y0.min(n / w), y1.max(n / w));
                    large |= x1 - x0 >= size || y1 - y0 >= size;
                }
            }
        }
        if large {
            for &i in &island {
                state[i] = 2;
            }
            continue;
        }
        // Take the faint antialiased rim along, or a ghost of the speck stays.
        let rim = opened[seed].saturating_add(noise.max(3));
        let mut from = 0;
        for _ in 0..grow {
            let to = island.len();
            for k in from..to {
                for n in neighbours(island[k], w, h) {
                    if state[n] == 0 && value[n] > rim {
                        state[n] = 1;
                        island.push(n);
                    }
                }
            }
            from = to;
        }
        for &i in &island {
            mask[i] = true;
        }
    }
}

/// Fills the marked pixels from their rim inwards, each with the mean of the
/// neighbours that are already known.
fn fill_from_rim(px: &mut [u32], w: usize, h: usize, mask: &mut [bool]) {
    let mut ring: Vec<usize> =
        (0..px.len()).filter(|&i| mask[i] && neighbours(i, w, h).any(|n| !mask[n])).collect();
    let mut queued = vec![false; px.len()];
    for &i in &ring {
        queued[i] = true;
    }
    let mut colours = Vec::new();
    while !ring.is_empty() {
        colours.clear();
        colours.extend(ring.iter().map(|&i| {
            let (mut sum, mut total) = ([0.0f32; 4], 0.0);
            for n in neighbours(i, w, h).filter(|&n| !mask[n]) {
                // Straight neighbours count double: smoother fills.
                let k = if n.abs_diff(i) == 1 || n.abs_diff(i) == w { 2.0 } else { 1.0 };
                for (s, v) in sum.iter_mut().zip(unpack(px[n])) {
                    *s += v * k;
                }
                total += k;
            }
            pack(sum.map(|s| s / f32::max(total, 1.0)))
        }));
        for (&i, &c) in ring.iter().zip(&colours) {
            px[i] = c;
            mask[i] = false;
        }
        let mut next = Vec::new();
        for &i in &ring {
            for n in neighbours(i, w, h) {
                if mask[n] && !queued[n] {
                    queued[n] = true;
                    next.push(n);
                }
            }
        }
        ring = next;
    }
}

fn remove_dust(pic: &mut Picture, v: &Values, view: &View) {
    let size = dust_size(v, view);
    if size == 0 {
        return;
    }
    let (w, h) = (pic.w, pic.h);
    let what = v.choice("what");
    let contrast = v.f("threshold").round().clamp(1.0, 255.0) as u8;
    let grow = view.px(1.0).round().clamp(1.0, 8.0) as usize;
    // Two readings of the art: how dark it is on white paper (scans) and how
    // solid it is (layers).
    let mut dark = vec![0u8; w * h];
    let mut solid = vec![0u8; w * h];
    for ((d, s), &p) in dark.iter_mut().zip(&mut solid).zip(pic.px.iter()) {
        let [r, g, b, a] = unpack(p);
        *d = (a - luma(r, g, b) + 0.5).clamp(0.0, 255.0) as u8;
        *s = a as u8;
    }
    let mut mask = vec![false; w * h];
    for plane in [&mut dark, &mut solid] {
        if what != 1 {
            mark_islands(plane, (w, h), size, contrast, grow, &mut mask);
        }
        if what != 0 {
            plane.iter_mut().for_each(|v| *v = 255 - *v);
            mark_islands(plane, (w, h), size, contrast, grow, &mut mask);
        }
    }
    fill_from_rim(pic.px, w, h, &mut mask);
}

// ---- Grain -------------------------------------------------------------------------

/// Random values with a chosen spread, looked up by the top bits of a hash.
struct Spread([f32; 1024]);

impl Spread {
    /// Both kinds have the same deviation, so switching keeps the strength.
    fn new(bell: bool) -> Spread {
        let mut t = [0.0; 1024];
        for (i, v) in t.iter_mut().enumerate() {
            let u = (i as f32 + 0.5) / 1024.0;
            *v = if bell {
                // The inverse of the normal distribution, by the handbook's
                // rational fit.
                let q = u.min(1.0 - u);
                let s = (-2.0 * q.ln()).sqrt();
                let z = s
                    - (2.515_517 + 0.802_853 * s + 0.010_328 * s * s)
                        / (1.0 + 1.432_788 * s + 0.189_269 * s * s + 0.001_308 * s * s * s);
                (if u < 0.5 { -z } else { z }) / 3f32.sqrt()
            } else {
                2.0 * u - 1.0
            };
        }
        Spread(t)
    }

    #[inline]
    fn at(&self, h: u32) -> f32 {
        self.0[(h >> 22) as usize]
    }
}

/// Grain fixed to the stage: one random value for each cell of `size` stage
/// units, smoothly joined.
struct Grain {
    spread: Spread,
    size: f32,
    /// Less than 1 when cells are smaller than a pixel and average out.
    strength: f32,
    /// Mixes the frame and the seed, so a cell costs one hash.
    key: u32,
}

impl Grain {
    fn new(bell: bool, size: f32, view: &View, frame: i32, seed: u32) -> Grain {
        let size = size.max(0.01);
        let strength = view.px(f64::from(size)).min(1.0);
        let key = hash2(frame, 0x6772, seed);
        Grain { spread: Spread::new(bell), size, strength, key }
    }

    /// Up to three independent values at a stage point.
    #[inline]
    fn at<const N: usize>(&self, x: f32, y: f32) -> [f32; N] {
        let (u, v) = (x / self.size - 0.5, y / self.size - 0.5);
        let (fu, fv) = (u.floor(), v.floor());
        let (i, j) = (fu as i32, fv as i32);
        let (tx, ty) = (u - fu, v - fv);
        let weights = [(1.0 - tx) * (1.0 - ty), tx * (1.0 - ty), (1.0 - tx) * ty, tx * ty];
        let mut out = [0.0; N];
        let mut square = 0.0;
        for (k, w) in weights.into_iter().enumerate() {
            square += w * w;
            if w < 1e-4 {
                continue;
            }
            let (ci, cj) = (i.wrapping_add(k as i32 & 1), j.wrapping_add(k as i32 >> 1));
            let h = hash(
                (ci as u32).wrapping_mul(0x9e37_79b1)
                    ^ (cj as u32).wrapping_mul(0x85eb_ca77)
                    ^ self.key,
            );
            for (c, o) in out.iter_mut().enumerate() {
                let h = if c == 0 { h } else { hash(h ^ (c as u32 * 0x9e37_79b9)) };
                *o += w * self.spread.at(h);
            }
        }
        // Mixing values narrows their spread; this gives it back, so the grain
        // is as strong between cell centres as on them.
        let k = self.strength / f32::max(square, 0.25).sqrt();
        out.map(|v| v * k)
    }
}

fn frame_number(view: &View, animated: bool) -> i32 {
    if animated { view.frame.floor() as i32 } else { 0 }
}

fn noise_moves(v: &Values) -> bool {
    v.flag("animated") && v.num("amount") > 0.0
}

fn add_noise(pic: &mut Picture, v: &Values, view: &View) {
    let amount = v.f("amount") * 255.0;
    if amount <= 0.0 {
        return;
    }
    let frame = frame_number(view, v.flag("animated"));
    let grain = Grain::new(v.choice("spread") == 1, v.f("size"), view, frame, v.seed());
    let mono = v.flag("monochrome");
    let stage = view.to_stage();
    rows(pic.px, pic.w, |y, row| {
        for (x, p) in row.iter_mut().enumerate() {
            let c = unpack(*p);
            if c[3] <= 0.0 {
                continue;
            }
            let (sx, sy) = stage.map(x as f32 + 0.5, y as f32 + 0.5);
            let n = if mono {
                let [n] = grain.at::<1>(sx, sy);
                [n; 3]
            } else {
                grain.at::<3>(sx, sy)
            };
            let k = c[3] / 255.0;
            let [r, g, b] = [0, 1, 2].map(|i| c[i] + n[i] * amount * k);
            *p = pack([r, g, b, c[3]]);
        }
    });
}

// ---- Clouds ------------------------------------------------------------------------

fn clouds_reach(_: &Values, view: &View) -> Reach {
    if view.keep_alpha { Reach::Pixels(0.0) } else { Reach::Everywhere }
}
fn clouds_moves(v: &Values) -> bool {
    v.num("amount") > 0.0
        && (v.num("driftX") != 0.0 || v.num("driftY") != 0.0 || v.num("speed") != 0.0)
}

/// Gradient noise at a fixed time. The same as [`crate::noise::perlin`] in
/// kind, but it keeps the four corners of the cell it is in, so a row of pixels
/// costs a fraction: large clouds cross a lattice line only now and then.
#[derive(Clone, Copy)]
struct Lattice {
    cell: (i32, i32),
    /// For each corner: slope in x, slope in y, value at the corner.
    corners: [[f32; 3]; 4],
}

impl Lattice {
    const NONE: Lattice = Lattice { cell: (i32::MIN, i32::MIN), corners: [[0.0; 3]; 4] };

    #[inline]
    fn at(&mut self, x: f32, y: f32, z: f32, seed: u32) -> f32 {
        let (x, y) = (x.clamp(-1e6, 1e6), y.clamp(-1e6, 1e6));
        let (fx, fy) = (x.floor(), y.floor());
        let cell = (fx as i32, fy as i32);
        if cell != self.cell {
            self.load(cell, z, seed);
        }
        let (dx, dy) = (x - fx, y - fy);
        let fade = |t: f32| t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
        let (u, v) = (fade(dx), fade(dy));
        let c = &self.corners;
        let value = |k: usize, dx: f32, dy: f32| c[k][0] * dx + c[k][1] * dy + c[k][2];
        let top = mix(value(0, dx, dy), value(1, dx - 1.0, dy), u);
        let below = mix(value(2, dx, dy - 1.0), value(3, dx - 1.0, dy - 1.0), u);
        mix(top, below, v)
    }

    /// Adds `weight` times the noise along a level line: `x0 + i * dx`, `y`.
    /// Pixels in one cell share all but their place in x, so they are worked
    /// out many at once.
    fn add_line(
        &mut self,
        out: &mut [f32],
        (x0, dx): (f32, f32),
        y: f32,
        z: f32,
        k: f32,
        seed: u32,
    ) {
        let y = y.clamp(-1e6, 1e6);
        let fy = y.floor();
        let ry = y - fy;
        let fade = |t: f32| t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
        let v = fade(ry);
        let n = out.len();
        let mut i = 0;
        while i < n {
            let x = (x0 + i as f32 * dx).clamp(-1e6, 1e6);
            let fx = x.floor();
            let cell = (fx as i32, fy as i32);
            if cell != self.cell {
                self.load(cell, z, seed);
            }
            // The pixels up to the next lattice line.
            let left = if dx > 0.0 { (fx + 1.0 - x) / dx } else { (x - fx) / -dx };
            let end = i + (left.ceil().max(1.0) as usize).min(n - i);
            let c = &self.corners;
            let side = |a: usize, b: usize| {
                let slope = mix(c[a][0], c[b][0], v);
                let base = mix(c[a][1] * ry + c[a][2], c[b][1] * (ry - 1.0) + c[b][2], v);
                (slope, base)
            };
            let ((ls, lb), (rs, rb)) = (side(0, 2), side(1, 3));
            let start = x - fx;
            for (j, o) in out[i..end].iter_mut().enumerate() {
                let t = (start + j as f32 * dx).clamp(0.0, 1.0);
                let l = ls * t + lb;
                let r = rs * (t - 1.0) + rb;
                *o += k * (l + (r - l) * fade(t));
            }
            i = end;
        }
    }

    fn load(&mut self, cell: (i32, i32), z: f32, seed: u32) {
        const SLOPES: [[f32; 3]; 12] = [
            [1., 1., 0.],
            [-1., 1., 0.],
            [1., -1., 0.],
            [-1., -1., 0.],
            [1., 0., 1.],
            [-1., 0., 1.],
            [1., 0., -1.],
            [-1., 0., -1.],
            [0., 1., 1.],
            [0., -1., 1.],
            [0., 1., -1.],
            [0., -1., -1.],
        ];
        let fz = z.floor();
        let (iz, dz) = (fz as i32, z - fz);
        let w = dz * dz * dz * (dz * (dz * 6.0 - 15.0) + 10.0);
        self.cell = cell;
        for (k, corner) in self.corners.iter_mut().enumerate() {
            let (i, j) = (cell.0.wrapping_add(k as i32 & 1), cell.1.wrapping_add(k as i32 >> 1));
            let slope =
                |plane: i32| SLOPES[(hash3(i, j, iz.wrapping_add(plane), seed) % 12) as usize];
            let (a, b) = (slope(0), slope(1));
            *corner =
                [mix(a[0], b[0], w), mix(a[1], b[1], w), mix(a[2] * dz, b[2] * (dz - 1.0), w)];
        }
    }
}

const OCTAVES: usize = 8;

fn clouds(pic: &mut Picture, v: &Values, view: &View) {
    let amount = v.f("amount");
    if amount <= 0.0 {
        return;
    }
    let seconds = view.seconds();
    let scale = v.f("scale").max(1.0);
    let (kx, ky) = (1.0 / (scale * v.f("stretch").max(0.01)), 1.0 / scale);
    let (shift_x, shift_y) = (v.f("driftX") * seconds, v.f("driftY") * seconds);
    let z = 0.37 + v.f("speed") * seconds * 0.5;
    let detail = v.f("detail").round().clamp(1.0, OCTAVES as f32) as usize;
    let rough = v.f("roughness").clamp(0.0, 1.0);
    let seed = v.seed();
    // Sizes finer than two pixels only shimmer.
    let finest = view.px(f64::from(scale));
    let octaves = (1..detail).take_while(|&i| finest / (1 << i) as f32 >= 1.5).count() + 1;
    let mut weights = [0.0f32; OCTAVES];
    let mut total = 0.0;
    for (i, w) in weights.iter_mut().enumerate().take(detail) {
        *w = rough.powi(i as i32);
        total += *w;
    }
    let gain = 0.65 * 14f32.powf(v.f("contrast")) / total;
    // Colours mixed premultiplied: a clear colour has no colour of its own.
    let colour = |key: &str| {
        let [r, g, b, a] = v.color(key);
        [r * a * 255.0, g * a * 255.0, b * a * 255.0, a * 255.0]
    };
    let (low, high) = (colour("color1"), colour("color2"));
    let blend = Blend::from_index(v.choice("blend"));
    let keep = view.keep_alpha;
    let stage = view.to_stage();
    // A view that is not turned has one stage height for each row.
    let level = stage.0[1] == 0.0 && stage.0[0] != 0.0;
    let (w, step) = (pic.w, stage.0[0] * kx);
    rows(pic.px, w, |y, row| {
        if keep && row.iter().all(|&p| p >> 24 == 0) {
            return;
        }
        let mut lattices = [Lattice::NONE; OCTAVES];
        let mut sums = vec![0.0f32; row.len()];
        let at = |x: usize| {
            let (sx, sy) = stage.map(x as f32 + 0.5, y as f32 + 0.5);
            ((sx - shift_x) * kx, (sy - shift_y) * ky)
        };
        let mut f = 1.0;
        for (i, lattice) in lattices.iter_mut().enumerate().take(octaves) {
            // Each size is shifted, or their lattices line up in a grid.
            let off = i as f32 * 0.618;
            let layer = seed.wrapping_add(i as u32 * 1013);
            if level {
                let (nx, ny) = at(0);
                let line = (nx * f + off, step * f);
                lattice.add_line(&mut sums, line, ny * f + off * 0.7, z, weights[i], layer);
            } else {
                for (x, sum) in sums.iter_mut().enumerate() {
                    let (nx, ny) = at(x);
                    *sum += weights[i] * lattice.at(nx * f + off, ny * f + off * 0.7, z, layer);
                }
            }
            f *= 2.0;
        }
        for (p, &sum) in row.iter_mut().zip(&sums) {
            if keep && *p >> 24 == 0 {
                continue;
            }
            let t = smoothstep(0.0, 1.0, 0.5 + sum * gain);
            let over = [0, 1, 2, 3].map(|k| mix(low[k], high[k], t) * amount);
            *p = pack(blend.mix(unpack(*p), over, keep));
        }
    });
}

// ---- Retro film -------------------------------------------------------------------

fn film_reach(v: &Values, _: &View) -> Reach {
    if v.num("vignette") > 0.0 { Reach::Everywhere } else { Reach::Pixels(0.0) }
}
fn film_moves(v: &Values) -> bool {
    v.flag("animated") && ["grain", "scratches", "dust", "flicker"].iter().any(|k| v.num(k) > 0.0)
}

/// The colour of a film stock for a straight colour in 0..1.
fn stock(style: usize, c: [f32; 3]) -> [f32; 3] {
    let [r, g, b] = c;
    let y = luma(r, g, b);
    // An S curve: film has soft shadows and highlights and a steeper middle.
    let s = |v: f32, k: f32| mix(v, v * v * (3.0 - 2.0 * v), k);
    let sat = |c: [f32; 3], k: f32| {
        let y = luma(c[0], c[1], c[2]);
        c.map(|v| mix(y, v, k))
    };
    match style {
        // Sepia leaning: yellow lights, brown-green shadows, pale blues.
        0 => {
            let c = sat(c, 0.6);
            [s(c[0], 0.2) * 0.94 + 0.07, s(c[1], 0.3) * 0.92 + 0.045, s(c[2], 0.1) * 0.70 + 0.09]
        }
        // Teal shadows against warm lights, with more contrast.
        1 => {
            let c = sat(c, 0.92);
            let (dark, light) = ((1.0 - y) * (1.0 - y), y * y);
            [
                s(c[0], 0.5) - 0.07 * dark + 0.06 * light,
                s(c[1], 0.45) + 0.02 * dark + 0.015 * light,
                s(c[2], 0.4) + 0.09 * dark - 0.07 * light,
            ]
        }
        2 => {
            let c = sat(c, 1.05);
            [
                mix(c[0], c[0].max(0.0).sqrt(), 0.3) * 0.98 + 0.03,
                s(c[1], 0.15) * 0.97 + 0.01,
                s(c[2], 0.25) * 0.82,
            ]
        }
        _ => {
            // Weighted towards red, as old panchromatic stock saw it.
            let grey = s(0.35 * r + 0.55 * g + 0.10 * b, 0.55);
            [grey; 3]
        }
    }
}

/// Thin upright lines worn into the film.
struct Scratches {
    amount: f32,
    frame: i32,
    seed: u32,
    /// One pixel in stage units.
    pixel: f32,
}

/// One scratch where it crosses a stage height: its place, half width and
/// strength. Negative strength is dark.
#[derive(Clone, Copy, Default)]
struct Line {
    at: f32,
    half: f32,
    strength: f32,
}

/// The scratches near the last pixel, so that a row works them out only once.
#[derive(Clone, Copy)]
struct Near {
    cell: i32,
    height: f32,
    lines: [Line; 3],
}

impl Scratches {
    const CELL: f32 = 70.0;
    const START: Near = Near {
        cell: i32::MIN,
        height: 0.0,
        lines: [Line { at: 0.0, half: 0.0, strength: 0.0 }; 3],
    };

    fn line(&self, c: i32, y: f32) -> Line {
        // A scratch lasts a few frames and jitters while it does.
        let life = self.frame.wrapping_add((hash2(c, 1, self.seed) % 5) as i32).div_euclid(5);
        let h = hash3(c, life, 2, self.seed);
        if unit(h) >= self.amount * 0.6 {
            return Line::default();
        }
        let pick = |n: u32| unit(hash(h.wrapping_add(n)));
        let jitter = unit(hash3(c, self.frame, 3, self.seed)) - 0.5;
        let wander = crate::noise::perlin(y / 90.0, pick(2) * 40.0, 0.5, self.seed);
        // It fades in and out along its length.
        let run = crate::noise::perlin(y / 130.0, pick(4) * 50.0, life as f32 * 0.7, self.seed);
        let strength = smoothstep(-0.25, 0.2, run) * (0.35 + 0.45 * pick(5));
        Line {
            at: (c as f32 + pick(1)) * Self::CELL + jitter * 3.0 + 2.5 * wander,
            half: 0.3 + 0.7 * pick(3),
            strength: if pick(6) < 0.7 { strength } else { -strength },
        }
    }

    /// Light (positive) or dark (negative) at a stage point.
    #[inline]
    fn at(&self, near: &mut Near, x: f32, y: f32) -> f32 {
        let cell = (x / Self::CELL).floor() as i32;
        if cell != near.cell || (y - near.height).abs() > 0.25 * self.pixel {
            let around = [cell.saturating_sub(1), cell, cell.saturating_add(1)];
            *near = Near { cell, height: y, lines: around.map(|c| self.line(c, y)) };
        }
        let mut sum = 0.0;
        for l in near.lines {
            if l.strength == 0.0 {
                continue;
            }
            // How much of the pixel the line covers.
            let cover = ((l.half - (x - l.at).abs()) / self.pixel + 0.5)
                .clamp(0.0, (2.0 * l.half / self.pixel).min(1.0));
            sum += cover * l.strength;
        }
        sum
    }
}

/// Specks and hairs lying on the film.
struct Dust {
    amount: f32,
    frame: i32,
    seed: u32,
    pixel: f32,
}

impl Dust {
    const CELL: f32 = 80.0;

    /// Dark (negative) or light (positive) at a stage point. `near` remembers
    /// the cell of the last pixel.
    #[inline]
    fn at(&self, near: &mut ((i32, i32), u32), x: f32, y: f32) -> f32 {
        let (cx, cy) = ((x / Self::CELL).floor() as i32, (y / Self::CELL).floor() as i32);
        if near.0 != (cx, cy) {
            *near = ((cx, cy), hash3(cx, cy, self.frame, self.seed.wrapping_add(77)));
        }
        let h = near.1;
        if unit(h) >= self.amount * 0.55 {
            return 0.0;
        }
        let pick = |n: u32| unit(hash(h.wrapping_add(n)));
        let hair = pick(1) < 0.18;
        let size = if hair { 8.0 + 14.0 * pick(2) } else { 0.8 + 3.5 * pick(2) * pick(2) };
        // Kept inside its own cell, so one cell is all there is to look at.
        let room = Self::CELL - 2.0 * (size + 4.0);
        let dx = x - (cx as f32 * Self::CELL + size + 4.0 + room * pick(3));
        let dy = y - (cy as f32 * Self::CELL + size + 4.0 + room * pick(4));
        if dx.abs() > size + 4.0 || dy.abs() > size + 4.0 {
            return 0.0;
        }
        let distance = if hair {
            // A bent thread.
            let (s, c) = (pick(5) * std::f32::consts::TAU).sin_cos();
            let (along, across) = (dx * c + dy * s, dy * c - dx * s);
            let bend = (pick(6) - 0.5) * 1.6 * (along * along / size - size * 0.4);
            let wave = 1.5 * (along * 0.35 + pick(7) * 6.0).sin();
            (across - bend - wave).abs().max(along.abs() - size) - 0.45
        } else {
            // A lumpy dot.
            let lumps = crate::noise::perlin(dx / size * 1.7, dy / size * 1.7, pick(5) * 9.0, h);
            dx.hypot(dy) - size * (1.0 + 0.8 * lumps)
        };
        let cover = (0.5 - distance / self.pixel).clamp(0.0, 1.0);
        cover * if pick(8) < 0.75 { -0.85 } else { 0.8 }
    }
}

fn retro_film(pic: &mut Picture, v: &Values, view: &View) {
    let style = v.choice("style");
    let amount = v.f("amount");
    let fade = v.f("fade");
    let grain_amount = v.f("grain");
    let scratch_amount = v.f("scratches");
    let dust_amount = v.f("dust");
    let flicker = v.f("flicker");
    let vignette = v.f("vignette");
    if [amount, fade, grain_amount, scratch_amount, dust_amount, flicker, vignette]
        .iter()
        .all(|&a| a <= 0.0)
    {
        return;
    }
    let frame = frame_number(view, v.flag("animated"));
    let seed = v.seed();
    let pixel = 1.0 / view.px(1.0).max(1e-3);
    let grain = Grain::new(true, 1.6, view, frame, seed.wrapping_add(31));
    let scratches = Scratches { amount: scratch_amount, frame, seed, pixel };
    let dust = Dust { amount: dust_amount, frame, seed, pixel };
    // The lamp: brighter and darker from frame to frame.
    let exposure = 1.0 + flicker * 0.3 * (unit(hash2(frame, 9, seed)) - 0.5) * 2.0;
    let (lift, ceiling) = (0.22 * fade, 1.0 - 0.07 * fade);
    let stage = view.to_stage();
    let (mid_x, mid_y) = (pic.w as f32 * 0.5, pic.h as f32 * 0.5);
    rows(pic.px, pic.w, |y, row| {
        let ny = (y as f32 + 0.5 - mid_y) / mid_y;
        let mut lines = Scratches::START;
        let mut spot = ((i32::MIN, i32::MIN), 0);
        // Drawings are flat: the last colour is usually the next one too.
        let tone = |p: u32| {
            let [r, g, b, a] = straight(p);
            let mut c = [r, g, b];
            if amount > 0.0 {
                let old = stock(style, c);
                c = [0, 1, 2].map(|i| mix(c[i], old[i], amount));
            }
            let c = c.map(|v| (lift + v.clamp(0.0, 1.0) * (ceiling - lift)) * exposure);
            (c, a)
        };
        let mut last = (0, tone(0));
        for (x, p) in row.iter_mut().enumerate() {
            if *p >> 24 == 0 {
                continue;
            }
            if *p != last.0 {
                last = (*p, tone(*p));
            }
            let (mut c, a) = last.1;
            if vignette > 0.0 {
                let nx = (x as f32 + 0.5 - mid_x) / mid_x;
                // 0 in the middle, 1 in the corners.
                let far = (nx * nx + ny * ny) * 0.5;
                let shade = 1.0 - vignette * 0.85 * smoothstep(0.12, 1.0, far);
                c = c.map(|v| v * shade);
            }
            let (sx, sy) = stage.map(x as f32 + 0.5, y as f32 + 0.5);
            if grain_amount > 0.0 {
                let [n] = grain.at::<1>(sx, sy);
                // Grain shows most in the middle tones.
                let y = luma(c[0], c[1], c[2]).clamp(0.0, 1.0);
                let n = n * grain_amount * 0.26 * (0.4 + 2.4 * y * (1.0 - y));
                c = c.map(|v| v + n);
            }
            let mut marks = |m: f32| {
                let to = if m > 0.0 { 0.95 } else { 0.06 };
                c = c.map(|v| mix(v, to, m.abs().min(1.0)));
            };
            if scratch_amount > 0.0 {
                marks(scratches.at(&mut lines, sx, sy));
            }
            if dust_amount > 0.0 {
                marks(dust.at(&mut spot, sx, sy));
            }
            *p = crate::picture::premultiply([c[0], c[1], c[2], a]);
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    const W: usize = 96;
    const H: usize = 80;

    /// A shaded disc with a dark line and a loose speck, on nothing.
    fn art() -> Vec<u32> {
        (0..W * H)
            .map(|i| {
                let (x, y) = ((i % W) as f32 + 0.5, (i / W) as f32 + 0.5);
                let d = (x - 40.0).hypot(y - 40.0);
                let cover = (24.5 - d).clamp(0.0, 1.0);
                let speck = (2.5 - (x - 80.0).hypot(y - 20.0)).clamp(0.0, 1.0);
                let ink = if (x - y).abs() < 1.5 { 0.15 } else { 1.0 };
                let a = 255.0 * cover.max(speck);
                let k = a / 255.0 * ink;
                pack([(2.0 * x + 40.0) * k, 150.0 * k, (2.0 * y + 30.0) * k, a])
            })
            .collect()
    }

    fn effect(id: &str) -> &'static Fx {
        EFFECTS.iter().find(|f| f.id == id).unwrap()
    }

    fn defaults(fx: &Fx) -> Vec<f64> {
        use crate::catalog::ParamKind;
        fx.params
            .iter()
            .map(|p| match p.kind {
                ParamKind::Number { default, .. } => default,
                ParamKind::Color(c) => f64::from(c),
                ParamKind::Flag(b) => f64::from(u8::from(b)),
                ParamKind::Choice(_, i) => f64::from(i),
                _ => 0.0,
            })
            .collect()
    }

    fn with(fx: &Fx, set: &[(&str, f64)]) -> Vec<f64> {
        let mut v = defaults(fx);
        for (key, value) in set {
            v[fx.params.iter().position(|p| p.key == *key).unwrap()] = *value;
        }
        v
    }

    fn run(fx: &'static Fx, values: &[f64], px: &mut [u32], w: usize, h: usize, view: &View) {
        (fx.apply.unwrap())(&mut Picture { px, w, h }, &Values::new(fx, values), view);
    }

    fn valid(px: &[u32]) -> bool {
        px.iter().all(|&c| {
            let [r, g, b, a] = unpack(c);
            r <= a && g <= a && b <= a
        })
    }

    #[test]
    fn neutral_settings_change_nothing() {
        let neutral: [(&str, &[(&str, f64)]); 7] = [
            ("sharpen", &[("amount", 0.0)]),
            ("unsharpMask", &[("amount", 0.0)]),
            ("reduceNoise", &[("strength", 0.0)]),
            // A speck of one pixel only: nothing here is that small.
            ("removeDust", &[("size", 1.0), ("threshold", 255.0)]),
            ("addNoise", &[("amount", 0.0)]),
            ("clouds", &[("amount", 0.0)]),
            (
                "retroFilm",
                &[
                    ("amount", 0.0),
                    ("fade", 0.0),
                    ("grain", 0.0),
                    ("scratches", 0.0),
                    ("dust", 0.0),
                    ("flicker", 0.0),
                    ("vignette", 0.0),
                ],
            ),
        ];
        for (id, set) in neutral {
            let fx = effect(id);
            let mut a = art();
            run(fx, &with(fx, set), &mut a, W, H, &View::centred(W, H));
            assert!(a == art(), "{id}");
        }
    }

    #[test]
    fn results_are_valid_and_tiny_pictures_are_safe() {
        for fx in EFFECTS {
            for (w, h) in [(1, 1), (1, 9), (9, 1), (W, H)] {
                for scale in [0.01, 1.0, 16.0] {
                    let mut a: Vec<u32> =
                        art().into_iter().cycle().skip(3000).take(w * h).collect();
                    let view = View { ppu: scale, frame: 1e9, ..View::centred(w, h) };
                    let strong: Vec<f64> = fx
                        .params
                        .iter()
                        .zip(defaults(fx))
                        .map(|(p, d)| match p.kind {
                            crate::catalog::ParamKind::Number { max, .. } => max,
                            _ => d,
                        })
                        .collect();
                    run(fx, &strong, &mut a, w, h, &view);
                    assert!(valid(&a), "{} {w}x{h} at {scale}", fx.id);
                }
            }
        }
    }

    #[test]
    fn twice_the_size_looks_the_same() {
        let big_art: Vec<u32> = {
            let a = art();
            (0..4 * W * H).map(|i| a[i / (4 * W) * W + i % (2 * W) / 2]).collect()
        };
        for fx in EFFECTS {
            let v = defaults(fx);
            let view = View { keep_alpha: true, frame: 5.0, ..View::centred(W, H) };
            let twice =
                View { ppu: 2.0, to_pixel: [2.0, 0.0, 0.0, 2.0, W as f64, H as f64], ..view };
            let (mut small, mut big) = (art(), big_art.clone());
            run(fx, &v, &mut small, W, H, &view);
            run(fx, &v, &mut big, 2 * W, 2 * H, &twice);
            // Means over 8x8 stage blocks, so grain does not count.
            let block = |px: &[u32], n: usize, bx: usize, by: usize| {
                let mut sum = 0.0;
                for y in by * 8 * n..(by * 8 + 8) * n {
                    for x in bx * 8 * n..(bx * 8 + 8) * n {
                        sum += unpack(px[y * W * n + x]).iter().sum::<f32>() / 4.0;
                    }
                }
                sum / (64 * n * n) as f32
            };
            let off: f32 = (0..H / 8)
                .flat_map(|y| (0..W / 8).map(move |x| (x, y)))
                .map(|(x, y)| (block(&small, 1, x, y) - block(&big, 2, x, y)).abs())
                .sum::<f32>()
                / (W / 8 * H / 8) as f32;
            assert!(off < 5.0, "{}: {off}", fx.id);
        }
    }

    /// The application may hand over only the art and its surroundings.
    #[test]
    fn a_cut_out_gives_the_same_result() {
        let (w, h) = (3 * W, 3 * H);
        let small = art();
        let mut full = vec![0u32; w * h];
        for y in 0..H {
            full[(y + H) * w + W..(y + H) * w + 2 * W].copy_from_slice(&small[y * W..(y + 1) * W]);
        }
        let cases: [(&str, &[(&str, f64)]); 8] = [
            ("sharpen", &[]),
            ("unsharpMask", &[]),
            ("unsharpMask", &[("radius", 9.0)]),
            ("reduceNoise", &[]),
            ("removeDust", &[]),
            ("addNoise", &[]),
            ("clouds", &[]),
            ("retroFilm", &[("vignette", 0.0)]),
        ];
        for (id, set) in cases {
            let fx = effect(id);
            let v = with(fx, set);
            let view = View { keep_alpha: true, frame: 5.0, ..View::centred(w, h) };
            let Reach::Pixels(reach) = (fx.reach)(&Values::new(fx, &v), &view) else {
                panic!("{id} should have a short reach");
            };
            let pad = reach.ceil() as usize + 1;
            let (x0, y0) = (W.saturating_sub(pad), H.saturating_sub(pad));
            let (x1, y1) = ((2 * W + pad).min(w), (2 * H + pad).min(h));
            let mut part: Vec<u32> =
                (y0..y1).flat_map(|y| full[y * w + x0..y * w + x1].to_vec()).collect();
            let mut moved = view;
            moved.to_pixel[4] -= x0 as f64;
            moved.to_pixel[5] -= y0 as f64;
            let mut whole = full.clone();
            run(fx, &v, &mut whole, w, h, &view);
            run(fx, &v, &mut part, x1 - x0, y1 - y0, &moved);
            for (i, &got) in part.iter().enumerate() {
                let want = whole[(y0 + i / (x1 - x0)) * w + x0 + i % (x1 - x0)];
                let far = (0..4).map(|k| (got >> (8 * k) & 255).abs_diff(want >> (8 * k) & 255));
                assert!(far.max() <= Some(2), "{id} at {i}: {got:08x} {want:08x}");
            }
        }
    }

    #[test]
    fn a_clear_layer_stays_clear() {
        for fx in EFFECTS {
            let mut a = vec![0u32; W * H];
            let view = View { keep_alpha: true, frame: 5.0, ..View::centred(W, H) };
            run(fx, &defaults(fx), &mut a, W, H, &view);
            assert!(a.iter().all(|&c| c == 0), "{}", fx.id);
        }
    }

    #[test]
    fn sharpening_leaves_flat_colour_and_the_shape_alone() {
        let flat: Vec<u32> = art()
            .iter()
            .map(|&c| {
                let k = (c >> 24) as f32 / 255.0;
                pack([200.0 * k, 90.0 * k, 40.0 * k, 255.0 * k])
            })
            .collect();
        for id in ["sharpen", "unsharpMask"] {
            let fx = effect(id);
            for radius in [1.0, 20.0] {
                let v =
                    if id == "sharpen" { defaults(fx) } else { with(fx, &[("radius", radius)]) };
                let mut a = flat.clone();
                run(fx, &v, &mut a, W, H, &View::centred(W, H));
                for (&got, &want) in a.iter().zip(&flat) {
                    assert_eq!(got >> 24, want >> 24);
                    let far =
                        (0..3).map(|k| (got >> (8 * k) & 255).abs_diff(want >> (8 * k) & 255));
                    // Rims of low coverage have few levels to be exact with.
                    assert!(far.max() <= Some(3), "{id}: {got:08x} {want:08x}");
                }
            }
        }
    }

    #[test]
    fn dust_goes_and_the_drawing_stays() {
        let fx = effect("removeDust");
        let mut a = art();
        run(fx, &defaults(fx), &mut a, W, H, &View::centred(W, H));
        assert_eq!(a[20 * W + 80], 0, "the speck");
        let before = art();
        // The disc, its round rim and the thin line across it.
        for y in 0..H {
            assert_eq!(a[y * W..y * W + 70], before[y * W..y * W + 70], "row {y}");
        }
    }
}
