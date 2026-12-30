//! Colour corrections.

use rayon::prelude::*;

use crate::catalog::{
    Fx, Group, Values, WHITE, choice, col, everywhere, flag, never, num, on_the_spot,
};
use crate::picture::{
    Edge, Field, Picture, Rgba, View, luma, mix, mix4, premultiply, rows, smoothstep, straight,
};

pub const EFFECTS: &[Fx] = &[
    Fx {
        kind: 68,
        id: "colourToAlpha",
        name: "Colour to Alpha",
        group: Group::Colour,
        tip: "Makes one colour clear, such as white paper.",
        words: "color transparent remove white background key chroma",
        params: &[
            col("color", "Colour", WHITE),
            num("clear", "Clear up to", 0., 1., 2, 0.),
            num("solid", "Solid from", 0., 1., 2, 1.),
        ],
        reach: on_the_spot,
        moves: never,
        apply: Some(colour_to_alpha),
    },
    Fx {
        kind: 69,
        id: "autoAdjust",
        name: "Auto Adjust",
        group: Group::Colour,
        tip: "Finds good contrast or a neutral white by itself.",
        words: "automatic levels contrast white balance",
        params: &[
            choice("mode", "Mode", &["Contrast", "Levels for each colour", "White balance"], 0),
            num("amount", "Amount", 0., 1., 2, 1.),
            num("clip", "Ignore extremes (%)", 0., 5., 2, 0.1),
        ],
        reach: everywhere,
        moves: never,
        apply: Some(auto_adjust),
    },
    Fx {
        kind: 70,
        id: "hueRange",
        name: "Selective Colour",
        group: Group::Colour,
        tip: "Changes one range of hues and leaves the others.",
        words: "color hue selective replace isolate",
        params: &[
            num("hue", "Hue", 0., 360., 0, 0.),
            num("range", "Range", 1., 180., 0, 30.),
            num("softness", "Softness", 0., 1., 2, 0.5),
            num("shift", "Hue shift", -180., 180., 0, 30.),
            num("saturation", "Saturation", -100., 100., 0, 0.),
            num("brightness", "Brightness", -100., 100., 0, 0.),
            flag("isolate", "Other colours grey", false),
        ],
        reach: on_the_spot,
        moves: never,
        apply: Some(hue_range),
    },
    Fx {
        kind: 71,
        id: "shadowsHighlights",
        name: "Shadows and Highlights",
        group: Group::Colour,
        tip: "Opens dark areas and calms bright ones.",
        words: "hdr local contrast tone balance",
        params: &[
            num("shadows", "Shadows", -100., 100., 0, 35.),
            num("highlights", "Highlights", -100., 100., 0, 0.),
            num("radius", "Radius", 1., 400., 0, 40.),
            num("saturation", "Saturation", -100., 100., 0, 10.),
        ],
        reach: shadows_reach,
        moves: never,
        apply: Some(shadows_highlights),
    },
    Fx {
        kind: 72,
        id: "blackWhite",
        name: "Black and White",
        group: Group::Colour,
        tip: "Grey tones with a weight for each colour.",
        words: "monochrome grayscale greyscale channel mixer sepia",
        params: &[
            num("red", "Red", -200., 300., 0, 30.),
            num("green", "Green", -200., 300., 0, 59.),
            num("blue", "Blue", -200., 300., 0, 11.),
            col("tint", "Tint colour", 0xffc8_a878),
            num("tintAmount", "Tint", 0., 1., 2, 0.),
        ],
        reach: on_the_spot,
        moves: never,
        apply: Some(black_white),
    },
    Fx {
        kind: 73,
        id: "exposure",
        name: "Exposure and Vibrance",
        group: Group::Colour,
        tip: "Light in camera stops, with gentle saturation.",
        words: "brightness gamma vibrance stops",
        params: &[
            num("stops", "Exposure", -10., 10., 2, 0.5),
            num("offset", "Offset", -0.5, 0.5, 3, 0.),
            num("gamma", "Gamma", 0.1, 5., 2, 1.),
            num("vibrance", "Vibrance", -100., 100., 0, 0.),
        ],
        reach: on_the_spot,
        moves: never,
        apply: Some(exposure),
    },
];

// ---- Shared ------------------------------------------------------------------

/// Stretches a colour away from its own grey by `k`, stopping at the edge of the
/// range so that the hue never turns by clipping one channel.
#[inline]
fn saturate(c: [f32; 3], k: f32) -> [f32; 3] {
    let l = luma(c[0], c[1], c[2]).clamp(0.0, 1.0);
    let mut k = k.max(0.0);
    if k > 1.0 {
        let mut most = k;
        for v in c {
            if v > l + 1e-6 {
                most = most.min((1.0 - l) / (v - l));
            } else if v < l - 1e-6 {
                most = most.min(l / (l - v));
            }
        }
        k = most.max(1.0);
    }
    c.map(|v| (l + (v - l) * k).clamp(0.0, 1.0))
}

/// Like [`Picture::each_visible`], but repeats the last answer while the pixel
/// stays the same. Cel art is mostly runs of one colour.
fn each_colour(pic: &mut Picture, f: impl Fn(u32) -> u32 + Sync) {
    rows(pic.px, pic.w, |_, row| {
        let (mut was, mut now) = (0, 0);
        for p in row.iter_mut().filter(|p| **p >> 24 != 0) {
            if *p != was {
                was = *p;
                now = f(was);
            }
            *p = now;
        }
    });
}

/// Linear reading of a table that covers 0..1.
#[inline]
fn lookup(table: &[f32], v: f32) -> f32 {
    let at = v.clamp(0.0, 1.0) * (table.len() - 1) as f32;
    let i = (at as usize).min(table.len() - 2);
    mix(table[i], table[i + 1], at - i as f32)
}

/// Changes the red, green and blue of every visible pixel through one table each.
fn through_tables(pic: &mut Picture, tables: &[Vec<f32>; 3]) {
    each_colour(pic, |p| {
        let [r, g, b, a] = straight(p);
        premultiply([lookup(&tables[0], r), lookup(&tables[1], g), lookup(&tables[2], b), a])
    });
}

// ---- Colour to alpha ---------------------------------------------------------

/// Finds for each pixel the least opaque paint that, laid over the key colour,
/// gives the pixel again. So antialiased lines on white paper come out as clean
/// lines with no white fringe.
fn colour_to_alpha(pic: &mut Picture, v: &Values, _view: &View) {
    let key = v.color("color");
    let clear = v.f("clear");
    let solid = v.f("solid").max(clear + 1.0 / 255.0);
    each_colour(pic, |p| {
        let c = straight(p);
        let mut need = 0.0f32;
        for (&x, &k) in c.iter().zip(&key).take(3) {
            let far = if x > k { (x - k) / (1.0 - k) } else { (k - x) / k.max(1e-6) };
            need = need.max(far.min(1.0));
        }
        let a = ((need - clear) / (solid - clear)).clamp(0.0, 1.0);
        if a <= 0.0 {
            return 0;
        }
        // More opaque than needed keeps the look over the key colour. Less
        // opaque (cleaning up) keeps the pure paint.
        let by = 1.0 / a.max(need).max(1e-6);
        let paint = |i: usize| key[i] + (c[i] - key[i]) * by;
        premultiply([paint(0), paint(1), paint(2), c[3] * a])
    });
}

// ---- Auto adjust -------------------------------------------------------------

/// How often each value appears in red, green and blue, weighted by alpha.
type Histogram = [[u64; 256]; 3];

fn histogram(px: &[u32]) -> Histogram {
    let empty = || [[0u64; 256]; 3];
    px.par_chunks(1 << 16)
        .map(|part| {
            let mut h = empty();
            for &p in part {
                let a = p >> 24;
                if a == 0 {
                    continue;
                }
                for (i, shift) in [16, 8, 0].into_iter().enumerate() {
                    let c = (((p >> shift) & 255) * 255 + a / 2) / a;
                    h[i][c.min(255) as usize] += u64::from(a);
                }
            }
            h
        })
        .reduce(empty, |mut a, b| {
            for (a, b) in a.iter_mut().flatten().zip(b.iter().flatten()) {
                *a += b;
            }
            a
        })
}

/// The darkest and brightest value (0..1) after leaving out the `clip` part of
/// the pixels at each end.
fn ends(h: &[u64; 256], clip: f64) -> (f32, f32) {
    let skip = (h.iter().sum::<u64>() as f64 * clip) as u64;
    let passes = |seen: &mut u64, n: u64| {
        *seen += n;
        *seen > skip
    };
    let (mut low, mut high) = (0, 0);
    let lo = (0..256).find(|&i| passes(&mut low, h[i])).unwrap_or(0);
    let hi = (0..256).rev().find(|&i| passes(&mut high, h[i])).unwrap_or(255);
    (lo as f32 / 255.0, hi as f32 / 255.0)
}

fn stretch(lo: f32, hi: f32, x: f32) -> f32 {
    // Flat art has no contrast to find. Stretching it would only blow it apart.
    if hi - lo < 8.0 / 255.0 { x } else { ((x - lo) / (hi - lo)).clamp(0.0, 1.0) }
}

/// The factors that turn the light in the picture neutral. Bright values count
/// much more than dark ones (a sixth-power mean), because they show the colour
/// of the light best.
fn neutral_gains(h: &Histogram, clip: f64) -> [f32; 3] {
    let mean: [f64; 3] = std::array::from_fn(|c| {
        let (lo, hi) = ends(&h[c], clip);
        let (mut sum, mut n) = (0.0, 0.0);
        for (i, &count) in h[c].iter().enumerate() {
            let x = (i as f64 / 255.0).clamp(f64::from(lo), f64::from(hi));
            sum += x.powi(6) * count as f64;
            n += count as f64;
        }
        (sum / f64::max(n, 1.0)).powf(1.0 / 6.0)
    });
    if mean.iter().any(|&m| m < 0.02) {
        // A channel is missing altogether: there is nothing to balance.
        return [1.0; 3];
    }
    let grey = (mean[0] + mean[1] + mean[2]) / 3.0;
    let g = mean.map(|m| (grey / m).clamp(0.5, 2.0) as f32);
    let keep = 1.0 / luma(g[0], g[1], g[2]);
    g.map(|g| g * keep)
}

fn auto_adjust(pic: &mut Picture, v: &Values, _view: &View) {
    let amount = v.f("amount");
    if amount <= 0.0 {
        return;
    }
    let h = histogram(pic.px);
    let clip = v.num("clip") / 100.0;
    let tables: [Vec<f32>; 3] = {
        let table = |f: &dyn Fn(f32) -> f32| -> Vec<f32> {
            (0..256).map(|i| i as f32 / 255.0).map(|x| mix(x, f(x), amount)).collect()
        };
        match v.choice("mode") {
            0 => {
                // One stretch for all three keeps the hues.
                let all: [u64; 256] = std::array::from_fn(|i| h[0][i] + h[1][i] + h[2][i]);
                let (lo, hi) = ends(&all, clip);
                std::array::from_fn(|_| table(&|x| stretch(lo, hi, x)))
            }
            1 => std::array::from_fn(|c| {
                let (lo, hi) = ends(&h[c], clip);
                table(&|x| stretch(lo, hi, x))
            }),
            _ => {
                let g = neutral_gains(&h, clip);
                std::array::from_fn(|c| table(&|x| (x * g[c]).min(1.0)))
            }
        }
    };
    through_tables(pic, &tables);
}

// ---- Selective colour --------------------------------------------------------

/// Hue in degrees, then the largest and the smallest channel.
#[inline]
fn hue_of(r: f32, g: f32, b: f32) -> (f32, f32, f32) {
    let (max, min) = (r.max(g).max(b), r.min(g).min(b));
    let d = max - min;
    if d <= 0.0 {
        return (0.0, max, min);
    }
    let h = if max == r {
        (g - b) / d
    } else if max == g {
        (b - r) / d + 2.0
    } else {
        (r - g) / d + 4.0
    };
    let h = h * 60.0;
    (if h < 0.0 { h + 360.0 } else { h }, max, min)
}

#[inline]
fn from_hue(h: f32, max: f32, min: f32) -> [f32; 3] {
    let channel = |n: f32| {
        // `h` is in 0..360, so one step brings `k` back into 0..6.
        let k = n + h / 60.0;
        let k = if k >= 6.0 { k - 6.0 } else { k };
        max - (max - min) * k.min(4.0 - k).clamp(0.0, 1.0)
    };
    [channel(5.0), channel(3.0), channel(1.0)]
}

fn hue_range(pic: &mut Picture, v: &Values, _view: &View) {
    let (centre, range) = (v.f("hue"), v.f("range"));
    let shift = v.f("shift");
    let saturation = v.f("saturation") / 100.0;
    let brightness = v.f("brightness") / 100.0;
    let isolate = v.flag("isolate");
    if shift == 0.0 && saturation == 0.0 && brightness == 0.0 && !isolate {
        return;
    }
    // The soft border lies half inside and half outside the range, and closes
    // when the range covers the whole circle.
    let spread = range.min(180.0 - range).max(0.0) * v.f("softness");
    each_colour(pic, |p| {
        let [r, g, b, a] = straight(p);
        let (h, max, min) = hue_of(r, g, b);
        let apart = (h - centre).abs();
        let away = apart.min(360.0 - apart).abs();
        // Greys have no hue, however it was computed.
        let w = (1.0 - smoothstep(range - spread, range + spread + 1e-3, away))
            * smoothstep(0.02, 0.12, max - min);
        let mut c = [r, g, b];
        if w > 0.0 {
            // The hue turns part of the way at the border, so no grey seam appears.
            let turned = h + shift * w;
            let turned = turned - 360.0 * f32::from((turned >= 360.0) as i8 - (turned < 0.0) as i8);
            c = from_hue(turned, max, min);
            c = saturate(c, 1.0 + saturation * w);
            let lift = brightness * w;
            c = c.map(|x| if lift > 0.0 { x + (1.0 - x) * lift } else { x * (1.0 + lift) });
        }
        if isolate {
            let grey = luma(r, g, b);
            c = c.map(|x| mix(grey, x, w));
        }
        premultiply([c[0], c[1], c[2], a])
    });
}

// ---- Shadows and highlights ----------------------------------------------------

/// The spread of the neighbourhood in pixels and the size of the cells it is
/// measured in. Large neighbourhoods need no fine grid.
fn shadows_scale(v: &Values, view: &View) -> (f32, usize) {
    let sigma = (0.5 * view.px(v.num("radius"))).clamp(0.0, 4000.0);
    let sigma = if sigma.is_finite() { sigma } else { 0.0 };
    (sigma, ((sigma / 4.0) as usize).clamp(1, 256))
}

fn shadows_reach(v: &Values, view: &View) -> crate::Reach {
    let (sigma, cell) = shadows_scale(v, view);
    crate::Reach::Pixels(6.0 * sigma + 2.0 * cell as f32 + 4.0)
}

/// The brightness of the surroundings of each pixel, as a line `a * own + b` in
/// a coarse grid. This is a guided filter: flat areas give the mean, strong
/// edges follow the pixel itself, so no halos grow along the outlines.
struct Surroundings {
    /// Sums of `a * w`, `b * w` and `w`.
    line: Field<Rgba>,
    cell: usize,
    /// Where the grid starts, in pixels. It is fixed to the stage.
    off: [usize; 2],
    pad: usize,
}

impl Surroundings {
    fn new(pic: &Picture, v: &Values, view: &View) -> Surroundings {
        let (sigma, cell) = shadows_scale(v, view);
        let spread = sigma / cell as f32;
        let pad = (3.0 * spread).ceil() as usize + 2;
        let origin = view.pixel(0.0, 0.0);
        let off = [origin.0, origin.1].map(|o| (o.floor() as i64).rem_euclid(cell as i64) as usize);
        // Cell `i` starts at pixel `off + (i - 1 - pad) * cell`.
        let gw = pic.w.div_ceil(cell) + 2 + 2 * pad;
        let gh = pic.h.div_ceil(cell) + 2 + 2 * pad;
        let start = |i: usize, off: usize| off as i64 + (i as i64 - 1 - pad as i64) * cell as i64;
        let (px, w, h) = (&*pic.px, pic.w, pic.h);
        let span = |from: i64, n: usize| {
            let lo = from.clamp(0, n as i64) as usize;
            let hi = (from + cell as i64).clamp(0, n as i64) as usize;
            lo..hi
        };
        let mut sums: Field<Rgba> = Field::from_fn(gw, gh, |cx, cy| {
            let mut s = [0.0f32; 4];
            let xs = span(start(cx, off[0]), w);
            for y in span(start(cy, off[1]), h) {
                for &p in &px[y * w + xs.start..y * w + xs.end] {
                    if p >> 24 != 0 {
                        let [r, g, b, a] = straight(p);
                        let l = luma(r, g, b);
                        s[0] += a;
                        s[1] += a * l;
                        s[2] += a * l * l;
                    }
                }
            }
            let k = 1.0 / (cell * cell) as f32;
            s.map(|v| v * k)
        });
        sums.blur(spread, Edge::Transparent);
        // Differences of brightness well above this count as edges.
        const EDGE: f32 = 0.003;
        let mut line = Field::from_fn(gw, gh, |x, y| {
            let [n, l, ll, _] = sums.data[y * gw + x];
            if n <= 1e-7 {
                return [0.0; 4];
            }
            let mean = l / n;
            let var = (ll / n - mean * mean).max(0.0);
            let a = var / (var + EDGE);
            [a * n, (mean - a * mean) * n, n, 0.0]
        });
        line.blur(spread, Edge::Transparent);
        Surroundings { line, cell, off, pad }
    }

    /// Where pixel `i` lies in the grid: the cell before it and how far on.
    #[inline]
    fn place(&self, i: usize, axis: usize, cells: usize) -> (usize, f32) {
        let u = (i as f32 + 0.5 - self.off[axis] as f32) / self.cell as f32 + 0.5 + self.pad as f32;
        let u = u.clamp(0.0, (cells - 1) as f32);
        let at = (u as usize).min(cells - 2);
        (at, u - at as f32)
    }

    /// The grid read between its rows for one row of the picture, so that each
    /// pixel only has to read along it.
    fn row(&self, y: usize) -> Vec<Rgba> {
        let (j, t) = self.place(y, 1, self.line.h);
        let below = self.line.row(j + 1);
        self.line.row(j).iter().zip(below).map(|(&a, &b)| mix4(a, b, t)).collect()
    }

    /// The brightness around pixel `x` of that row, which is `own` itself.
    #[inline]
    fn at(&self, line: &[Rgba], x: usize, own: f32) -> f32 {
        let (i, t) = self.place(x, 0, line.len());
        let [a, b, n, _] = mix4(line[i], line[i + 1], t);
        if n <= 1e-7 { own } else { ((a * own + b) / n).clamp(0.0, 1.0) }
    }
}

/// The new brightness for every brightness of a pixel and of its surroundings,
/// so that the powers are not computed two million times.
struct Tones(Vec<f32>);

const BASES: usize = 65;
const LEVELS: usize = 513;

impl Tones {
    fn new(shadows: f32, highlights: f32) -> Tones {
        let mut t = vec![0.0; BASES * LEVELS];
        for (i, line) in t.chunks_exact_mut(LEVELS).enumerate() {
            let base = i as f32 / (BASES - 1) as f32;
            let open = (-1.8 * shadows * (1.0 - base) * (1.0 - base)).exp2();
            let calm = (-1.8 * highlights * base * base).exp2();
            for (j, v) in line.iter_mut().enumerate() {
                let l = j as f32 / (LEVELS - 1) as f32;
                *v = 1.0 - (1.0 - l.powf(open)).max(0.0).powf(calm);
            }
        }
        Tones(t)
    }

    #[inline]
    fn at(&self, base: f32, l: f32) -> f32 {
        let at = base.clamp(0.0, 1.0) * (BASES - 1) as f32;
        let i = (at as usize).min(BASES - 2);
        let line = |i: usize| lookup(&self.0[i * LEVELS..(i + 1) * LEVELS], l);
        mix(line(i), line(i + 1), at - i as f32)
    }
}

/// Positive shadows open the dark areas, positive highlights calm the bright
/// ones. Both bend the tones with a power curve chosen by the surroundings, so
/// black stays black, white stays white and local contrast survives.
fn shadows_highlights(pic: &mut Picture, v: &Values, view: &View) {
    let shadows = v.f("shadows") / 100.0;
    let highlights = v.f("highlights") / 100.0;
    let saturation = v.f("saturation") / 100.0;
    if shadows == 0.0 && highlights == 0.0 && saturation == 0.0 {
        return;
    }
    let around = (shadows != 0.0 || highlights != 0.0)
        .then(|| (Surroundings::new(pic, v, view), Tones::new(shadows, highlights)));
    let width = pic.w;
    rows(pic.px, width, |y, row| {
        let line = around.as_ref().map(|(a, _)| a.row(y));
        // Flat paint in flat surroundings repeats the last answer.
        let (mut was, mut now) = ((0, u32::MAX), 0);
        for (x, p) in row.iter_mut().enumerate().filter(|(_, p)| **p >> 24 != 0) {
            let [r, g, b, a] = straight(*p);
            let l = luma(r, g, b).clamp(0.0, 1.0);
            let base = match (&around, &line) {
                (Some((around, _)), Some(line)) => around.at(line, x, l),
                _ => l,
            };
            let key = (*p, (base * 2047.0) as u32);
            if key != was {
                was = key;
                let mut c = [r, g, b];
                if let Some((_, tones)) = &around {
                    c = retone(c, l, tones.at(base, l));
                }
                if saturation != 0.0 {
                    c = saturate(c, 1.0 + saturation);
                }
                now = premultiply([c[0], c[1], c[2], a]);
            }
            *p = now;
        }
    });
}

/// Moves a colour of brightness `l` to brightness `t`. Scaling keeps the hue.
/// Where that would leave the range, the colour fades towards grey instead.
#[inline]
fn retone(c: [f32; 3], l: f32, t: f32) -> [f32; 3] {
    if t == l {
        return c;
    }
    let mut k = if l > 1e-4 { (t / l).min(8.0) } else { 1.0 };
    for v in c {
        if v > l + 1e-6 {
            k = k.min((1.0 - t).max(0.0) / (v - l));
        }
    }
    c.map(|v| (t + (v - l) * k).clamp(0.0, 1.0))
}

// ---- Black and white ---------------------------------------------------------

fn black_white(pic: &mut Picture, v: &Values, _view: &View) {
    let weight = ["red", "green", "blue"].map(|k| v.f(k) / 100.0);
    let tint = v.color("tint");
    let amount = v.f("tintAmount");
    let tone = luma(tint[0], tint[1], tint[2]);
    let hue = [tint[0] - tone, tint[1] - tone, tint[2] - tone];
    each_colour(pic, |p| {
        let [r, g, b, a] = straight(p);
        let grey = (r * weight[0] + g * weight[1] + b * weight[2]).clamp(0.0, 1.0);
        // The tint is strongest in the midtones and leaves black and white
        // alone. It does not change the brightness.
        let mut k = amount * 4.0 * grey * (1.0 - grey);
        for d in hue {
            if d > 1e-6 {
                k = k.min((1.0 - grey) / d);
            } else if d < -1e-6 {
                k = k.min(grey / -d);
            }
        }
        premultiply([grey + hue[0] * k, grey + hue[1] * k, grey + hue[2] * k, a])
    });
}

// ---- Exposure and vibrance ---------------------------------------------------

fn to_linear(v: f32) -> f32 {
    if v <= 0.04045 { v / 12.92 } else { ((v + 0.055) / 1.055).powf(2.4) }
}

fn from_linear(v: f32) -> f32 {
    if v <= 0.003_130_8 { v * 12.92 } else { 1.055 * v.powf(1.0 / 2.4) - 0.055 }
}

/// Exposure and offset work on linear light, as a camera does. Gamma and
/// vibrance work on the values as seen.
fn exposure(pic: &mut Picture, v: &Values, _view: &View) {
    let (stops, offset, gamma) = (v.f("stops"), v.f("offset"), v.f("gamma"));
    let vibrance = v.f("vibrance") / 100.0;
    let tones = stops != 0.0 || offset != 0.0 || gamma != 1.0;
    if !tones && vibrance == 0.0 {
        return;
    }
    let gain = stops.exp2();
    let table: Vec<f32> = (0..=1024)
        .map(|i| {
            let x = i as f32 / 1024.0;
            if !tones {
                return x;
            }
            let light = (to_linear(x) * gain + offset).clamp(0.0, 1.0);
            from_linear(light).clamp(0.0, 1.0).powf(1.0 / gamma)
        })
        .collect();
    each_colour(pic, |p| {
        let [r, g, b, a] = straight(p);
        let mut c = [r, g, b].map(|x| lookup(&table, x));
        if vibrance != 0.0 {
            let max = c[0].max(c[1]).max(c[2]);
            let min = c[0].min(c[1]).min(c[2]);
            let have = if max > 0.0 { (max - min) / max } else { 0.0 };
            // Weak colours gain the most, strong ones are spared.
            let room = if vibrance > 0.0 { 1.0 - have } else { 1.0 - 0.5 * have };
            c = saturate(c, 1.0 + vibrance * room);
        }
        premultiply([c[0], c[1], c[2], a])
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::apply;
    use crate::picture::unpack;

    fn run_in(id: &str, set: &[(&str, f64)], px: &mut [u32], w: usize, view: &View) {
        let fx = EFFECTS.iter().find(|f| f.id == id).unwrap();
        let mut values = vec![f64::NAN; fx.params.len()];
        for (key, value) in set {
            values[fx.params.iter().position(|p| p.key == *key).unwrap()] = *value;
        }
        let h = px.len() / w;
        apply(fx, &mut Picture { px, w, h }, &Values::new(fx, &values), view);
    }

    fn run(id: &str, set: &[(&str, f64)], px: &mut [u32], w: usize) {
        let view = View::centred(w, px.len() / w);
        run_in(id, set, px, w, &view);
    }

    /// Gradients of all kinds, with all strengths of alpha.
    fn swatches() -> Vec<u32> {
        (0..64 * 48)
            .map(|i| {
                let (x, y) = ((i % 64) as f32 / 63.0, (i / 64) as f32 / 47.0);
                premultiply([x, y, 1.0 - x * y, (x * 3.0 + y).fract()])
            })
            .collect()
    }

    #[test]
    fn neutral_settings_change_nothing() {
        let cases: [(&str, &[(&str, f64)]); 4] = [
            ("autoAdjust", &[("amount", 0.0)]),
            ("hueRange", &[("shift", 0.0)]),
            ("shadowsHighlights", &[("shadows", 0.0), ("saturation", 0.0)]),
            ("exposure", &[("stops", 0.0)]),
        ];
        for (id, set) in cases {
            let mut px = swatches();
            run(id, set, &mut px, 64);
            assert_eq!(px, swatches(), "{id}");
        }
    }

    #[test]
    fn defaults_are_visible_and_keep_clear_pixels_clear() {
        for fx in EFFECTS {
            // Weak contrast, so that there is something for Auto Adjust to find.
            let mut px: Vec<u32> = swatches()
                .into_iter()
                .map(|p| {
                    let [r, g, b, a] = straight(p);
                    let [r, g, b] = [r, g, b].map(|v| 0.2 + 0.6 * v);
                    premultiply([r, g, b, a])
                })
                .collect();
            px[0] = 0;
            let mut after = px.clone();
            run(fx.id, &[], &mut after, 64);
            assert!(after.iter().zip(&px).filter(|(a, b)| a != b).count() > 60, "{}", fx.id);
            assert_eq!(after[0], 0, "{}", fx.id);
        }
    }

    #[test]
    fn results_are_valid_colour() {
        for fx in EFFECTS {
            for mode in 0..3 {
                let set: &[(&str, f64)] = match fx.id {
                    "autoAdjust" => &[("mode", f64::from(mode))],
                    "shadowsHighlights" => &[("shadows", 100.0), ("highlights", 100.0)],
                    "exposure" => &[("stops", 3.0), ("vibrance", 100.0)],
                    _ => &[],
                };
                let mut px = swatches();
                run(fx.id, set, &mut px, 64);
                for c in px {
                    let [r, g, b, a] = unpack(c);
                    assert!(r <= a && g <= a && b <= a, "{} {c:08x}", fx.id);
                }
            }
            for c in [0, 0xffff_ffff, 0x0101_0000] {
                let mut one = [c];
                run(fx.id, &[], &mut one, 1);
                assert!(one[0] >> 24 <= c >> 24, "{}", fx.id);
            }
        }
    }

    #[test]
    fn paint_over_the_key_colour_gives_the_picture_again() {
        let src: Vec<u32> = swatches().iter().map(|c| c | 0xff00_0000).collect();
        let mut px = src.clone();
        run("colourToAlpha", &[], &mut px, 64);
        for (out, was) in px.iter().zip(&src) {
            let [r, g, b, a] = unpack(*out);
            for (got, want) in [r, g, b].into_iter().zip(unpack(*was)) {
                assert!((got + 255.0 - a - want).abs() <= 1.5, "{out:08x} {was:08x}");
            }
        }
    }

    #[test]
    fn auto_contrast_and_white_balance_do_their_job() {
        let grey = |v: u32| 0xff00_0000 | (v * 0x01_0101);
        let mut px = vec![grey(60), grey(100), grey(180)];
        run("autoAdjust", &[("clip", 0.0)], &mut px, 3);
        assert_eq!((px[0], px[2]), (grey(0), grey(255)));
        // A grey ramp under orange light.
        let mut px: Vec<u32> =
            (1..200).map(|v| 0xff00_0000 | (v * 5 / 4) << 16 | v << 8 | (v * 3 / 4)).collect();
        run("autoAdjust", &[("mode", 2.0)], &mut px, 199);
        let [r, g, b, _] = unpack(px[150]);
        assert!((r - g).abs() < 4.0 && (b - g).abs() < 4.0, "{r} {g} {b}");
    }

    #[test]
    fn only_the_chosen_hues_change() {
        let mut px = vec![0xffff_0000, 0xff00_00ff, 0xff80_8080];
        run("hueRange", &[("shift", 120.0)], &mut px, 3);
        assert_eq!(px, [0xff00_ff00, 0xff00_00ff, 0xff80_8080]);
    }

    #[test]
    fn shadows_open_and_the_grid_stays_on_the_stage() {
        let (w, h) = (160, 120);
        let art: Vec<u32> =
            (0..w * h).map(|i| if (i % w) < 80 { 0xff20_2830 } else { 0xffd0_c8c0 }).collect();
        let mut small = art.clone();
        run("shadowsHighlights", &[("shadows", 60.0)], &mut small, w);
        assert!(unpack(small[60 * w + 20])[1] > 60.0);
        // No halo: each side stays flat up to the edge.
        assert!((unpack(small[60 * w + 79])[1] - unpack(small[60 * w + 20])[1]).abs() < 8.0);
        let mut big: Vec<u32> =
            (0..4 * w * h).map(|i| art[i / (4 * w) * w + i % (2 * w) / 2]).collect();
        let twice = View {
            ppu: 2.0,
            to_pixel: [2.0, 0.0, 0.0, 2.0, w as f64, h as f64],
            ..View::centred(w, h)
        };
        run_in("shadowsHighlights", &[("shadows", 60.0)], &mut big, 2 * w, &twice);
        for x in [10, 70, 79, 81, 150] {
            let (a, b) = (unpack(small[60 * w + x]), unpack(big[120 * 2 * w + 2 * x]));
            assert!((0..3).all(|k| (a[k] - b[k]).abs() < 4.0), "{x}: {a:?} {b:?}");
        }
    }

    #[test]
    fn a_stop_doubles_the_light() {
        let mut px = [0xff80_8080];
        run("exposure", &[("stops", 1.0)], &mut px, 1);
        let got = to_linear(unpack(px[0])[0] / 255.0);
        assert!((got - 2.0 * to_linear(128.0 / 255.0)).abs() < 0.01, "{got}");
    }
}
