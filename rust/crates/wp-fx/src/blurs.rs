//! Blurs beyond the plain one.

use crate::catalog::{CX, CY, Fx, Group, Reach, Values, choice, never, num};
use crate::picture::{Edge, Field, Picture, Rgba, View, mix4, pack, rows, smoothstep, unpack};
use rayon::prelude::*;

pub const EFFECTS: &[Fx] = &[
    Fx {
        kind: 27,
        id: "lensBlur",
        name: "Lens Blur",
        group: Group::Blur,
        tip: "Out of focus as through a camera, with shining highlights.",
        words: "bokeh depth of field defocus iris",
        params: &[
            num("radius", "Radius", 0., 100., 1, 8.),
            choice(
                "shape",
                "Highlight shape",
                &["Circle", "Triangle", "Square", "Pentagon", "Hexagon", "Heptagon", "Octagon"],
                0,
            ),
            num("roundness", "Shape roundness", 0., 1., 2, 0.),
            num("angle", "Shape angle", -180., 180., 0, 0.),
            num("highlights", "Highlight strength", 0., 4., 2, 1.),
            num("threshold", "Highlight threshold", 0., 1., 2, 0.8),
        ],
        reach: lens_reach,
        moves: never,
        apply: Some(lens_blur),
    },
    Fx {
        kind: 28,
        id: "surfaceBlur",
        name: "Smoothing",
        group: Group::Blur,
        tip: "Smooths surfaces and keeps lines and edges sharp.",
        words: "surface bilateral edge preserving skin",
        params: &[
            num("radius", "Radius", 0., 50., 1, 6.),
            num("threshold", "Edge threshold", 1., 255., 0, 30.),
        ],
        reach: surface_reach,
        moves: never,
        apply: Some(surface_blur),
    },
    Fx {
        kind: 29,
        id: "tiltShift",
        name: "Tilt Shift",
        group: Group::Blur,
        tip: "Keeps a band sharp and blurs what is far from it.",
        words: "miniature focus depth",
        params: &[
            CX,
            CY,
            num("angle", "Angle", -180., 180., 0, 0.),
            num("focus", "Sharp width", 0., 4000., 0, 60.),
            num("falloff", "Transition", 1., 4000., 0, 240.),
            num("radius", "Radius", 0., 100., 1, 16.),
        ],
        reach: tilt_reach,
        moves: never,
        apply: Some(tilt_shift),
    },
    Fx {
        kind: 30,
        id: "feather",
        name: "Feather Edge",
        group: Group::Blur,
        tip: "Softens the outline inwards. The inside stays sharp.",
        words: "fade alpha soft edge",
        params: &[num("radius", "Width", 0., 200., 1, 12.)],
        // It only takes alpha away; one clear ring round the art is all it needs.
        reach: |_, _| Reach::Pixels(1.0),
        moves: never,
        apply: Some(feather),
    },
];

// ---- Small pictures --------------------------------------------------------

/// Where the grid of cells `f` pixels wide starts, so that it stays with the
/// stage when the application hands over only a part of the picture.
fn phase(view: &View, f: usize) -> (usize, usize) {
    let (x, y) = view.pixel(0.0, 0.0);
    let of = |v: f32| (-(v.clamp(-1e7, 1e7).floor() as i64)).rem_euclid(f as i64) as usize;
    (of(x), of(y))
}

/// The means of cells of `f` by `f` values of a `w` by `h` source. Cell 0
/// starts `off` pixels before it; the outer values repeat.
fn shrink(
    (w, h): (usize, usize),
    f: usize,
    off: (usize, usize),
    at: impl Fn(usize, usize) -> Rgba + Sync,
) -> Field<Rgba> {
    let k = 1.0 / (f * f) as f32;
    Field::from_fn((w + off.0).div_ceil(f), (h + off.1).div_ceil(f), |x, y| {
        let mut sum = [0.0f32; 4];
        for j in 0..f {
            let sy = (y * f + j).saturating_sub(off.1).min(h - 1);
            for i in 0..f {
                let v = at((x * f + i).saturating_sub(off.0).min(w - 1), sy);
                for c in 0..4 {
                    sum[c] += v[c];
                }
            }
        }
        sum.map(|v| v * k)
    })
}

// ---- Lens blur -------------------------------------------------------------

/// Above this radius the lens works on a smaller picture: an out of focus
/// picture has no detail that would be lost, and the cost stays bounded.
const LENS_FULL: f32 = 14.0;

fn lens_radius(v: &Values, view: &View) -> f32 {
    view.px(v.num("radius")).clamp(0.0, 2000.0)
}

fn lens_factor(r: f32) -> usize {
    if r <= LENS_FULL / 2.0 { 1 } else { (r / LENS_FULL).ceil() as usize + 1 }
}

fn lens_reach(v: &Values, view: &View) -> Reach {
    let r = lens_radius(v, view);
    if r < 0.05 {
        return Reach::Pixels(0.0);
    }
    Reach::Pixels(r + 3.0 * lens_factor(r) as f32 + 2.0)
}

/// One line of the aperture: the weight `weight` from `from` to `to`, at `dy`
/// lines from the centre.
struct Span {
    dy: i32,
    from: f32,
    to: f32,
    weight: f32,
}

/// The aperture as one span for each line. Several scan lines in each give the
/// outline smooth edges.
fn aperture(r: f32, sides: usize, roundness: f32, turn: f32) -> Vec<Span> {
    use std::f32::consts::{PI, TAU};
    const N: usize = 336; // A multiple of 3 to 8, so corners are points.
    let outline: Vec<(f32, f32)> = (0..N)
        .map(|i| {
            let a = i as f32 / N as f32 * TAU;
            let d = if sides < 3 {
                r
            } else {
                let step = TAU / sides as f32;
                let flat = r * (PI / sides as f32).cos() / (a.rem_euclid(step) - step / 2.0).cos();
                flat + (r - flat) * roundness
            };
            let (s, c) = (a + turn).sin_cos();
            (d * c, d * s)
        })
        .collect();
    const SUB: usize = 8;
    let last = r.ceil() as i32 + 1;
    let mut out = Vec::new();
    for dy in -last..=last {
        let (mut area, mut moment, mut hit) = (0.0f32, 0.0f32, 0);
        for k in 0..SUB {
            let y = dy as f32 - 0.5 + (k as f32 + 0.5) / SUB as f32;
            if y.abs() > r {
                continue;
            }
            let (mut lo, mut hi) = (f32::MAX, f32::MIN);
            for i in 0..N {
                let (a, b) = (outline[i], outline[(i + 1) % N]);
                if (a.1 <= y) != (b.1 <= y) {
                    let x = a.0 + (b.0 - a.0) * (y - a.1) / (b.1 - a.1);
                    lo = lo.min(x);
                    hi = hi.max(x);
                }
            }
            if hi > lo {
                area += (hi - lo) / SUB as f32;
                moment += (hi * hi - lo * lo) / 2.0 / SUB as f32;
                hit += 1;
            }
        }
        if hit > 0 && area > 1e-6 {
            let weight = hit as f32 / SUB as f32;
            let (mid, half) = (moment / area, area / weight / 2.0);
            out.push(Span { dy, from: mid - half, to: mid + half, weight });
        }
    }
    out
}

/// Convolution with the aperture by running sums along the lines: the cost
/// grows with the radius, not with its square.
fn convolve(src: &Field<Rgba>, spans: &[Span], r: f32) -> Field<Rgba> {
    let (w, h) = (src.w, src.h);
    let pad = r.ceil() as usize + 3;
    let stride = w + 2 * pad + 1;
    let mut sums = vec![[0.0f32; 4]; stride * h];
    rows(&mut sums, stride, |y, out| {
        let row = src.row(y);
        let mut s = [0.0f32; 4];
        for (i, o) in out.iter_mut().enumerate() {
            *o = s;
            let v = row[i.saturating_sub(pad).min(w - 1)];
            for c in 0..4 {
                s[c] += v[c];
            }
        }
    });
    let total: f32 = spans.iter().map(|s| (s.to - s.from) * s.weight).sum();
    let k = 1.0 / total.max(1e-6);
    let mut out = Field::<Rgba>::new(w, h);
    rows(&mut out.data, w, |y, line| {
        for span in spans {
            let sy = (y as i32 - span.dy).clamp(0, h as i32 - 1) as usize;
            let row = &sums[sy * stride..(sy + 1) * stride];
            // The place in the sums of an end of the span, for the first pixel.
            let end = |off: f32| {
                let p = (pad as f32 + 0.5 - off).clamp(0.0, (2 * pad) as f32);
                let i = p as usize;
                (&row[i..i + w], &row[i + 1..i + 1 + w], p - i as f32)
            };
            let (a0, a1, at) = end(span.to);
            let (b0, b1, bt) = end(span.from);
            let q = span.weight * k;
            for (x, v) in line.iter_mut().enumerate() {
                for c in 0..4 {
                    let a = a0[x][c] + (a1[x][c] - a0[x][c]) * at;
                    let b = b0[x][c] + (b1[x][c] - b0[x][c]) * bt;
                    v[c] += (b - a) * q;
                }
            }
        }
    });
    out
}

/// Gives bright parts more weight in the mean, in a way that can be undone:
/// an even area keeps its colour, while a point of light opens into a disc.
#[derive(Clone, Copy)]
struct Shine {
    from: f32,
    k: f32,
}

impl Shine {
    /// The factor that expands a linear colour of this brightness.
    fn expand(self, y: f32) -> f32 {
        if y <= self.from {
            return 1.0;
        }
        let u = ((y - self.from) / (1.0 - self.from)).min(1.0);
        (self.from + (1.0 - self.from) * u / (1.0 - self.k * u)) / y
    }
    /// The factor that takes the expansion back.
    fn reduce(self, y: f32) -> f32 {
        if y <= self.from {
            return 1.0;
        }
        let u = (y - self.from) / (1.0 - self.from);
        (self.from + (1.0 - self.from) * u / (1.0 + self.k * u)) / y
    }
}

/// Averages in linear light over the shape of the aperture.
fn lens_blur(pic: &mut Picture, v: &Values, view: &View) {
    let r = lens_radius(v, view);
    if r < 0.05 {
        return;
    }
    let strength = v.f("highlights") * (r / 4.0).min(1.0);
    let shine =
        Shine { from: v.f("threshold").powi(2).min(0.98), k: 1.0 - 1.0 / (1.0 + 12.0 * strength) };
    let light = move |p: u32| -> Rgba {
        let [red, green, blue, a] = unpack(p);
        if a <= 0.0 {
            return [0.0; 4];
        }
        let inv = 1.0 / a;
        let [red, green, blue] = [red, green, blue].map(|c| (c * inv) * (c * inv));
        let alpha = a / 255.0;
        let k = shine.expand(crate::picture::luma(red, green, blue)) * alpha;
        [red * k, green * k, blue * k, alpha]
    };
    let f = lens_factor(r);
    let off = phase(view, f);
    let small = r / f as f32;
    let choice = v.choice("shape");
    let sides = if choice == 0 { 0 } else { choice + 2 };
    // A corner at the top for odd numbers, a flat top for even ones.
    let flat_top = if sides % 2 == 0 { 180.0 / sides.max(1) as f64 } else { 0.0 };
    let turn = view.angle(v.num("angle") - 90.0 + flat_top);
    let spans = aperture(small, sides, v.f("roundness"), turn);
    let (px, w, h) = (&*pic.px, pic.w, pic.h);
    let source = if f == 1 {
        Field::from_fn(w, h, |x, y| light(px[y * w + x]))
    } else {
        shrink((w, h), f, off, |x, y| light(px[y * w + x]))
    };
    let blurred = convolve(&source, &spans, small);
    let inv = 1.0 / f as f32;
    pic.each(|x, y, _| {
        let c = if f == 1 {
            blurred.data[y * blurred.w + x]
        } else {
            let sx = (x as f32 + 0.5 + off.0 as f32) * inv;
            let sy = (y as f32 + 0.5 + off.1 as f32) * inv;
            blurred.sample(sx, sy, Edge::Clamp)
        };
        let alpha = c[3].min(1.0);
        if alpha < 0.5 / 255.0 {
            return 0;
        }
        let inv = 1.0 / alpha;
        let k = inv * shine.reduce(crate::picture::luma(c[0], c[1], c[2]) * inv);
        let back = |l: f32| (l * k).clamp(0.0, 1.0).sqrt() * alpha * 255.0;
        pack([back(c[0]), back(c[1]), back(c[2]), alpha * 255.0])
    });
}

// ---- Smoothing -------------------------------------------------------------

/// Distances between neighbours in the passes: doubling, and together the
/// radius. Few samples then cover a wide area.
fn surface_steps(r: f32) -> Vec<usize> {
    let mut left = r.round().clamp(0.0, 1000.0) as usize;
    let mut step = 1;
    let mut out = Vec::new();
    while left >= step {
        out.push(step);
        left -= step;
        step *= 2;
    }
    if left > 0 {
        out.push(left);
    }
    if out.is_empty() && r > 0.0 {
        out.push(1);
    }
    // Widest first: the passes after it even out what its few samples leave.
    out.sort_unstable_by(|a, b| b.cmp(a));
    out
}

fn surface_reach(v: &Values, view: &View) -> Reach {
    let steps = surface_steps(view.px(v.num("radius")));
    Reach::Pixels(steps.iter().sum::<usize>() as f32)
}

/// Pixels handled together, so that the compiler can use vector instructions.
const RUN: usize = 64;

/// One pass over the four channel planes: each pixel becomes the mean of itself
/// and the eight neighbours at distance `s` that look like the pixel was at the
/// start, which keeps thin lines from wearing away pass after pass. All sums fit
/// in 16 bits: the spatial weights add to 16 and a likeness is at most 16.
fn surface_pass(
    src: &[Vec<u8>; 4],
    guide: &[Vec<u8>; 4],
    (w, h): (usize, usize),
    s: usize,
    limit: u16,
) -> [Vec<u8>; 4] {
    // Columns repeated at both sides, so the inner loop needs no tests.
    let long = w.div_ceil(RUN) * RUN;
    let stride = long + 2 * s;
    let wide: Vec<Vec<u8>> = src
        .iter()
        .map(|plane| {
            let mut out = vec![0; stride * h];
            rows(&mut out, stride, |y, row| {
                let from = &plane[y * w..(y + 1) * w];
                for (i, o) in row.iter_mut().enumerate() {
                    *o = from[i.saturating_sub(s).min(w - 1)];
                }
            });
            out
        })
        .collect();
    // Full likeness up to the threshold, none at twice it.
    let scale = 4096 / limit;
    let full = ((u32::from(limit) * u32::from(scale)) >> 8) as u16;
    let mut inter = vec![0u8; w * h * 4];
    inter.par_chunks_mut(w * 4).enumerate().for_each(|(y, out)| {
        for x0 in (0..w).step_by(RUN) {
            let run = |c: usize, at: usize| -> &[u8; RUN] {
                wide[c][at..].first_chunk().expect("the rows are padded to whole runs")
            };
            let centre: [&[u8; RUN]; 4] = std::array::from_fn(|c| run(c, y * stride + s + x0));
            let len = RUN.min(w - x0);
            let like_to: [[u8; RUN]; 4] = std::array::from_fn(|c| {
                let mut out = [0; RUN];
                out[..len].copy_from_slice(&guide[c][y * w + x0..y * w + x0 + len]);
                out
            });
            let mut sum = [4 * full; RUN];
            let mut acc: [[u16; RUN]; 4] =
                std::array::from_fn(|c| std::array::from_fn(|x| u16::from(centre[c][x]) * sum[x]));
            for (dy, dx, k) in [
                (-1i64, 0usize, 1u16),
                (-1, 1, 2),
                (-1, 2, 1),
                (0, 0, 2),
                (0, 2, 2),
                (1, 0, 1),
                (1, 1, 2),
                (1, 2, 1),
            ] {
                let ny = (y as i64 + dy * s as i64).clamp(0, h as i64 - 1) as usize;
                let n: [&[u8; RUN]; 4] = std::array::from_fn(|c| run(c, ny * stride + dx * s + x0));
                let mut far = [0u8; RUN];
                for c in 0..4 {
                    for x in 0..RUN {
                        far[x] = far[x].max(n[c][x].abs_diff(like_to[c][x]));
                    }
                }
                let mut weight = [0u16; RUN];
                for x in 0..RUN {
                    let like = (2 * limit).saturating_sub(u16::from(far[x])).min(limit);
                    weight[x] = ((like * scale) >> 8) * k;
                    sum[x] += weight[x];
                }
                for c in 0..4 {
                    for x in 0..RUN {
                        acc[c][x] += u16::from(n[c][x]) * weight[x];
                    }
                }
            }
            let inv: [f32; RUN] = std::array::from_fn(|x| 1.0 / f32::from(sum[x]));
            for c in 0..4 {
                let to = &mut out[c * w + x0..c * w + x0 + len];
                for (x, o) in to.iter_mut().enumerate() {
                    *o = (f32::from(acc[c][x]) * inv[x] + 0.5) as u8;
                }
            }
        }
    });
    std::array::from_fn(|c| {
        let mut plane = vec![0; w * h];
        rows(&mut plane, w, |y, row| {
            row.copy_from_slice(&inter[y * w * 4 + c * w..y * w * 4 + (c + 1) * w]);
        });
        plane
    })
}

/// A wavelet-like edge keeping blur: lines differ too much from the surface
/// beside them to take part in its mean.
fn surface_blur(pic: &mut Picture, v: &Values, view: &View) {
    let r = view.px(v.num("radius"));
    let steps = surface_steps(r);
    if steps.is_empty() {
        return;
    }
    let (w, h) = (pic.w, pic.h);
    let limit = v.f("threshold").round() as u16;
    let guide: [Vec<u8>; 4] = std::array::from_fn(|c| {
        let shift = [16, 8, 0, 24][c];
        let mut plane = vec![0; w * h];
        rows(&mut plane, w, |y, row| {
            for (o, p) in row.iter_mut().zip(&pic.px[y * w..(y + 1) * w]) {
                *o = (p >> shift) as u8;
            }
        });
        plane
    });
    let mut planes = guide.clone();
    for s in steps {
        planes = surface_pass(&planes, &guide, (w, h), s, limit.max(1));
    }
    // Below one pixel the effect fades in.
    let amount = r.min(1.0);
    pic.each(|x, y, p| {
        let i = y * w + x;
        let out = std::array::from_fn(|c| f32::from(planes[c][i]));
        pack(mix4(unpack(p), out, amount))
    });
}

// ---- Tilt shift ------------------------------------------------------------

/// Blur of the small three by three tent, as a standard deviation in its own
/// pixels.
const TENT: f32 = 0.71;

/// The standard deviation, in full pixels, of the smaller pictures 1, 2, 3...
/// (halved that many times), up to the first that is at least `most`.
fn tilt_levels(most: f32) -> Vec<f32> {
    let mut out = Vec::new();
    let (mut variance, mut f) = (0.0f32, 1.0f32);
    while out.len() < 10 && out.last().is_none_or(|&s| s < most) && most > TENT {
        f *= 2.0;
        variance += f * f / 16.0 + (TENT * f).powi(2);
        out.push((variance + f * f / 6.0).sqrt());
    }
    out
}

fn tilt_sigma(v: &Values, view: &View) -> f32 {
    view.px(v.num("radius")).clamp(0.0, 2000.0) / 2.0
}

fn tilt_reach(v: &Values, view: &View) -> Reach {
    let most = tilt_sigma(v, view);
    let levels = tilt_levels(most).len();
    let spread: usize = (1..=levels).map(|k| 4 << k).sum();
    Reach::Pixels(if most < 0.02 { 0.0 } else { spread as f32 + 2.0 })
}

struct Level {
    picture: Field<Rgba>,
    off: (usize, usize),
    inv: f32,
}

impl Level {
    fn at(&self, x: usize, y: usize) -> Rgba {
        let sx = (x as f32 + 0.5 + self.off.0 as f32) * self.inv;
        let sy = (y as f32 + 0.5 + self.off.1 as f32) * self.inv;
        self.picture.sample(sx, sy, Edge::Clamp)
    }
}

/// The one-two-one mean of a value and its neighbours, both ways.
fn tent((w, h): (usize, usize), x: usize, y: usize, at: impl Fn(usize, usize) -> Rgba) -> Rgba {
    let mut sum = [0.0f32; 4];
    for (ny, ky) in [(y.saturating_sub(1), 0.25), (y, 0.5), ((y + 1).min(h - 1), 0.25)] {
        for (nx, kx) in [(x.saturating_sub(1), 0.25), (x, 0.5), ((x + 1).min(w - 1), 0.25)] {
            let p = at(nx, ny);
            for c in 0..4 {
                sum[c] += p[c] * kx * ky;
            }
        }
    }
    sum
}

/// Blurs more the further a pixel is from the band, by mixing the two nearest
/// of a set of ever smaller and softer copies.
fn tilt_shift(pic: &mut Picture, v: &Values, view: &View) {
    let most = tilt_sigma(v, view);
    if most < 0.02 {
        return;
    }
    let src = pic.px.to_vec();
    let size = (pic.w, pic.h);
    let sigmas = tilt_levels(most);
    let mut levels: Vec<Level> = Vec::with_capacity(sigmas.len());
    for k in 1..=sigmas.len() {
        let f = 1usize << k;
        let off = phase(view, f);
        let small = match levels.last() {
            None => shrink(size, 2, off, |x, y| unpack(src[y * size.0 + x])),
            Some(last) => {
                let more = ((off.0 - last.off.0) / (f / 2), (off.1 - last.off.1) / (f / 2));
                let from = &last.picture;
                shrink((from.w, from.h), 2, more, |x, y| from.data[y * from.w + x])
            }
        };
        let size = (small.w, small.h);
        let picture = Field::from_fn(size.0, size.1, |x, y| {
            tent(size, x, y, |x, y| small.data[y * size.0 + x])
        });
        levels.push(Level { picture, off, inv: 1.0 / f as f32 });
    }
    let to_stage = view.to_stage();
    let soft = |x: usize, y: usize| tent(size, x, y, |x, y| unpack(src[y * size.0 + x]));
    let (cx, cy) = (v.f("centerX"), v.f("centerY"));
    // Across the band.
    let (ny, nx) = (v.f("angle") + 90.0).to_radians().sin_cos();
    let half = v.f("focus") / 2.0;
    let falloff = v.f("falloff");
    pic.each(|x, y, p| {
        let (sx, sy) = to_stage.map(x as f32 + 0.5, y as f32 + 0.5);
        let away = ((sx - cx) * nx + (sy - cy) * ny).abs();
        let want = most * smoothstep(half, half + falloff, away);
        if want <= 0.0 {
            return p;
        }
        if want <= TENT {
            return pack(mix4(unpack(p), soft(x, y), want / TENT));
        }
        let i = sigmas.partition_point(|&s| s < want).min(sigmas.len().saturating_sub(1));
        let Some(upper) = levels.get(i) else {
            return pack(soft(x, y));
        };
        let (low, lower) =
            if i == 0 { (TENT, soft(x, y)) } else { (sigmas[i - 1], levels[i - 1].at(x, y)) };
        let t = ((want - low) / (sigmas[i] - low)).clamp(0.0, 1.0);
        pack(mix4(lower, upper.at(x, y), t))
    });
}

// ---- Feather ---------------------------------------------------------------

/// No clear pixel found.
const NONE: i32 = i32::MAX;

/// Softens the outline by the distance of each pixel from it, so that thin
/// parts fade and the inside stays as it is.
fn feather(pic: &mut Picture, v: &Values, view: &View) {
    let width = view.px(v.num("radius"));
    if width <= 0.0 {
        return;
    }
    let (w, h) = (pic.w, pic.h);
    let alpha: Vec<u8> = pic.map(|p| (p >> 24) as f32).data.iter().map(|&a| a as u8).collect();
    // How much of each pixel the shape covers: its alpha against the most
    // opaque neighbour, so a half clear fill counts as inside.
    let cover = Field::from_fn(w, h, |x, y| {
        let a = alpha[y * w + x];
        if a == 0 || a == 255 {
            return f32::from(a) / 255.0;
        }
        let mut most = a;
        for ny in y.saturating_sub(1)..(y + 2).min(h) {
            for nx in x.saturating_sub(1)..(x + 2).min(w) {
                most = most.max(alpha[ny * w + nx]);
            }
        }
        f32::from(a) / f32::from(most)
    });
    let outside = |i: usize| cover.data[i] < 0.5;
    // The line of the nearest outside pixel in each column.
    let mut near = vec![NONE; w * h];
    let mut last = vec![NONE; w];
    for y in 0..h {
        for x in 0..w {
            if outside(y * w + x) {
                last[x] = y as i32;
            }
            near[y * w + x] = last[x];
        }
    }
    last.fill(NONE);
    for y in (0..h).rev() {
        for x in 0..w {
            if outside(y * w + x) {
                last[x] = y as i32;
            }
            let (here, below) = (near[y * w + x], last[x]);
            if below != NONE && (here == NONE || below - (y as i32) < y as i32 - here) {
                near[y * w + x] = below;
            }
        }
    }
    if near.iter().all(|&n| n == NONE) {
        return;
    }
    rows(pic.px, w, |y, row| {
        // Lower envelope of one parabola for each column gives the nearest
        // outside pixel in the plane.
        let height = |x: usize| {
            let d = i64::from(near[y * w + x]) - y as i64;
            (d * d) as f64 + (x * x) as f64
        };
        let mut hull: Vec<(usize, f64)> = Vec::with_capacity(16);
        for x in (0..w).filter(|&x| near[y * w + x] != NONE) {
            let mut start = f64::MIN;
            while let Some(&(q, from)) = hull.last() {
                start = (height(x) - height(q)) / (2.0 * (x - q) as f64);
                if start > from {
                    break;
                }
                hull.pop();
                start = f64::MIN;
            }
            hull.push((x, start));
        }
        let mut k = 0;
        for (x, p) in row.iter_mut().enumerate() {
            while k + 1 < hull.len() && hull[k + 1].1 < x as f64 {
                k += 1;
            }
            if *p >> 24 == 0 {
                continue;
            }
            let q = hull[k].0;
            let qy = near[y * w + q] as usize;
            let d = (q as f32 - x as f32).hypot(qy as f32 - y as f32);
            let d = d + cover.data[qy * w + q] - 0.5;
            let keep = 1.0 - (1.0 - smoothstep(0.0, width, d)) * width.min(1.0);
            if keep < 1.0 {
                *p = pack(unpack(*p).map(|c| c * keep));
            }
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::apply;

    const W: usize = 160;
    const H: usize = 120;

    fn run(id: &str, set: &[(&str, f64)], px: &mut [u32], w: usize, h: usize, view: &View) {
        let fx = EFFECTS.iter().find(|f| f.id == id).unwrap();
        let values: Vec<f64> = fx
            .params
            .iter()
            .map(|p| match set.iter().find(|s| s.0 == p.key) {
                Some(s) => s.1,
                None => match p.kind {
                    crate::ParamKind::Number { default, .. } => default,
                    crate::ParamKind::Choice(_, d) => f64::from(d),
                    _ => 0.0,
                },
            })
            .collect();
        apply(fx, &mut Picture { px, w, h }, &Values::new(fx, &values), view);
    }

    fn square(w: usize, h: usize, colour: u32) -> Vec<u32> {
        let inside = |v: usize, n: usize| v >= n / 4 && v < n * 3 / 4;
        (0..w * h).map(|i| if inside(i % w, w) && inside(i / w, h) { colour } else { 0 }).collect()
    }

    const IDS: [&str; 4] = ["lensBlur", "surfaceBlur", "tiltShift", "feather"];

    #[test]
    fn a_radius_of_nothing_changes_nothing() {
        for id in IDS {
            let mut a = square(W, H, 0x8040_2010);
            run(id, &[("radius", 0.0)], &mut a, W, H, &View::centred(W, H));
            assert!(a == square(W, H, 0x8040_2010), "{id}");
        }
    }

    #[test]
    fn results_are_valid_colour() {
        let noisy: Vec<u32> = (0..W * H)
            .map(|i| {
                let n = (i as u32).wrapping_mul(2_654_435_761);
                let a = n >> 24;
                let c = |s: u32| ((n >> s) & 255) * a / 255;
                a << 24 | c(16) << 16 | c(8) << 8 | c(0)
            })
            .collect();
        for id in IDS {
            for radius in [0.4, 3.0, 40.0] {
                let mut a = noisy.clone();
                run(id, &[("radius", radius)], &mut a, W, H, &View::centred(W, H));
                for c in a {
                    let [r, g, b, alpha] = unpack(c);
                    assert!(r <= alpha && g <= alpha && b <= alpha, "{id} {c:08x}");
                }
            }
        }
    }

    #[test]
    fn a_lens_keeps_an_even_colour_and_opens_a_light_into_a_disc() {
        let mut flat = vec![0xffc8_a064u32; W * H];
        run(
            "lensBlur",
            &[("highlights", 4.0), ("threshold", 0.3)],
            &mut flat,
            W,
            H,
            &View::centred(W, H),
        );
        assert!(flat.iter().all(|&c| c == 0xffc8_a064), "{:08x}", flat[0]);

        let dot = |shine: f64| {
            let mut a = vec![0xff00_0000u32; W * H];
            for y in 59..62 {
                a[y * W + 79..y * W + 82].fill(0xffff_ffff);
            }
            run("lensBlur", &[("highlights", shine)], &mut a, W, H, &View::centred(W, H));
            (a[60 * W + 85] & 255, a[60 * W + 100] & 255)
        };
        let (dull, bright) = (dot(0.0), dot(2.0));
        assert!(bright.0 > dull.0 + 20 && bright.1 == 0, "{dull:?} {bright:?}");
    }

    #[test]
    fn smoothing_evens_grain_and_keeps_an_edge() {
        let mut a: Vec<u32> = (0..W * H)
            .map(|i| {
                let base = if i % W < 80 { 60 } else { 190 };
                let g = base + ((i as u32).wrapping_mul(2_654_435_761) >> 28);
                0xff00_0000 | g << 16 | g << 8 | g
            })
            .collect();
        run("surfaceBlur", &[], &mut a, W, H, &View::centred(W, H));
        let grey = |x: usize| (30..90).map(move |y| (y, x)).map(|(y, x)| a[y * W + x] & 255);
        let spread = grey(40).max().unwrap() - grey(40).min().unwrap();
        assert!(spread <= 6, "{spread}");
        assert!(grey(79).max().unwrap() < 90 && grey(80).min().unwrap() > 180);
    }

    #[test]
    fn tilt_shift_leaves_the_band_as_it_is() {
        let before: Vec<u32> =
            (0..W * H).map(|i| if i % 4 < 2 { 0xffff_ffff } else { 0xff00_0000 }).collect();
        let mut a = before.clone();
        let set = [("focus", 20.0), ("falloff", 20.0)];
        run("tiltShift", &set, &mut a, W, H, &View::centred(W, H));
        assert!(a[55 * W..65 * W] == before[55 * W..65 * W]);
        let far = a[5 * W + 80] & 255;
        assert!((100..160).contains(&far), "{far}");
    }

    #[test]
    fn feather_fades_inwards_only() {
        // A half clear fill keeps its middle as well as an opaque one.
        for colour in [0xffff_0000u32, 0x6060_0000] {
            let mut a = square(W, H, colour);
            run("feather", &[], &mut a, W, H, &View::centred(W, H));
            assert_eq!(a[60 * W + 80], colour);
            assert!(a[60 * W + 40] >> 24 < 8);
            assert!((1..colour >> 24).contains(&(a[60 * W + 46] >> 24)));
            assert_eq!(a[60 * W + 39], 0);
        }
    }

    /// Large radii work on smaller pictures; their cells must stay with the
    /// stage when only the surroundings of the art are drawn.
    #[test]
    fn a_part_of_the_picture_gives_the_same_blur() {
        let (w, h) = (400, 320);
        let full_view = View::centred(w, h);
        for (id, radius) in [("lensBlur", 33.0), ("tiltShift", 12.0), ("surfaceBlur", 13.0)] {
            let fx = EFFECTS.iter().find(|f| f.id == id).unwrap();
            let values: Vec<f64> = fx
                .params
                .iter()
                .map(|p| match p.kind {
                    _ if p.key == "radius" => radius,
                    crate::ParamKind::Number { default, .. } => default,
                    _ => 0.0,
                })
                .collect();
            let Reach::Pixels(reach) = (fx.reach)(&Values::new(fx, &values), &full_view) else {
                panic!("{id}");
            };
            let mut src = vec![0u32; w * h];
            for y in 150..170 {
                src[y * w + 190..y * w + 215].fill(0xffd0_8040);
            }
            let mut full = src.clone();
            apply(fx, &mut Picture { px: &mut full, w, h }, &Values::new(fx, &values), &full_view);
            let pad = reach.ceil() as usize + 1;
            let (x0, y0) = (190usize.saturating_sub(pad), 150usize.saturating_sub(pad));
            let (cw, ch) = ((215 + pad).min(w) - x0, (170 + pad).min(h) - y0);
            let mut part: Vec<u32> =
                (y0..y0 + ch).flat_map(|y| src[y * w + x0..y * w + x0 + cw].to_vec()).collect();
            let mut moved = full_view;
            moved.to_pixel[4] -= x0 as f64;
            moved.to_pixel[5] -= y0 as f64;
            apply(
                fx,
                &mut Picture { px: &mut part, w: cw, h: ch },
                &Values::new(fx, &values),
                &moved,
            );
            for y in 0..h {
                for x in 0..w {
                    let inside = (x0..x0 + cw).contains(&x) && (y0..y0 + ch).contains(&y);
                    let got = if inside { part[(y - y0) * cw + x - x0] } else { 0 };
                    let want = full[y * w + x];
                    let off =
                        unpack(got).iter().zip(unpack(want)).any(|(a, b)| (a - b).abs() > 2.0);
                    assert!(!off, "{id} at {x},{y}: {got:08x} {want:08x}");
                }
            }
        }
    }
}
