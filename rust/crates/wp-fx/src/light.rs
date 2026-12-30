//! Light, shade and relief.

use rayon::prelude::*;

use crate::catalog::{Fx, Group, Reach, Values, WHITE, choice, col, everywhere, flag, never, num};
use crate::noise::perlin;
use crate::picture::{
    BLENDS, Blend, Edge, Field, Picture, Plane, Rgba, View, luma, pack, rows, smoothstep, unpack,
};

pub const EFFECTS: &[Fx] = &[
    Fx {
        kind: 61,
        id: "lightRays",
        name: "Light Rays",
        group: Group::Light,
        tip: "Beams from a light through bright areas or around the art.",
        words: "god rays sun shafts volumetric tyndall",
        params: &[
            num("centerX", "Light X", -8000., 8000., 0, 0.),
            num("centerY", "Light Y", -8000., 8000., 0, -400.),
            num("length", "Length", 0., 1., 2, 0.5),
            num("threshold", "Threshold", 0., 1., 2, 0.5),
            num("intensity", "Intensity", 0., 4., 2, 1.),
            num("softness", "Softness", 0., 1., 2, 0.3),
            col("color", "Colour", 0xffff_f0d0),
            choice("source", "Light from", &["Bright areas", "The art's shape"], 0),
            num("shimmer", "Shimmer", 0., 1., 2, 0.),
            num("speed", "Shimmer speed", 0., 10., 2, 1.),
            flag("only", "Rays only", false),
        ],
        reach: everywhere,
        moves: shimmers,
        apply: Some(light_rays),
    },
    Fx {
        kind: 62,
        id: "starGlow",
        name: "Star Glow",
        group: Group::Light,
        tip: "Crossed streaks on the brightest points.",
        words: "cross filter sparkle glint anamorphic",
        params: &[
            num("threshold", "Threshold", 0., 1., 2, 0.8),
            num("length", "Length", 0., 1000., 0, 80.),
            num("points", "Points", 2., 12., 0, 4.),
            num("angle", "Angle", -180., 180., 0, 45.),
            num("intensity", "Intensity", 0., 8., 2, 1.5),
            num("fringe", "Colour fringe", 0., 1., 2, 0.2),
            col("color", "Colour", WHITE),
        ],
        reach: everywhere,
        moves: never,
        apply: Some(star_glow),
    },
    Fx {
        kind: 63,
        id: "rimLight",
        name: "Rim Light",
        group: Group::Light,
        tip: "A lit or shaded edge on the side of a light.",
        words: "edge backlight kage highlight",
        params: &[
            num("angle", "Light direction", -180., 180., 0, -60.),
            num("width", "Width", 0., 300., 1, 12.),
            num("softness", "Softness", 0., 1., 2, 0.3),
            num("intensity", "Intensity", 0., 1., 2, 0.9),
            col("color", "Colour", 0xffff_f4dc),
            choice("blend", "Blend", BLENDS, 2),
            flag("around", "All around", false),
        ],
        reach: rim_reach,
        moves: never,
        apply: Some(rim_light),
    },
    Fx {
        kind: 64,
        id: "innerShadow",
        name: "Inner Shadow and Glow",
        group: Group::Light,
        tip: "Shade or light from the outline inwards.",
        words: "inside contact",
        params: &[
            num("offsetX", "Offset X", -200., 200., 1, 6.),
            num("offsetY", "Offset Y", -200., 200., 1, 6.),
            num("radius", "Softness", 0., 200., 1, 10.),
            num("spread", "Spread", 0., 1., 2, 0.),
            col("color", "Colour", 0xa000_0000),
            choice("blend", "Blend", BLENDS, 0),
        ],
        reach: inner_reach,
        moves: never,
        apply: Some(inner_shadow),
    },
    Fx {
        kind: 65,
        id: "inflate",
        name: "Inflate",
        group: Group::Light,
        tip: "Makes flat art look round, with light and shine.",
        words: "bevel emboss puffy balloon 3d",
        params: &[
            num("height", "Height", 0., 400., 0, 40.),
            num("smoothness", "Smoothness", 0., 1., 2, 0.4),
            num("angle", "Light direction", -180., 180., 0, -45.),
            num("elevation", "Light height", 0., 90., 0, 45.),
            num("shadow", "Shadow", 0., 1., 2, 0.4),
            num("light", "Light", 0., 1., 2, 0.3),
            num("shine", "Shine", 0., 1., 2, 0.4),
            col("shadowColor", "Shadow colour", 0xff20_1850),
            col("lightColor", "Light colour", WHITE),
        ],
        reach: inflate_reach,
        moves: never,
        apply: Some(inflate),
    },
    Fx {
        kind: 66,
        id: "normalMap",
        name: "Normal Map",
        group: Group::Light,
        tip: "Surface directions as colours, for 3D and relighting.",
        words: "bump height 3d texture relight",
        params: &[
            choice("source", "Height from", &["Brightness", "The art's shape"], 0),
            num("height", "Height", 0., 100., 1, 10.),
            num("smooth", "Smoothing", 0., 100., 1, 2.),
            flag("flipY", "Flip green (DirectX)", false),
        ],
        reach: everywhere,
        moves: never,
        apply: Some(normal_map),
    },
    Fx {
        kind: 67,
        id: "celShade",
        name: "Cel Shading",
        group: Group::Light,
        tip: "One hard shadow from a light on rounded forms.",
        words: "anime toon kage two tone shadow",
        params: &[
            num("angle", "Light direction", -180., 180., 0, -50.),
            num("roundness", "Roundness", 1., 400., 0, 40.),
            num("amount", "Shadow size", 0., 1., 2, 0.5),
            num("softness", "Softness", 0., 1., 2, 0.05),
            col("shadowColor", "Shadow colour", 0xff9c_9cc8),
            num("strength", "Strength", 0., 1., 2, 0.8),
        ],
        reach: cel_reach,
        moves: never,
        apply: Some(cel_shade),
    },
];

// ---- Shared helpers ------------------------------------------------------------

/// Marks a place with no seed in the distance transform.
const FAR: f32 = 1e20;

/// Light effects are smooth, so large pictures are lit at a lower resolution.
/// This is the number of pixels along one side of a working pixel.
fn shrink(w: usize, h: usize) -> usize {
    (((w * h) as f64 / 600_000.0).sqrt().ceil() as usize).clamp(1, 4)
}

/// The mean of `f` over blocks of `k` by `k` pixels. Taking the mean after `f`
/// keeps small highlights, which shrinking the picture first would lose.
fn gather(pic: &Picture, k: usize, f: impl Fn(u32) -> Rgba + Sync) -> Field<Rgba> {
    let (px, w, h) = (&*pic.px, pic.w, pic.h);
    let share = 1.0 / (k * k) as f32;
    Field::from_fn(w.div_ceil(k), h.div_ceil(k), |x, y| {
        let mut sum = [0.0; 4];
        for yy in y * k..((y + 1) * k).min(h) {
            for &c in &px[yy * w + x * k..yy * w + ((x + 1) * k).min(w)] {
                let v = f(c);
                for i in 0..4 {
                    sum[i] += v[i] * share;
                }
            }
        }
        sum
    })
}

/// Rolls strong light off towards full, so it never ends in a flat patch with
/// a hard border.
#[inline]
fn knee(v: f32) -> f32 {
    if v <= 0.7 { v.max(0.0) } else { 1.0 - 0.3 * (-(v - 0.7) / 0.3).exp() }
}

/// Screens light (0..255) on a premultiplied pixel. Without `keep` the light
/// also shows on clear places.
#[inline]
fn shine_on(c: u32, l: [f32; 3], keep: bool) -> u32 {
    if l[0] < 0.25 && l[1] < 0.25 && l[2] < 0.25 {
        return c;
    }
    let mut p = unpack(c);
    let a = p[3];
    let full = if keep { a } else { 255.0 };
    for i in 0..3 {
        p[i] += l[i] * (full - p[i]).max(0.0) / 255.0;
    }
    if !keep {
        p[3] = a + l[0].max(l[1]).max(l[2]) * (255.0 - a) / 255.0;
    }
    pack(p)
}

/// Puts a light layer, made at `1/k` size, on the picture. `over` is how much
/// of it shows on top of opaque art; `only` drops the art.
fn add_light(pic: &mut Picture, light: &Field<Rgba>, k: usize, keep: bool, over: f32, only: bool) {
    let inv = 1.0 / k as f32;
    pic.each(|x, y, c| {
        let s = light.sample((x as f32 + 0.5) * inv, (y as f32 + 0.5) * inv, Edge::Clamp);
        let mut l = [s[0], s[1], s[2]].map(|v| 255.0 * knee(v / 255.0));
        if only {
            if keep {
                let a = (c >> 24) as f32 / 255.0;
                return pack([l[0] * a, l[1] * a, l[2] * a, a * 255.0]);
            }
            return pack([l[0], l[1], l[2], l[0].max(l[1]).max(l[2])]);
        }
        if over < 1.0 {
            let t = 1.0 - (1.0 - over) * (c >> 24) as f32 / 255.0;
            l = l.map(|v| v * t);
        }
        shine_on(c, l, keep)
    });
}

/// One line of the exact squared distance transform: the lower envelope of one
/// parabola for every seeded place.
fn envelope(f: &[f32], out: &mut [f32], v: &mut Vec<usize>, z: &mut Vec<f32>) {
    v.clear();
    z.clear();
    for (q, &fq) in f.iter().enumerate() {
        if fq >= FAR {
            continue;
        }
        let mut from = f32::NEG_INFINITY;
        while let Some(&p) = v.last() {
            let (qf, pf) = (q as f32, p as f32);
            from = ((fq - f[p]) + (qf - pf) * (qf + pf)) / (2.0 * (qf - pf));
            if from > z[z.len() - 1] {
                break;
            }
            v.pop();
            z.pop();
            from = f32::NEG_INFINITY;
        }
        v.push(q);
        z.push(from);
    }
    if v.is_empty() {
        out.fill(FAR);
        return;
    }
    let mut k = 0;
    for (q, o) in out.iter_mut().enumerate() {
        while k + 1 < v.len() && z[k + 1] <= q as f32 {
            k += 1;
        }
        let d = q as f32 - v[k] as f32;
        *o = d * d + f[v[k]];
    }
}

fn transform_lines(src: &Plane) -> Plane {
    let mut out = Plane::new(src.w, src.h);
    out.data.par_chunks_mut(src.w).enumerate().for_each_init(
        || (Vec::new(), Vec::new()),
        |(v, z), (y, row)| envelope(src.row(y), row, v, z),
    );
    out
}

/// Rows become columns, a band of lines at a time so that the memory caches
/// keep up.
fn transpose(p: &Plane) -> Plane {
    const BAND: usize = 32;
    let mut out = Plane::new(p.h, p.w);
    out.data.par_chunks_mut(BAND * p.h).enumerate().for_each(|(b, band)| {
        for x0 in (0..p.h).step_by(BAND) {
            for (y, line) in band.chunks_exact_mut(p.h).enumerate() {
                let x1 = (x0 + BAND).min(p.h);
                for (x, v) in line[x0..x1].iter_mut().enumerate() {
                    *v = p.data[(x0 + x) * p.w + b * BAND + y];
                }
            }
        }
    });
    out
}

/// The distance in pixels from each place to the clear area around the art.
/// Partly covered pixels give the edge its place between pixels, so bevels of
/// smooth art have no stairs. `FAR` or more where there is no clear pixel.
fn depth(alpha: &Plane) -> Plane {
    let seeds = Field::from_fn(alpha.w, alpha.h, |x, y| {
        let a = alpha.data[y * alpha.w + x];
        if a >= 0.999 { FAR } else { a * a }
    });
    let across = transform_lines(&seeds);
    let mut d = transpose(&transform_lines(&transpose(&across)));
    rows(&mut d.data, alpha.w, |_, row| {
        for v in row {
            *v = if *v >= FAR { 1e7 } else { (v.sqrt() - 0.5).max(0.0) };
        }
    });
    d
}

fn alpha_plane(pic: &Picture) -> Plane {
    pic.map(|c| (c >> 24) as f32 / 255.0)
}

/// The art raised like a cushion: a quarter circle of `radius` pixels from the
/// outline inwards, flat further in, smoothed to hide the creases where two
/// sides of a shape meet. Very smooth forms are built at half size, on a grid
/// that stays with the stage.
fn cushion(alpha: &Plane, radius: f32, sigma: f32, view: &View) -> Plane {
    let k = if sigma >= 6.0 { 2 } else { 1 };
    let origin = view.pixel(0.0, 0.0);
    let shift = [origin.0, origin.1].map(|v| (-(v.floor() as i64)).rem_euclid(k as i64) as usize);
    let small = (k > 1).then(|| {
        Field::from_fn(
            (alpha.w + shift[0]).div_ceil(k),
            (alpha.h + shift[1]).div_ceil(k),
            |x, y| {
                let mut sum = 0.0;
                for dy in 0..k {
                    for dx in 0..k {
                        let px = (x * k + dx) as i32 - shift[0] as i32;
                        let py = (y * k + dy) as i32 - shift[1] as i32;
                        sum += alpha.at(px, py, Edge::Clamp);
                    }
                }
                sum / (k * k) as f32
            },
        )
    });
    let shape = small.as_ref().unwrap_or(alpha);
    let radius = radius / k as f32;
    let mut h = depth(shape);
    rows(&mut h.data, shape.w, |_, row| {
        for v in row {
            let d = v.min(radius);
            *v = (d * (2.0 * radius - d)).max(0.0).sqrt() * k as f32;
        }
    });
    h.blur(sigma / k as f32, Edge::Clamp);
    if k == 1 {
        return h;
    }
    let inv = 1.0 / k as f32;
    Field::from_fn(alpha.w, alpha.h, |x, y| {
        let px = ((x + shift[0]) as f32 + 0.5) * inv;
        let py = ((y + shift[1]) as f32 + 0.5) * inv;
        h.sample(px, py, Edge::Clamp)
    })
}

/// Slope of a height field, to the right and down.
#[inline]
fn slope(h: &Plane, x: usize, y: usize) -> (f32, f32) {
    let (l, r) = (x.saturating_sub(1), (x + 1).min(h.w - 1));
    let (u, d) = (y.saturating_sub(1), (y + 1).min(h.h - 1));
    (
        0.5 * (h.data[y * h.w + r] - h.data[y * h.w + l]),
        0.5 * (h.data[d * h.w + x] - h.data[u * h.w + x]),
    )
}

#[inline]
fn unit3(v: [f32; 3]) -> [f32; 3] {
    let k = 1.0 / (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]).sqrt().max(1e-9);
    v.map(|c| c * k)
}

#[inline]
fn dot3(a: [f32; 3], b: [f32; 3]) -> f32 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}

/// A stage length in pixels, limited so that huge zooms stay affordable.
fn length(view: &View, stage: f64) -> f32 {
    view.px(stage).abs().min(20_000.0)
}

// ---- Light Rays ----------------------------------------------------------------

fn shimmers(v: &Values) -> bool {
    v.num("shimmer") > 0.0 && v.num("speed") > 0.0
}

fn light_rays(pic: &mut Picture, v: &Values, view: &View) {
    let (reach, intensity, only) = (v.f("length"), v.f("intensity"), v.flag("only"));
    let off = reach <= 0.0 || intensity <= 0.0;
    if off && !only {
        return;
    }
    let tint = v.color("color");
    let gain = if off { 0.0 } else { intensity * tint[3] * 1.4 };
    let threshold = v.f("threshold");
    let shape = v.choice("source") == 1;
    // Beams are soft, so they are made smaller than other light.
    let k = shrink(pic.w, pic.h) + usize::from(pic.w * pic.h > 600_000);
    let mut src = gather(pic, k, |c| {
        let p = unpack(c);
        let s = if shape {
            [p[3], p[3], p[3], 0.0]
        } else {
            let b = luma(p[0], p[1], p[2]) / 255.0;
            let pass = smoothstep(threshold - 0.08, threshold + 0.2, b);
            [p[0] * pass, p[1] * pass, p[2] * pass, 0.0]
        };
        [s[0] * tint[0], s[1] * tint[1], s[2] * tint[2], 0.0]
    });
    let soft = length(view, f64::from(v.f("softness")) * 14.0) / k as f32;
    src.blur(0.5 + soft * 0.5, Edge::Transparent);

    let (cx, cy) = view.pixel(v.num("centerX"), v.num("centerY"));
    let (cx, cy) = (cx / k as f32, cy / k as f32);
    // Three passes of seven samples give 343 steps along every ray. Each pass
    // scales towards the light, with weights that fade towards the far end.
    const N: i32 = 7;
    let shortest = (1.0 - reach).max(0.04);
    let step = shortest.powf(1.0 / 342.0);
    let fade = 0.08f32.powf(1.0 / 342.0);
    let mut out = Field::new(src.w, src.h);
    for pass in 0..3 {
        let each = N.pow(pass);
        let scales: [f32; 7] = std::array::from_fn(|i| step.powi(each * i as i32));
        let mut weights: [f32; 7] = std::array::from_fn(|i| fade.powi(each * i as i32));
        let total: f32 = weights.iter().sum();
        weights = weights.map(|w| w / total);
        rows(&mut out.data, src.w, |y, row| {
            let dy = y as f32 + 0.5 - cy;
            for (x, o) in row.iter_mut().enumerate() {
                let dx = x as f32 + 0.5 - cx;
                let mut sum = [0.0; 4];
                for (s, w) in scales.iter().zip(weights) {
                    let p = src.sample(cx + dx * s, cy + dy * s, Edge::Transparent);
                    for i in 0..4 {
                        sum[i] += p[i] * w;
                    }
                }
                *o = sum;
            }
        });
        std::mem::swap(&mut src, &mut out);
    }
    src.blur(0.4 + soft * 0.5, Edge::Clamp);

    let shimmer = v.f("shimmer");
    let time = view.seconds() * v.f("speed");
    let (stage, lx, ly) = (view.to_stage(), v.f("centerX"), v.f("centerY"));
    rows(&mut src.data, out.w, |y, row| {
        for (x, o) in row.iter_mut().enumerate() {
            let mut g = gain;
            if shimmer > 0.0 {
                let (sx, sy) = stage.map((x * k) as f32, (y * k) as f32);
                let (dx, dy) = (sx - lx, sy - ly);
                let far = dx.hypot(dy);
                if far > 1e-3 {
                    // Noise on a circle, so that the pattern has no seam. It
                    // fades near the light, where the beams would be too fine.
                    let (ux, uy) = (dx / far, dy / far);
                    let n = perlin(ux * 11.0, uy * 11.0, time * 0.7, 61)
                        + 0.5 * perlin(ux * 27.0, uy * 27.0, time * 1.1, 62);
                    g *= (1.0 + shimmer * 1.8 * n * (far / 80.0).min(1.0)).max(0.0);
                }
            }
            *o = o.map(|c| c * g);
        }
    });
    // Beams from the shape come from behind the art, so they cover it less.
    add_light(pic, &src, k, view.keep_alpha, if shape { 0.22 } else { 1.0 }, only);
}

// ---- Star Glow -----------------------------------------------------------------

/// One pass of a streak: `out(p)` is the sum of `src(p - offset)` over four
/// taps. All pixels share the offsets, so the bilinear weights are found once.
fn smear(src: &Field<Rgba>, out: &mut Field<Rgba>, taps: &[(f32, f32, Rgba); 4]) {
    let (w, h) = (src.w as isize, src.h as isize);
    // Highlights are few, so most lines have nothing to carry.
    let dark: Vec<bool> =
        src.data.chunks_exact(src.w).map(|l| l.iter().all(|c| c[0] + c[1] + c[2] < 1e-3)).collect();
    rows(&mut out.data, src.w, |y, row| {
        row.fill([0.0; 4]);
        for &(ox, oy, weight) in taps {
            let (ix, iy) = ((-ox).floor(), (-oy).floor());
            let (tx, ty) = (-ox - ix, -oy - iy);
            let (ix, iy) = (ix as isize, iy as isize);
            let sy = y as isize + iy;
            // Outside the picture there is no light.
            let (a, b) = ((-ix).clamp(0, w), (w - 1 - ix).clamp(0, w));
            if sy < 0 || sy + 1 >= h || a >= b || (dark[sy as usize] && dark[sy as usize + 1]) {
                continue;
            }
            let n = (b - a) as usize;
            let from = (a + ix) as usize;
            let top = &src.row(sy as usize)[from..from + n + 1];
            let below = &src.row(sy as usize + 1)[from..from + n + 1];
            let w4 = [(1.0 - tx) * (1.0 - ty), tx * (1.0 - ty), (1.0 - tx) * ty, tx * ty];
            let out = &mut row[a as usize..b as usize];
            for ((o, t), u) in out.iter_mut().zip(top.windows(2)).zip(below.windows(2)) {
                for i in 0..4 {
                    let v = t[0][i] * w4[0] + t[1][i] * w4[1] + u[0][i] * w4[2] + u[1][i] * w4[3];
                    o[i] += v * weight[i];
                }
            }
        }
    });
}

/// A star filter answers to points of light. Each bright place is measured
/// against its surroundings, so a lit wall or face does not turn into a blaze.
fn keep_points(src: &mut Field<Rgba>, around: f32) {
    let mut near = Field::new(src.w, src.h);
    rows(&mut near.data, src.w, |y, row| {
        for (n, s) in row.iter_mut().zip(src.row(y)) {
            *n = luma(s[0], s[1], s[2]);
        }
    });
    near.blur(around, Edge::Clamp);
    rows(&mut src.data, near.w, |y, row| {
        for (s, n) in row.iter_mut().zip(near.row(y)) {
            let own = luma(s[0], s[1], s[2]);
            let share = if own > 0.0 { ((own - 1.7 * n) / own).max(0.0) } else { 0.0 };
            *s = s.map(|c| c * share);
        }
    });
}

fn star_glow(pic: &mut Picture, v: &Values, view: &View) {
    let tint = v.color("color");
    let intensity = v.f("intensity") * tint[3];
    let long = length(view, v.num("length"));
    if intensity <= 0.0 || long < 0.5 {
        return;
    }
    let threshold = v.f("threshold");
    let k = shrink(pic.w, pic.h) + usize::from(pic.w * pic.h > 600_000);
    let mut src = gather(pic, k, |c| {
        let p = unpack(c);
        let b = luma(p[0], p[1], p[2]) / 255.0;
        let pass = smoothstep(threshold - 0.05, threshold + 0.1, b);
        [p[0] * pass * tint[0], p[1] * pass * tint[1], p[2] * pass * tint[2], 0.0]
    });
    keep_points(&mut src, length(view, 9.0) / k as f32);
    if src.data.iter().all(|c| c[0] + c[1] + c[2] <= 0.0) {
        return;
    }
    let long = long / k as f32;
    let fringe = v.f("fringe") * 0.6;
    // Red carries further than blue, so the ends of the streaks turn warm.
    let spread = [1.0 + fringe, 1.0, 1.0 - fringe, 1.0];
    let total = long * (1.0 + fringe);
    let mut passes = 1;
    while passes < 8 && ((1usize << (2 * passes)) - 1) < total.ceil() as usize {
        passes += 1;
    }
    let step = total / ((1usize << (2 * passes)) - 1) as f32;
    // Lengths are integrated along the streak against a reference width, so a
    // point of light gives the same streak at every zoom.
    let width = (length(view, 2.0 + 0.05 * v.num("length")) / k as f32).max(0.5);
    let arms = v.f("points").round().max(2.0) as usize;
    let first = view.angle(v.num("angle"));
    let mut sum = Field::<Rgba>::new(src.w, src.h);
    let mut a = Field::new(src.w, src.h);
    let mut b = Field::new(src.w, src.h);
    for arm in 0..arms {
        let (sin, cos) = (first + arm as f32 * std::f32::consts::TAU / arms as f32).sin_cos();
        let mut apart = step;
        for pass in 0..passes {
            let taps = std::array::from_fn(|i| {
                let d = apart * i as f32;
                let weight = spread.map(|s| (-4.5 * d / (long * s).max(1e-3)).exp());
                (cos * d, sin * d, weight)
            });
            if pass == 0 {
                smear(&src, &mut a, &taps);
            } else {
                smear(&a, &mut b, &taps);
                std::mem::swap(&mut a, &mut b);
            }
            apart *= 4.0;
        }
        rows(&mut sum.data, src.w, |y, row| {
            for (o, s) in row.iter_mut().zip(a.row(y)) {
                for i in 0..4 {
                    o[i] += s[i];
                }
            }
        });
    }
    let gain = intensity * step / width;
    rows(&mut sum.data, src.w, |_, row| {
        for o in row {
            *o = o.map(|c| c * gain);
        }
    });
    sum.blur(0.6, Edge::Clamp);
    add_light(pic, &sum, k, view.keep_alpha, 1.0, false);
}

// ---- Rim Light -----------------------------------------------------------------

fn rim_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(length(view, v.num("width")) * 2.3 + 8.0)
}

fn rim_light(pic: &mut Picture, v: &Values, view: &View) {
    let colour = v.color("color");
    let strength = v.f("intensity") * colour[3];
    let width = length(view, v.num("width"));
    if strength <= 0.0 || width <= 0.0 {
        return;
    }
    // A picture without any clear pixel has no outline to light.
    if pic.px.iter().all(|&c| c >> 24 == 255) {
        return;
    }
    let alpha = alpha_plane(pic);
    let mut rim = if v.flag("around") {
        let mut d = depth(&alpha);
        rows(&mut d.data, alpha.w, |_, row| {
            for v in row {
                *v = (width - *v + 0.5).clamp(0.0, 1.0);
            }
        });
        d
    } else {
        // A pixel is lit when something clear lies within `width` towards the
        // light. Checking the whole way also finds gaps narrower than that.
        let count = ((width / 1.5).ceil() as usize).clamp(1, 32);
        let apart = width / count as f32;
        let mut reads = alpha.clone();
        if apart > 1.6 {
            reads.blur((apart - 1.0) * 0.4, Edge::Clamp);
        }
        let (sin, cos) = view.angle(v.num("angle")).sin_cos();
        Field::from_fn(alpha.w, alpha.h, |x, y| {
            if alpha.data[y * alpha.w + x] <= 0.0 {
                return 0.0;
            }
            let (px, py) = (x as f32 + 0.5, y as f32 + 0.5);
            let mut least = 1.0f32;
            for i in (1..=count).rev() {
                let d = apart * i as f32;
                least = least.min(reads.sample(px + cos * d, py + sin * d, Edge::Clamp));
                if least <= 0.0 {
                    break;
                }
            }
            1.0 - least
        })
    };
    let sigma = v.f("softness") * width * 0.35;
    if sigma > 0.01 {
        // Blurred together with the coverage and divided by it again, so the
        // outline stays fully lit and only the inner side gets soft.
        let mut cover = alpha.clone();
        rows(&mut rim.data, alpha.w, |y, row| {
            for (r, a) in row.iter_mut().zip(alpha.row(y)) {
                *r *= a;
            }
        });
        rim.blur(sigma, Edge::Clamp);
        cover.blur(sigma, Edge::Clamp);
        rows(&mut rim.data, alpha.w, |y, row| {
            for (r, c) in row.iter_mut().zip(cover.row(y)) {
                *r = if *c > 1e-4 { (*r / c).min(1.0) } else { 0.0 };
            }
        });
    }
    let blend = Blend::from_index(v.choice("blend"));
    pic.each(|x, y, c| {
        let s = rim.data[y * rim.w + x] * strength;
        if c >> 24 == 0 || s < 0.002 {
            return c;
        }
        let over = [colour[0] * s, colour[1] * s, colour[2] * s, s].map(|v| v * 255.0);
        pack(blend.mix(unpack(c), over, true))
    });
}

// ---- Inner Shadow and Glow ------------------------------------------------------

fn inner_reach(v: &Values, view: &View) -> Reach {
    let stage = v.num("offsetX").abs() + v.num("offsetY").abs() + 2.0 * v.num("radius");
    Reach::Pixels(length(view, stage) + 6.0)
}

fn inner_shadow(pic: &mut Picture, v: &Values, view: &View) {
    let colour = v.color("color");
    let (ox, oy) = (v.num("offsetX"), v.num("offsetY"));
    let radius = length(view, v.num("radius"));
    let spread = v.f("spread");
    if colour[3] <= 0.0 || (ox == 0.0 && oy == 0.0 && radius <= 0.0) {
        return;
    }
    // The offset turns and grows with the view like any stage vector.
    let (a, b) = (view.pixel(ox, oy), view.pixel(0.0, 0.0));
    let (dx, dy) = (a.0 - b.0, a.1 - b.1);
    let alpha = alpha_plane(pic);
    let grow = spread * radius;
    let mut outside = if grow > 0.0 {
        let mut d = depth(&alpha);
        rows(&mut d.data, alpha.w, |y, row| {
            for (v, a) in row.iter_mut().zip(alpha.row(y)) {
                *v = (grow - *v + 0.5).clamp(0.0, 1.0).max(1.0 - a);
            }
        });
        d
    } else {
        Field::from_fn(alpha.w, alpha.h, |x, y| 1.0 - alpha.data[y * alpha.w + x])
    };
    outside.blur(radius * (1.0 - spread) * 0.5, Edge::Clamp);
    let blend = Blend::from_index(v.choice("blend"));
    pic.each(|x, y, c| {
        if c >> 24 == 0 {
            return c;
        }
        let m = outside.sample(x as f32 + 0.5 - dx, y as f32 + 0.5 - dy, Edge::Clamp);
        let s = m.clamp(0.0, 1.0) * colour[3];
        if s < 0.002 {
            return c;
        }
        let over = [colour[0] * s, colour[1] * s, colour[2] * s, s].map(|v| v * 255.0);
        pack(blend.mix(unpack(c), over, true))
    });
}

// ---- Inflate --------------------------------------------------------------------

fn inflate_sigma(v: &Values, view: &View) -> f32 {
    0.9 + v.f("smoothness") * length(view, v.num("height")) * 0.45
}

fn inflate_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(3.0 * inflate_sigma(v, view) + 6.0)
}

fn inflate(pic: &mut Picture, v: &Values, view: &View) {
    let radius = length(view, v.num("height"));
    let (shadow, light, shine) = (v.f("shadow"), v.f("light"), v.f("shine"));
    let (dark, bright) = (v.color("shadowColor"), v.color("lightColor"));
    if radius <= 0.0 || (shadow <= 0.0 && light <= 0.0 && shine <= 0.0) {
        return;
    }
    // A picture without any clear pixel has no outline and stays flat.
    if pic.px.iter().all(|&c| c >> 24 == 255) {
        return;
    }
    let height = cushion(&alpha_plane(pic), radius, inflate_sigma(v, view), view);
    let (sin, cos) = view.angle(v.num("angle")).sin_cos();
    let (es, ec) = v.f("elevation").to_radians().sin_cos();
    let towards = [cos * ec, sin * ec, es];
    let half = unit3([towards[0], towards[1], towards[2] + 1.0]);
    let gloss = |c: f32| {
        // c to the power 24.
        let c8 = c.max(0.0).powi(8);
        c8 * c8 * c8
    };
    let flat = gloss(half[2]);
    pic.each(|x, y, c| {
        if c >> 24 == 0 {
            return c;
        }
        let (sx, sy) = slope(&height, x, y);
        let n = unit3([-sx, -sy, 1.0]);
        // Measured against a flat surface, which keeps its own colour.
        let turn = dot3(n, towards) - es;
        let s = (-turn / es.max(0.5)).clamp(0.0, 1.0) * shadow * dark[3];
        let l = (turn / (1.0 - es).max(0.35)).clamp(0.0, 1.0) * light * bright[3];
        let g = ((gloss(dot3(n, half)) - flat) / (1.0 - flat).max(0.05)).clamp(0.0, 1.0)
            * shine
            * bright[3];
        let p = unpack(c);
        let a = p[3];
        let mut out = p;
        for i in 0..3 {
            let mut t = p[i] / a;
            t *= 1.0 + (dark[i] - 1.0) * s;
            t += (1.0 - t) * bright[i] * l;
            t += (1.0 - t) * bright[i] * g;
            out[i] = t * a;
        }
        pack(out)
    });
}

// ---- Normal Map ------------------------------------------------------------------

fn normal_map(pic: &mut Picture, v: &Values, view: &View) {
    let tall = length(view, v.num("height"));
    if tall <= 0.0 {
        return;
    }
    let smooth = length(view, v.num("smooth"));
    let alpha = alpha_plane(pic);
    let height = if v.choice("source") == 1 {
        cushion(&alpha, tall, smooth.max(0.9), view)
    } else {
        let mut h = pic.map(|c| {
            let p = unpack(c);
            luma(p[0], p[1], p[2]) / 255.0
        });
        // Divided by the coverage, so the outline of the art is no cliff.
        let mut cover = alpha.clone();
        let sigma = smooth.max(0.7);
        h.blur(sigma, Edge::Clamp);
        cover.blur(sigma, Edge::Clamp);
        rows(&mut h.data, alpha.w, |y, row| {
            for (h, c) in row.iter_mut().zip(cover.row(y)) {
                *h = if *c > 1e-3 { *h / c * tall } else { 0.0 };
            }
        });
        h
    };
    let up = if v.flag("flipY") { -1.0 } else { 1.0 };
    // The green channel points up on the stage, so turn the slope back with
    // the view.
    let (sin, cos) = view.angle(0.0).sin_cos();
    let keep = view.keep_alpha;
    pic.each(|x, y, c| {
        let a = if keep { (c >> 24) as f32 } else { 255.0 };
        if a <= 0.0 {
            return 0;
        }
        let (gx, gy) = slope(&height, x, y);
        let (gx, gy) = (gx * cos + gy * sin, gy * cos - gx * sin);
        let n = unit3([-gx, gy * up, 1.0]);
        let [r, g, b] = n.map(|v| (v * 0.5 + 0.5) * a);
        pack([r, g, b, a])
    });
}

// ---- Cel Shading -----------------------------------------------------------------

fn cel_sigma(v: &Values, view: &View) -> f32 {
    1.0 + length(view, v.num("roundness")) * 0.3
}

fn cel_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(3.0 * cel_sigma(v, view) + 6.0)
}

fn cel_shade(pic: &mut Picture, v: &Values, view: &View) {
    let shade = v.color("shadowColor");
    let strength = v.f("strength") * shade[3];
    let amount = v.f("amount");
    if strength <= 0.0 || amount <= 0.0 {
        return;
    }
    let radius = length(view, v.num("roundness")).max(0.5);
    let height = cushion(&alpha_plane(pic), radius, cel_sigma(v, view), view);
    let (sin, cos) = view.angle(v.num("angle")).sin_cos();
    // A fairly low light, so the form and not only the outline throws shade.
    let (es, ec) = 35f32.to_radians().sin_cos();
    let towards = [cos * ec, sin * ec, es];
    let lit = Field::from_fn(pic.w, pic.h, |x, y| {
        let (sx, sy) = slope(&height, x, y);
        dot3(unit3([-sx, -sy, 1.0]), towards)
    });
    // Half way, only the sides turned away are shaded. Flat areas fall into
    // shadow only near the top end, so most of the range shapes the forms.
    let edge = es - 0.12;
    let border = if amount < 0.5 {
        -1.0 + (edge + 1.0) * amount * 2.0
    } else if amount < 0.9 {
        edge + 0.11 * (amount - 0.5) / 0.4
    } else {
        es - 0.01 + (1.11 - es) * (amount - 0.9) * 10.0
    };
    let soft = v.f("softness") * 0.7;
    pic.each(|x, y, c| {
        if c >> 24 == 0 {
            return c;
        }
        // At least one pixel wide, however steep the form is here.
        let (gx, gy) = slope(&lit, x, y);
        let wide = gx.hypot(gy).max(soft).max(1e-4);
        let t = (0.5 + (border - lit.data[y * lit.w + x]) / wide).clamp(0.0, 1.0);
        let t = if soft > 0.05 { t * t * (3.0 - 2.0 * t) } else { t };
        let s = t * strength;
        if s <= 0.0 {
            return c;
        }
        let mut p = unpack(c);
        for i in 0..3 {
            p[i] *= 1.0 + (shade[i] - 1.0) * s;
        }
        pack(p)
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{ParamKind, apply};

    /// An effect of this file with its defaults, changed by `set`.
    fn run(id: &str, set: &[(&str, f64)], px: &mut [u32], w: usize, view: &View) {
        let fx = EFFECTS.iter().find(|f| f.id == id).unwrap();
        let values: Vec<f64> = fx
            .params
            .iter()
            .map(|p| {
                let given = set.iter().find(|s| s.0 == p.key).map(|s| s.1);
                given.unwrap_or(match p.kind {
                    ParamKind::Number { default, .. } => default,
                    ParamKind::Color(c) => f64::from(c),
                    ParamKind::Flag(b) => f64::from(u8::from(b)),
                    ParamKind::Choice(_, i) => f64::from(i),
                    _ => 0.0,
                })
            })
            .collect();
        let h = px.len() / w;
        apply(fx, &mut Picture { px, w, h }, &Values::new(fx, &values), view);
    }

    /// A smooth orange disc with a white spot, `scale` times 96 by 80.
    fn disc(scale: usize) -> Vec<u32> {
        let w = 96 * scale;
        (0..w * 80 * scale)
            .map(|i| {
                let x = ((i % w) as f32 + 0.5) / scale as f32 - 48.0;
                let y = ((i / w) as f32 + 0.5) / scale as f32 - 40.0;
                let a = (0.5 + (28.0 - x.hypot(y)) * scale as f32).clamp(0.0, 1.0);
                let spot = (x - 8.0).hypot(y + 8.0) < 4.0;
                let c = if spot { [255.0; 3] } else { [220.0, 120.0, 40.0] };
                pack([c[0] * a, c[1] * a, c[2] * a, 255.0 * a])
            })
            .collect()
    }

    const IDS: [&str; 7] =
        ["lightRays", "starGlow", "rimLight", "innerShadow", "inflate", "normalMap", "celShade"];

    #[test]
    fn neutral_settings_change_nothing() {
        let neutral: [(&str, &[(&str, f64)]); 13] = [
            ("lightRays", &[("intensity", 0.0)]),
            ("lightRays", &[("length", 0.0)]),
            ("starGlow", &[("intensity", 0.0)]),
            ("starGlow", &[("length", 0.0)]),
            ("rimLight", &[("intensity", 0.0)]),
            ("rimLight", &[("width", 0.0)]),
            ("innerShadow", &[("offsetX", 0.0), ("offsetY", 0.0), ("radius", 0.0)]),
            ("innerShadow", &[("color", 0.0)]),
            ("inflate", &[("height", 0.0)]),
            ("inflate", &[("shadow", 0.0), ("light", 0.0), ("shine", 0.0)]),
            ("normalMap", &[("height", 0.0)]),
            ("celShade", &[("strength", 0.0)]),
            ("celShade", &[("amount", 0.0)]),
        ];
        for (id, set) in neutral {
            let mut px = disc(1);
            run(id, set, &mut px, 96, &View::centred(96, 80));
            assert!(px == disc(1), "{id} {set:?}");
        }
    }

    #[test]
    fn defaults_show_on_art() {
        for id in IDS {
            let mut px = disc(1);
            let view = View { keep_alpha: true, ..View::centred(96, 80) };
            run(id, &[], &mut px, 96, &view);
            let changed = px.iter().zip(disc(1)).filter(|(a, b)| **a != *b).count();
            assert!(changed > 60, "{id}: {changed} pixels changed");
        }
    }

    #[test]
    fn colour_stays_within_alpha() {
        for id in IDS {
            for keep_alpha in [false, true] {
                let mut px = disc(1);
                let view = View { keep_alpha, ..View::centred(96, 80) };
                let set = [("intensity", 4.0), ("strength", 1.0), ("shimmer", 1.0)];
                run(id, &set, &mut px, 96, &view);
                for (c, before) in px.iter().zip(disc(1)) {
                    let [r, g, b, a] = unpack(*c);
                    assert!(r <= a && g <= a && b <= a, "{id} {c:08x}");
                    if keep_alpha {
                        assert_eq!(c >> 24, before >> 24, "{id} changed the shape");
                    }
                }
            }
        }
    }

    /// Lit at twice the size, the picture is the same but larger.
    #[test]
    fn double_scale_looks_the_same() {
        for id in IDS {
            let (mut small, mut big) = (disc(1), disc(2));
            let view = View { keep_alpha: true, ..View::centred(96, 80) };
            let to_pixel = [2.0, 0.0, 0.0, 2.0, 96.0, 80.0];
            run(id, &[], &mut small, 96, &view);
            run(id, &[], &mut big, 192, &View { ppu: 2.0, to_pixel, ..view });
            let mut off = 0.0;
            for (i, c) in small.iter().enumerate() {
                let (x, y) = (i % 96 * 2, i / 96 * 2);
                let four = [(0, 0), (1, 0), (0, 1), (1, 1)];
                for k in 0..4 {
                    let sum: f32 =
                        four.iter().map(|(a, b)| unpack(big[(y + b) * 192 + x + a])[k]).sum();
                    off += (unpack(*c)[k] - sum / 4.0).abs() / 4.0;
                }
            }
            off /= small.len() as f32;
            assert!(off < 3.0, "{id}: {off}");
        }
    }

    #[test]
    fn one_pixel_and_extremes_do_not_panic() {
        for id in IDS {
            for (w, h) in [(1, 1), (1, 9), (9, 1)] {
                let mut px = vec![0x8080_8080u32; w * h];
                let set = [("length", 1000.0), ("width", 300.0), ("height", 400.0)];
                run(id, &set, &mut px, w, &View { ppu: 64.0, ..View::centred(w, h) });
            }
        }
    }

    #[test]
    fn distance_is_exact() {
        let (w, h) = (23, 17);
        let clear = [(0usize, 0usize), (15, 4), (7, 16)];
        let mut alpha = Plane::new(w, h);
        alpha.data.fill(1.0);
        for (x, y) in clear {
            alpha.data[y * w + x] = 0.0;
        }
        let d = depth(&alpha);
        for y in 0..h {
            for x in 0..w {
                let near = clear
                    .iter()
                    .map(|c| (x as f32 - c.0 as f32).hypot(y as f32 - c.1 as f32))
                    .fold(f32::MAX, f32::min);
                assert!((d.data[y * w + x] - (near - 0.5).max(0.0)).abs() < 1e-3, "{x},{y}");
            }
        }
    }
}
