//! Effects that move pixels.

use std::f32::consts::{FRAC_2_PI, PI, TAU};

use rayon::prelude::*;

use crate::catalog::{
    CX, CY, Fx, Group, Reach, SEED, Values, choice, everywhere, flag, never, num,
};
use crate::noise::{fractal, hash2, hash3, unit};
use crate::picture::{Edge, Field, Picture, Rgba, View, pack, smoothstep, unpack};

pub const EFFECTS: &[Fx] = &[
    Fx {
        kind: 38,
        id: "wave",
        name: "Wave",
        group: Group::Distort,
        tip: "Straight waves over the picture, moving if wanted.",
        words: "waveform sine flag water",
        params: &[
            num("amplitude", "Height", 0., 500., 1, 12.),
            num("wavelength", "Length", 2., 2000., 0, 120.),
            choice("shape", "Shape", &["Sine", "Triangle", "Square"], 0),
            num("angle", "Direction", -180., 180., 0, 0.),
            num("phase", "Phase", -3600., 3600., 0, 0.),
            num("speed", "Waves per second", -10., 10., 2, 0.),
        ],
        reach: wave_reach,
        moves: speed_moves,
        apply: Some(wave),
    },
    Fx {
        kind: 39,
        id: "ripple",
        name: "Ripple",
        group: Group::Distort,
        tip: "Rings that spread from a centre.",
        words: "pond water drop circle",
        params: &[
            CX,
            CY,
            num("amplitude", "Height", 0., 500., 1, 8.),
            num("wavelength", "Length", 2., 2000., 0, 80.),
            num("radius", "Radius", 1., 8000., 0, 600.),
            num("phase", "Phase", -3600., 3600., 0, 0.),
            num("speed", "Rings per second", -10., 10., 2, 0.),
        ],
        reach: ripple_reach,
        moves: speed_moves,
        apply: Some(ripple),
    },
    Fx {
        kind: 40,
        id: "twirl",
        name: "Twirl",
        group: Group::Distort,
        tip: "Turns the middle more than the rim.",
        words: "spiral swirl vortex",
        params: &[
            CX,
            CY,
            num("radius", "Radius", 1., 8000., 0, 400.),
            num("angle", "Angle", -3600., 3600., 0, 90.),
        ],
        reach: twirl_reach,
        moves: never,
        apply: Some(twirl),
    },
    Fx {
        kind: 41,
        id: "pinch",
        name: "Pinch and Bulge",
        group: Group::Distort,
        tip: "Pulls towards a centre or pushes away from it.",
        words: "bloat warp",
        params: &[
            CX,
            CY,
            num("radius", "Radius", 1., 8000., 0, 400.),
            num("amount", "Amount (%)", -100., 100., 0, 50.),
        ],
        reach: pinch_reach,
        moves: never,
        apply: Some(pinch),
    },
    Fx {
        kind: 42,
        id: "sphere",
        name: "Sphere",
        group: Group::Distort,
        tip: "Wraps the art around a ball.",
        words: "spherize ball globe",
        params: &[
            CX,
            CY,
            num("radius", "Radius", 1., 8000., 0, 400.),
            num("amount", "Amount", 0., 1., 2, 1.),
            flag("cut", "Only the ball", false),
        ],
        reach: sphere_reach,
        moves: never,
        apply: Some(sphere),
    },
    Fx {
        kind: 43,
        id: "lensDistortion",
        name: "Fish-eye and Lens",
        group: Group::Distort,
        tip: "The curved lines of a wide lens, or their correction.",
        words: "fisheye barrel pincushion wide angle",
        params: &[
            CX,
            CY,
            num("amount", "Amount (%)", -100., 100., 0, 40.),
            num("radius", "Lens radius", 10., 8000., 0, 1000.),
            num("zoom", "Zoom (%)", 10., 400., 0, 100.),
        ],
        reach: lens_reach,
        moves: never,
        apply: Some(lens_distortion),
    },
    Fx {
        kind: 44,
        id: "polar",
        name: "Polar Coordinates",
        group: Group::Distort,
        tip: "Bends the picture into a ring, or a ring into a strip.",
        words: "circle planet tunnel",
        params: &[
            CX,
            CY,
            choice("mode", "Mode", &["Strip to ring", "Ring to strip"], 0),
            num("radius", "Radius", 1., 8000., 0, 540.),
            num("angle", "Start angle", -360., 360., 0, 0.),
        ],
        reach: everywhere,
        moves: never,
        apply: Some(polar),
    },
    Fx {
        kind: 45,
        id: "zigzag",
        name: "Zigzag",
        group: Group::Distort,
        tip: "Jagged rings around a centre.",
        words: "pond jagged",
        params: &[
            CX,
            CY,
            num("radius", "Radius", 1., 8000., 0, 400.),
            num("amount", "Amount", -100., 100., 0, 20.),
            num("ridges", "Ridges", 1., 60., 0, 6.),
            choice(
                "style",
                "Style",
                &["Around the centre", "Out from the centre", "Pond ripples"],
                0,
            ),
        ],
        reach: zigzag_reach,
        moves: never,
        apply: Some(zigzag),
    },
    Fx {
        kind: 46,
        id: "panorama",
        name: "Panorama",
        group: Group::Distort,
        tip: "Curves a wide background for a camera pan.",
        words: "cylinder pan wide background",
        params: &[
            CX,
            CY,
            num("amount", "Amount (%)", -100., 100., 0, 40.),
            num("width", "Width", 10., 16000., 0, 1920.),
            choice("axis", "Direction", &["Horizontal", "Vertical"], 0),
        ],
        reach: panorama_reach,
        moves: never,
        apply: Some(panorama),
    },
    Fx {
        kind: 47,
        id: "heatHaze",
        name: "Heat Haze",
        group: Group::Distort,
        tip: "Shimmering air, water or smoke that never repeats.",
        words: "turbulence turbulent displace underwater wobble",
        params: &[
            num("amount", "Amount", 0., 200., 1, 8.),
            num("scale", "Scale", 4., 1000., 0, 80.),
            num("detail", "Detail", 1., 6., 0, 2.),
            num("stretch", "Stretch", 0.1, 10., 1, 1.),
            num("rise", "Rise per second", -2000., 2000., 0, 60.),
            num("speed", "Change speed", 0., 10., 2, 1.),
            SEED,
        ],
        reach: haze_reach,
        moves: haze_moves,
        apply: Some(heat_haze),
    },
    Fx {
        kind: 48,
        id: "glitch",
        name: "Glitch",
        group: Group::Distort,
        tip: "Torn digital picture with colour offsets.",
        words: "digital vhs broken signal hologram",
        params: &[
            num("amount", "Offset", 0., 500., 0, 30.),
            num("block", "Strip height", 2., 400., 0, 36.),
            num("density", "Density", 0., 1., 2, 0.35),
            num("split", "Colour offset", 0., 100., 1, 6.),
            num("lines", "Scan lines", 0., 1., 2, 0.2),
            num("rate", "Changes per second", 0., 60., 0, 12.),
            SEED,
        ],
        reach: glitch_reach,
        moves: glitch_moves,
        apply: Some(glitch),
    },
    Fx {
        kind: 49,
        id: "kaleidoscope",
        name: "Kaleidoscope",
        group: Group::Distort,
        tip: "Mirrors one slice around a centre.",
        words: "mirror symmetry mandala",
        params: &[
            CX,
            CY,
            num("segments", "Segments", 1., 48., 0, 6.),
            num("angle", "Slice angle", -360., 360., 0, 0.),
            num("turn", "Turn", -3600., 3600., 0, 0.),
        ],
        reach: everywhere,
        moves: never,
        apply: Some(kaleidoscope),
    },
    Fx {
        kind: 50,
        id: "tile",
        name: "Tile and Mirror",
        group: Group::Distort,
        tip: "Repeats a part of the picture without gaps.",
        words: "repeat pattern offset seamless loop",
        params: &[
            CX,
            CY,
            num("width", "Width", 4., 16000., 0, 240.),
            num("height", "Height", 4., 16000., 0, 135.),
            num("offsetX", "Offset X", -16000., 16000., 0, 0.),
            num("offsetY", "Offset Y", -16000., 16000., 0, 0.),
            flag("mirror", "Mirror every second tile", true),
        ],
        reach: everywhere,
        moves: never,
        apply: Some(tile),
    },
];

// ---- Shared ------------------------------------------------------------------

/// Where one output place reads from, in pixels, and whether anything is there.
#[derive(Clone, Copy)]
struct From {
    x: f32,
    y: f32,
    on: bool,
}

/// Rows computed together, so neighbouring rows share their corner positions.
const BAND: usize = 16;
/// Most samples in one direction of a squeezed pixel.
const MOST: f32 = 4.0;

/// The picture before the effect. Pixels stay packed: these effects read a few
/// neighbours of far-apart places, and unpacking the whole picture first would
/// cost more than the reading.
struct Source {
    px: Vec<u32>,
    w: usize,
    h: usize,
}

/// The pixel number for `i` in a row of `n`, if it shows anything.
#[inline]
fn index(edge: Edge, i: i32, n: usize) -> Option<usize> {
    let m = n as i32;
    if (0..m).contains(&i) {
        return Some(i as usize);
    }
    match edge {
        Edge::Transparent => None,
        Edge::Clamp => Some(i.clamp(0, m - 1) as usize),
        Edge::Wrap => Some(i.rem_euclid(m) as usize),
        Edge::Mirror => {
            let j = i.rem_euclid(2 * m);
            Some(if j < m { j } else { 2 * m - 1 - j } as usize)
        }
    }
}

/// Mixes two pixels held as four 16-bit lanes, `t` of 256 towards `b`.
#[inline]
fn lanes(a: u64, b: u64, t: u64) -> u64 {
    ((a * (256 - t) + b * t + 0x0080_0080_0080_0080) >> 8) & 0x00ff_00ff_00ff_00ff
}

impl Source {
    fn of(pic: &Picture) -> Source {
        Source { px: pic.px.to_vec(), w: pic.w, h: pic.h }
    }

    fn at(&self, x: i32, y: i32, edge: Edge) -> u32 {
        match (index(edge, x, self.w), index(edge, y, self.h)) {
            (Some(x), Some(y)) => self.px[y * self.w + x],
            _ => 0,
        }
    }

    /// Bilinear value at a place in pixels, where pixel centres are at .5.
    /// All four channels are mixed alike, so no colour can pass its alpha.
    #[inline]
    fn sample(&self, x: f32, y: f32, edge: Edge) -> u32 {
        if !(x.abs() < 1e7 && y.abs() < 1e7) {
            return 0;
        }
        let (x, y) = (x - 0.5, y - 0.5);
        let (fx, fy) = (x.floor(), y.floor());
        let tx = ((x - fx) * 256.0 + 0.5) as u64;
        let ty = ((y - fy) * 256.0 + 0.5) as u64;
        let (ix, iy) = (fx as i32, fy as i32);
        let four = if ix >= 0 && iy >= 0 && (ix as usize) + 1 < self.w && (iy as usize) + 1 < self.h
        {
            let i = iy as usize * self.w + ix as usize;
            let (top, below) = (&self.px[i..i + 2], &self.px[i + self.w..i + self.w + 2]);
            [top[0], top[1], below[0], below[1]]
        } else {
            [
                self.at(ix, iy, edge),
                self.at(ix + 1, iy, edge),
                self.at(ix, iy + 1, edge),
                self.at(ix + 1, iy + 1, edge),
            ]
        };
        if four == [four[0]; 4] {
            return four[0];
        }
        let [a, b, c, d] =
            four.map(|p| u64::from(p & 0x00ff_00ff) | (u64::from(p & 0xff00_ff00) << 24));
        let top = lanes(a, b, tx);
        // Sideways moves stay on the pixel rows, which is worth a shortcut.
        let v = if ty == 0 { top } else { lanes(top, lanes(c, d, tx), ty) };
        (v as u32 & 0x00ff_00ff) | ((v >> 24) as u32 & 0xff00_ff00)
    }
}

/// Distance from the origin; much faster than `hypot` and safe at our sizes.
#[inline]
fn len(x: f32, y: f32) -> f32 {
    (x * x + y * y).sqrt()
}

/// Moves pixels like [`Picture::warp`], but smooth where the picture is
/// squeezed or torn: the source of the four corners of every pixel shows how
/// much of the picture falls into it, and such a pixel is averaged.
fn remap(pic: &mut Picture, edge: Edge, from: impl Fn(f32, f32) -> From + Sync) {
    let src = Source::of(pic);
    let w = pic.w;
    pic.px.par_chunks_mut(w * BAND).enumerate().for_each(|(band, out)| {
        let corners =
            |y: usize| -> Vec<From> { (0..=w).map(|x| from(x as f32, y as f32)).collect() };
        let mut top = corners(band * BAND);
        for (i, row) in out.chunks_exact_mut(w).enumerate() {
            let y = band * BAND + i;
            let below = corners(y + 1);
            for (x, p) in row.iter_mut().enumerate() {
                let c = [top[x], top[x + 1], below[x], below[x + 1]];
                *p = pixel(&src, edge, &from, x as f32, y as f32, c);
            }
            top = below;
        }
    });
}

fn pixel(
    src: &Source,
    edge: Edge,
    from: &impl Fn(f32, f32) -> From,
    x: f32,
    y: f32,
    c: [From; 4],
) -> u32 {
    let on = c.iter().filter(|c| c.on).count();
    if on == 0 {
        return 0;
    }
    let apart = |a: From, b: From| (a.x - b.x).abs().max((a.y - b.y).abs());
    let across = apart(c[0], c[1]).max(apart(c[2], c[3]));
    let down = apart(c[0], c[2]).max(apart(c[1], c[3]));
    if on == 4 && across <= 1.7 && down <= 1.7 {
        let sx = 0.25 * (c[0].x + c[1].x + c[2].x + c[3].x);
        let sy = 0.25 * (c[0].y + c[1].y + c[2].y + c[3].y);
        return src.sample(sx, sy, edge);
    }
    let least = if on == 4 { 1.0 } else { 4.0 };
    // `max` before `min` also turns a broken number into a usable one.
    let nx = (0.75 * across).ceil().max(least).min(MOST) as usize;
    let ny = (0.75 * down).ceil().max(least).min(MOST) as usize;
    let mut sum = [0.0f32; 4];
    for j in 0..ny {
        for i in 0..nx {
            let f = from(x + (i as f32 + 0.5) / nx as f32, y + (j as f32 + 0.5) / ny as f32);
            if f.on {
                let s = unpack(src.sample(f.x, f.y, edge));
                for k in 0..4 {
                    sum[k] += s[k];
                }
            }
        }
    }
    pack(sum.map(|v| v / (nx * ny) as f32))
}

/// Moves pixels by a rule in stage units: `shift(x, y)` is the way from a
/// stage place to the place it shows. No shift leaves a pixel exactly as is.
fn displace(
    pic: &mut Picture,
    view: &View,
    edge: Edge,
    shift: impl Fn(f32, f32) -> (f32, f32) + Sync,
) {
    let stage = view.to_stage();
    let m = view.to_pixel.map(|v| v as f32);
    remap(pic, edge, |px, py| {
        let (x, y) = stage.map(px, py);
        let (dx, dy) = shift(x, y);
        From { x: px + m[0] * dx + m[2] * dy, y: py + m[1] * dx + m[3] * dy, on: true }
    });
}

fn centre(v: &Values) -> (f32, f32) {
    (v.f("centerX"), v.f("centerY"))
}

/// The reach of a shift of at most this many stage units.
fn within(view: &View, stage: f64) -> Reach {
    if stage > 0.0 { Reach::Pixels(view.px(stage).abs() + 2.0) } else { Reach::Pixels(0.0) }
}

fn speed_moves(v: &Values) -> bool {
    v.num("speed") != 0.0 && v.num("amplitude") != 0.0
}

/// `atan2` to within a hundredth of a degree, several times as fast. Polar
/// effects ask for it millions of times.
#[inline]
fn angle_of(y: f32, x: f32) -> f32 {
    let (ax, ay) = (x.abs(), y.abs());
    let t = ax.min(ay) / ax.max(ay).max(f32::MIN_POSITIVE);
    let t2 = t * t;
    let mut a = t
        * (0.999_866
            + t2 * (-0.330_299_5 + t2 * (0.180_141 + t2 * (-0.085_133 + t2 * 0.020_835_1))));
    if ay > ax {
        a = std::f32::consts::FRAC_PI_2 - a;
    }
    if x < 0.0 {
        a = PI - a;
    }
    a.copysign(y)
}

/// A wave from -1 to 1 with a period of 1, rising from 0 at 0.
fn triangle(t: f32) -> f32 {
    1.0 - 4.0 * ((t + 0.25).rem_euclid(1.0) - 0.5).abs()
}

/// The phase in turns: the set angle less the way travelled. Kept small so
/// late frames stay exact.
fn turns(v: &Values, view: &View) -> f32 {
    (v.num("phase") / 360.0 - v.num("speed") * f64::from(view.seconds())).rem_euclid(1.0) as f32
}

// ---- Effects -------------------------------------------------------------------

fn wave_reach(v: &Values, view: &View) -> Reach {
    within(view, v.num("amplitude"))
}

fn wave(pic: &mut Picture, v: &Values, view: &View) {
    let (height, length, shape) = (v.f("amplitude"), v.f("wavelength"), v.choice("shape"));
    if height <= 0.0 {
        return;
    }
    let (sin, cos) = v.f("angle").to_radians().sin_cos();
    let phase = turns(v, view);
    displace(pic, view, Edge::Mirror, |x, y| {
        let t = (x * cos + y * sin) / length + phase;
        let k = height
            * match shape {
                0 => (t * TAU).sin(),
                1 => triangle(t),
                _ => {
                    if t.rem_euclid(1.0) < 0.5 {
                        1.0
                    } else {
                        -1.0
                    }
                }
            };
        (-sin * k, cos * k)
    });
}

fn ripple_reach(v: &Values, view: &View) -> Reach {
    within(view, v.num("amplitude"))
}

fn ripple(pic: &mut Picture, v: &Values, view: &View) {
    let (height, length, radius) = (v.f("amplitude"), v.f("wavelength"), v.f("radius"));
    if height <= 0.0 {
        return;
    }
    let (cx, cy) = centre(v);
    let phase = turns(v, view);
    displace(pic, view, Edge::Mirror, |x, y| {
        let (x, y) = (x - cx, y - cy);
        let r = len(x, y);
        if r >= radius || r < 1e-3 {
            return (0.0, 0.0);
        }
        // Calm in the very middle, where rings have no direction, and dying
        // away smoothly at the rim.
        let fade = smoothstep(0.0, 0.5 * length, r) * (1.0 - smoothstep(0.5, 1.0, r / radius));
        let k = height * fade * ((r / length + phase) * TAU).sin() / r;
        (x * k, y * k)
    });
}

fn twirl_reach(v: &Values, view: &View) -> Reach {
    within(view, if v.num("angle") == 0.0 { 0.0 } else { 2.0 * v.num("radius") })
}

fn twirl(pic: &mut Picture, v: &Values, view: &View) {
    let (radius, angle) = (v.f("radius"), v.f("angle").to_radians());
    if angle == 0.0 {
        return;
    }
    let (cx, cy) = centre(v);
    displace(pic, view, Edge::Mirror, |x, y| {
        let (x, y) = (x - cx, y - cy);
        let r = len(x, y);
        if r >= radius {
            return (0.0, 0.0);
        }
        let k = 1.0 - r / radius;
        let (s, c) = (-angle * k * k).sin_cos();
        (x * c - y * s - x, x * s + y * c - y)
    });
}

/// The strength of the pinch at the centre. Stronger values would fold the
/// picture over itself.
fn pinch_strength(v: &Values) -> f32 {
    let a = v.f("amount") / 100.0;
    if a > 0.0 { 2.5 * a } else { 0.85 * a }
}

fn pinch_reach(v: &Values, view: &View) -> Reach {
    within(view, f64::from(pinch_strength(v).abs()) * v.num("radius") * 4.0 / 27.0)
}

fn pinch(pic: &mut Picture, v: &Values, view: &View) {
    let (radius, strength) = (v.f("radius"), pinch_strength(v));
    if strength == 0.0 {
        return;
    }
    let (cx, cy) = centre(v);
    displace(pic, view, Edge::Mirror, |x, y| {
        let (x, y) = (x - cx, y - cy);
        let r = len(x, y);
        if r >= radius {
            return (0.0, 0.0);
        }
        let k = 1.0 - r / radius;
        (x * strength * k * k, y * strength * k * k)
    });
}

fn sphere_reach(v: &Values, view: &View) -> Reach {
    // t - asin(t) * 2 / pi is largest at about 0.21.
    within(view, 0.22 * v.num("amount") * v.num("radius"))
}

fn sphere(pic: &mut Picture, v: &Values, view: &View) {
    let (radius, amount, cut) = (v.f("radius"), v.f("amount"), v.flag("cut"));
    if amount <= 0.0 && !cut {
        return;
    }
    let (cx, cy) = centre(v);
    let stage = view.to_stage();
    let m = view.to_pixel.map(|v| v as f32);
    remap(pic, Edge::Mirror, |px, py| {
        let (x, y) = stage.map(px, py);
        let (x, y) = (x - cx, y - cy);
        let t = len(x, y) / radius;
        if t >= 1.0 || amount <= 0.0 {
            return From { x: px, y: py, on: !cut || t < 1.0 };
        }
        // On a ball the way along the surface is the arc, not the distance seen.
        let seen = if t < 1e-4 { FRAC_2_PI } else { t.asin() * FRAC_2_PI / t };
        let k = amount * (seen - 1.0);
        let (dx, dy) = (x * k, y * k);
        From { x: px + m[0] * dx + m[2] * dy, y: py + m[1] * dx + m[3] * dy, on: true }
    });
}

fn lens_reach(v: &Values, view: &View) -> Reach {
    if v.num("amount") == 0.0 && v.num("zoom") == 100.0 {
        within(view, 0.0)
    } else {
        Reach::Everywhere
    }
}

fn lens_distortion(pic: &mut Picture, v: &Values, view: &View) {
    let (bend, radius, zoom) = (1.5 * v.f("amount") / 100.0, v.f("radius"), v.f("zoom") / 100.0);
    if bend == 0.0 && zoom == 1.0 {
        return;
    }
    let (cx, cy) = centre(v);
    displace(pic, view, Edge::Transparent, |x, y| {
        let (x, y) = (x - cx, y - cy);
        let r2 = (x * x + y * y) / (radius * radius);
        // Both forms only ever grow with the distance, so nothing folds over.
        let lens =
            if bend >= 0.0 { (1.0 + bend * r2).sqrt() } else { 1.0 / (1.0 - bend * r2).sqrt() };
        let k = lens / zoom - 1.0;
        (x * k, y * k)
    });
}

/// The strip is a 32:9 half-height frame: with the default radius it is a
/// full-HD picture. Its top becomes the outer rim, so a skyline stands upright
/// around a little planet.
fn polar(pic: &mut Picture, v: &Values, view: &View) {
    let (radius, ring) = (v.f("radius"), v.choice("mode") == 0);
    let (cx, cy) = centre(v);
    let start = v.f("angle").to_radians();
    let width = radius * 32.0 / 9.0;
    let stage = view.to_stage();
    let m = view.to_pixel.map(|v| v as f32);
    remap(pic, Edge::Clamp, |px, py| {
        let (x, y) = stage.map(px, py);
        let (x, y) = (x - cx, y - cy);
        let (sx, sy, on) = if ring {
            let r = len(x, y);
            let turn = ((angle_of(x, -y) - start) / TAU + 0.5).rem_euclid(1.0) - 0.5;
            (turn * width, radius - 2.0 * r, r <= radius)
        } else {
            let r = 0.5 * (radius - y);
            let (s, c) = (start + x / width * TAU).sin_cos();
            (r * s, -r * c, x.abs() <= 0.5 * width && y.abs() <= radius)
        };
        let (dx, dy) = (sx - x, sy - y);
        From { x: px + m[0] * dx + m[2] * dy, y: py + m[1] * dx + m[3] * dy, on }
    });
}

/// Twist in radians, or shift in stage units, at the strongest ridge.
fn zigzag_height(v: &Values) -> f32 {
    let amount = v.f("amount") / 100.0;
    match v.choice("style") {
        0 => amount * 90.0f32.to_radians(),
        _ => amount * 0.7 * v.f("radius") / v.f("ridges"),
    }
}

fn zigzag_reach(v: &Values, view: &View) -> Reach {
    let (height, radius) = (f64::from(zigzag_height(v).abs()), v.num("radius"));
    let most = match v.choice("style") {
        0 => (height * radius).min(2.0 * radius),
        1 => height,
        _ => height * std::f64::consts::SQRT_2,
    };
    within(view, most)
}

fn zigzag(pic: &mut Picture, v: &Values, view: &View) {
    let (radius, ridges, style) = (v.f("radius"), v.f("ridges"), v.choice("style"));
    let height = zigzag_height(v);
    if height == 0.0 {
        return;
    }
    let (cx, cy) = centre(v);
    displace(pic, view, Edge::Mirror, |x, y| {
        let (x, y) = (x - cx, y - cy);
        let r = len(x, y);
        let t = r / radius;
        if t >= 1.0 || r < 1e-3 {
            return (0.0, 0.0);
        }
        let fade = 1.0 - smoothstep(0.4, 1.0, t);
        match style {
            0 => {
                let (s, c) = (height * fade * triangle(t * ridges)).sin_cos();
                (x * c - y * s - x, x * s + y * c - y)
            }
            1 => {
                let k = height * fade * triangle(t * ridges) * (t * ridges * 2.0).min(1.0) / r;
                (x * k, y * k)
            }
            // Water: round waves that push out and sideways at once.
            _ => {
                let k = height * fade * (t * ridges * TAU).sin() * (t * ridges * 2.0).min(1.0) / r;
                ((x - y) * k, (x + y) * k)
            }
        }
    });
}

fn panorama_reach(v: &Values, view: &View) -> Reach {
    if v.num("amount") == 0.0 { within(view, 0.0) } else { Reach::Everywhere }
}

/// The view of a camera turning on the spot. `along` runs with the pan from
/// -1 to 1; the result is the place to show and the scale across the pan.
fn cylinder(along: f32, bend: f32) -> (f32, f32) {
    let most = bend.abs();
    let u = along.abs().min(1.0);
    let over = along.abs() - u;
    let (at, slope, across) = if bend > 0.0 {
        let c = (u * most).cos();
        ((u * most).tan() / most.tan(), most / (most.tan() * c * c), most.cos() / c)
    } else {
        // The exact opposite, which straightens a curved drawing.
        let t = u * most.tan();
        (t.atan() / most, most.tan() / (most * (1.0 + t * t)), 1.0 / (1.0 + t * t).sqrt())
    };
    // Outside the set width it carries on straight.
    ((at + over * slope).copysign(along), across)
}

fn panorama(pic: &mut Picture, v: &Values, view: &View) {
    let bend = v.f("amount") / 100.0 * 70.0f32.to_radians();
    if bend == 0.0 {
        return;
    }
    let (half, upright) = (0.5 * v.f("width"), v.choice("axis") == 1);
    let (cx, cy) = centre(v);
    displace(pic, view, Edge::Mirror, |x, y| {
        let (x, y) = (x - cx, y - cy);
        let (a, b) = if upright { (y, x) } else { (x, y) };
        let (at, across) = cylinder(a / half, bend);
        let (da, db) = (at * half - a, b * across - b);
        if upright { (db, da) } else { (da, db) }
    });
}

fn haze_reach(v: &Values, view: &View) -> Reach {
    within(view, 1.6 * v.num("amount"))
}

fn haze_moves(v: &Values) -> bool {
    v.num("amount") != 0.0 && (v.num("rise") != 0.0 || v.num("speed") != 0.0)
}

fn heat_haze(pic: &mut Picture, v: &Values, view: &View) {
    let (amount, scale, stretch) = (v.f("amount"), v.f("scale"), v.f("stretch"));
    if amount <= 0.0 {
        return;
    }
    let (detail, seed) = (v.num("detail").round() as u32, v.seed());
    let seconds = f64::from(view.seconds());
    let rise = v.num("rise") * seconds;
    let time = (0.37 + v.num("speed") * seconds) as f32;

    // Noise is slow to compute and changes slowly, so it is computed on a
    // coarse grid. The grid hangs on the stage origin, not on the picture.
    let finest = view.px(f64::from(scale)).abs() * stretch.min(1.0) / (1 << (detail - 1)) as f32;
    let step = (finest / 8.0).floor().clamp(1.0, 16.0);
    let (ox, oy) = view.pixel(0.0, 0.0);
    let (ox, oy) = (ox.rem_euclid(step) - step, oy.rem_euclid(step) - step);
    let (gw, gh) = ((pic.w as f32 / step) as usize + 4, (pic.h as f32 / step) as usize + 4);
    let stage = view.to_stage();
    let m = view.to_pixel.map(|v| v as f32);
    let grid: Field<Rgba> = Field::from_fn(gw, gh, |i, j| {
        let (x, y) = stage.map(ox + i as f32 * step, oy + j as f32 * step);
        let x = x / scale;
        let y = ((f64::from(y) + rise) / f64::from(scale * stretch)) as f32;
        let nx = fractal(x, y, time, detail, 0.55, seed);
        let ny = fractal(x + 17.3, y - 9.7, time, detail, 0.55, seed.wrapping_add(7919));
        let k = |n: f32| (n * 1.6).clamp(-1.0, 1.0) * amount * 1.1;
        let (dx, dy) = (k(nx), k(ny));
        [m[0] * dx + m[2] * dy, m[1] * dx + m[3] * dy, 0.0, 0.0]
    });
    remap(pic, Edge::Mirror, |px, py| {
        let d = grid.sample((px - ox) / step + 0.5, (py - oy) / step + 0.5, Edge::Clamp);
        From { x: px + d[0], y: py + d[1], on: true }
    });
}

fn glitch_reach(v: &Values, view: &View) -> Reach {
    let torn = if v.num("density") > 0.0 { v.num("amount") } else { 0.0 };
    within(view, torn + 2.0 * v.num("split"))
}

fn glitch_moves(v: &Values) -> bool {
    let torn = v.num("amount") != 0.0 && v.num("density") != 0.0;
    v.num("rate") != 0.0 && (torn || v.num("split") != 0.0)
}

/// Distance between two scan lines in stage units.
const SCAN: f32 = 4.0;

fn glitch(pic: &mut Picture, v: &Values, view: &View) {
    let (amount, block, density) = (v.f("amount"), v.f("block"), v.f("density"));
    let (split, lines, seed) = (v.f("split"), v.f("lines"), v.seed());
    let tears = amount > 0.0 && density > 0.0;
    if !tears && split <= 0.0 && lines <= 0.0 {
        return;
    }
    let step = (f64::from(view.seconds()) * v.num("rate")).floor() as i32;
    let stage = view.to_stage();
    // How one half strip is torn: its shift and how far its colours part.
    let torn_half = |half: i32| -> (f32, f32) {
        let whole = half.div_euclid(2);
        // Some strips break into two thinner ones.
        let id = if hash2(whole, step, seed) & 4 == 0 { whole.wrapping_mul(2) } else { half };
        let chance = |n: i32| unit(hash3(id, step, n, seed));
        if tears && chance(1) < density {
            // Mostly small slips with a few long ones.
            let far = 2.0 * chance(2) - 1.0;
            (amount * far * far.abs().sqrt(), split * (1.2 + 0.8 * chance(3)))
        } else {
            // The colour offset trembles a little even where nothing tears.
            let calm = split * (0.8 + 0.4 * unit(hash2(step, 7, seed)));
            (0.0, calm.min(split))
        }
    };
    let half_of = |y: f32| (2.0 * y / block).floor() as i32;
    let (w, h) = (pic.w as f32, pic.h as f32);
    let corners = [(0.0, 0.0), (w, 0.0), (0.0, h), (w, h)].map(|(x, y)| stage.map(x, y).1);
    let first = half_of(corners.iter().copied().fold(f32::MAX, f32::min)) - 1;
    let last = half_of(corners.iter().copied().fold(f32::MIN, f32::max)) + 1;
    // A view far enough out to have this many strips shows none of them.
    let count = last.saturating_sub(first).clamp(0, 1 << 16);
    let strips: Vec<(f32, f32)> = (0..=count).map(|i| torn_half(first + i)).collect();
    let strip = |y: f32| strips[half_of(y).saturating_sub(first).clamp(0, count) as usize];
    // The scan lines as seen through one pixel, so small views do not flicker.
    let wide = PI / (SCAN * view.px(1.0).abs().max(1e-3));
    let seen = if wide < PI { wide.sin() / wide } else { 0.0 };

    let src = Source::of(pic);
    let m = view.to_pixel.map(|v| v as f32);
    let quarter = 0.25 / view.px(1.0).abs().max(1e-3);
    pic.each(|x, y, old| {
        let (px, py) = (x as f32 + 0.5, y as f32 + 0.5);
        let (_, sy) = stage.map(px, py);
        let torn = |(shift, part): (f32, f32)| -> u32 {
            let at = |dx: f32| src.sample(px + m[0] * dx, py + m[1] * dx, Edge::Mirror);
            if part <= 0.0 {
                at(shift)
            } else {
                part_colours(at(shift + part), at(shift), at(shift - part))
            }
        };
        let mut c = if !tears && split <= 0.0 {
            old
        } else {
            let (a, b) = (strip(sy - quarter), strip(sy + quarter));
            if a == b {
                torn(a)
            } else {
                let (a, b) = (unpack(torn(a)), unpack(torn(b)));
                pack([0, 1, 2, 3].map(|k| 0.5 * (a[k] + b[k])))
            }
        };
        if lines > 0.0 && c != 0 {
            let dark = lines * 0.3 * (1.0 + seen * (sy / SCAN * TAU).cos());
            let k = (256.0 * (1.0 - dark) + 0.5) as u32;
            let colour = |at: u32| (((c >> at) & 255) * k + 128) >> 8 << at;
            c = (c & 0xff00_0000) | colour(16) | colour(8) | colour(0);
        }
        c
    });
}

/// Red of one pixel, green of a second and blue of a third. Where one of them
/// is clear, a plain split would leave black fringes, so most of the missing
/// colour is taken from the pixel that covers best.
fn part_colours(r: u32, g: u32, b: u32) -> u32 {
    let (ar, ag, ab) = (r >> 24, g >> 24, b >> 24);
    if ar == ag && ag == ab {
        return (r & 0x00ff_0000) | (g & 0xff00_ff00) | (b & 0x0000_00ff);
    }
    let best = if ag >= ar && ag >= ab {
        g
    } else if ar >= ab {
        r
    } else {
        b
    };
    let a = best >> 24;
    if a == 0 {
        return 0;
    }
    let channel = |from: u32, at: u32| {
        let own = (from >> at) & 255;
        let missing = a - (from >> 24);
        let fill = missing * ((best >> at) & 255) * 3 / (a * 4);
        (own + fill).min(a) << at
    };
    a << 24 | channel(r, 16) | channel(g, 8) | channel(b, 0)
}

fn kaleidoscope(pic: &mut Picture, v: &Values, view: &View) {
    let slice = TAU / v.f("segments").round().max(1.0);
    let (angle, turn) = (v.f("angle").to_radians(), v.f("turn").to_radians());
    let (cx, cy) = centre(v);
    displace(pic, view, Edge::Mirror, |x, y| {
        let (x, y) = (x - cx, y - cy);
        let r = len(x, y);
        // Each segment is half a slice and its mirror image, so every number
        // of segments closes without a seam.
        let a = (angle_of(y, x) - turn - angle).rem_euclid(slice);
        let (s, c) = (angle + a.min(slice - a)).sin_cos();
        (r * c - x, r * s - y)
    });
}

/// The place inside a tile `size` wide around 0 that `at` shows.
fn fold(at: f32, size: f32, mirror: bool, margin: f32) -> f32 {
    let t = at + 0.5 * size;
    let inside = if mirror {
        let t = t.rem_euclid(2.0 * size);
        t.min(2.0 * size - t)
    } else {
        t.rem_euclid(size)
    };
    // Half a pixel in from the edge, so what lies beside the tile does not
    // bleed into the joins.
    let margin = margin.min(0.5 * size);
    inside.clamp(margin, size - margin) - 0.5 * size
}

fn tile(pic: &mut Picture, v: &Values, view: &View) {
    let (w, h, mirror) = (v.f("width"), v.f("height"), v.flag("mirror"));
    let (ox, oy) = (v.f("offsetX"), v.f("offsetY"));
    let (cx, cy) = centre(v);
    let margin = 0.5 / view.px(1.0).abs().max(1e-3);
    displace(pic, view, Edge::Clamp, |x, y| {
        let (x, y) = (x - cx, y - cy);
        let shift = |at: f32, offset: f32, size: f32| {
            let t = at - offset;
            // Exactly nothing in the first tile.
            if offset == 0.0 && t.abs() <= 0.5 * size - margin {
                0.0
            } else {
                fold(t, size, mirror, margin) - at
            }
        };
        (shift(x, ox, w), shift(y, oy, h))
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{apply, catalog::ParamKind};

    fn fx(id: &str) -> &'static Fx {
        EFFECTS.iter().find(|f| f.id == id).unwrap()
    }

    fn values(fx: &Fx, set: &[(&str, f64)]) -> Vec<f64> {
        fx.params
            .iter()
            .map(|p| {
                let default = match p.kind {
                    ParamKind::Number { default, .. } => default,
                    ParamKind::Flag(d) => f64::from(u8::from(d)),
                    ParamKind::Choice(_, d) => f64::from(d),
                    _ => 0.0,
                };
                set.iter().find(|(k, _)| *k == p.key).map_or(default, |(_, v)| *v)
            })
            .collect()
    }

    /// A soft disc with a gradient, on clear.
    fn art(w: usize, h: usize, zoom: f32) -> Vec<u32> {
        (0..w * h)
            .map(|i| {
                let x = ((i % w) as f32 + 0.5 - w as f32 / 2.0) / zoom;
                let y = ((i / w) as f32 + 0.5 - h as f32 / 2.0) / zoom;
                let a = ((60.0 - len(x, y)) / 6.0).clamp(0.0, 1.0);
                let r = 128.0 + 1.5 * x;
                pack([r * a, (128.0 + 1.5 * y) * a, 90.0 * a, 255.0 * a])
            })
            .collect()
    }

    fn run(id: &str, set: &[(&str, f64)], w: usize, h: usize, zoom: f64) -> Vec<u32> {
        let fx = fx(id);
        let v = values(fx, set);
        let mut px = art(w, h, zoom as f32);
        let view = View {
            ppu: zoom,
            to_pixel: [zoom, 0.0, 0.0, zoom, w as f64 / 2.0, h as f64 / 2.0],
            frame: 11.0,
            ..View::centred(w, h)
        };
        apply(fx, &mut Picture { px: &mut px, w, h }, &Values::new(fx, &v), &view);
        px
    }

    #[test]
    fn neutral_settings_change_nothing() {
        let neutral: [(&str, &[(&str, f64)]); 12] = [
            ("wave", &[("amplitude", 0.)]),
            ("ripple", &[("amplitude", 0.)]),
            ("twirl", &[("angle", 0.)]),
            ("pinch", &[("amount", 0.)]),
            ("sphere", &[("amount", 0.)]),
            ("lensDistortion", &[("amount", 0.)]),
            ("zigzag", &[("amount", 0.)]),
            ("panorama", &[("amount", 0.)]),
            ("heatHaze", &[("amount", 0.)]),
            ("glitch", &[("density", 0.), ("split", 0.), ("lines", 0.)]),
            ("glitch", &[("amount", 0.), ("split", 0.), ("lines", 0.)]),
            ("tile", &[("width", 16000.), ("height", 16000.)]),
        ];
        for (id, set) in neutral {
            assert!(run(id, set, 160, 140, 1.0) == art(160, 140, 1.0), "{id}");
        }
    }

    #[test]
    fn results_are_valid_and_small_pictures_are_safe() {
        for fx in EFFECTS {
            for (w, h) in [(1, 1), (1, 40), (40, 1), (130, 97)] {
                for (key, end) in [("", 0.0), ("low", 0.0), ("high", 1.0)] {
                    let v: Vec<f64> = fx
                        .params
                        .iter()
                        .zip(values(fx, &[]))
                        .map(|(p, d)| match p.kind {
                            ParamKind::Number { min, max, .. } if !key.is_empty() => {
                                min + end * (max - min)
                            }
                            ParamKind::Choice(n, _) if !key.is_empty() => {
                                end * (n.len() - 1) as f64
                            }
                            _ => d,
                        })
                        .collect();
                    let mut px = art(w, h, 1.0);
                    let view = View { frame: 1e6, ..View::centred(w, h) };
                    apply(fx, &mut Picture { px: &mut px, w, h }, &Values::new(fx, &v), &view);
                    for c in px {
                        let [r, g, b, a] = unpack(c);
                        assert!(r <= a && g <= a && b <= a, "{} {c:08x}", fx.id);
                    }
                }
            }
        }
    }

    #[test]
    fn twice_the_size_looks_the_same() {
        let (w, h) = (160, 140);
        for fx in EFFECTS {
            let small = run(fx.id, &[], w, h, 1.0);
            let big = run(fx.id, &[], 2 * w, 2 * h, 2.0);
            let mut off = 0.0;
            for (i, c) in small.iter().enumerate() {
                let (x, y) = (2 * (i % w), 2 * (i / w));
                let four = [(0, 0), (1, 0), (0, 1), (1, 1)]
                    .map(|(a, b)| unpack(big[(y + b) * 2 * w + x + a]));
                for (k, v) in unpack(*c).iter().enumerate() {
                    off += (v - four.iter().map(|f| f[k]).sum::<f32>() / 4.0).abs() / 4.0;
                }
            }
            off /= small.len() as f32;
            assert!(off < 4.0, "{}: {off}", fx.id);
        }
    }

    #[test]
    fn a_squeezed_picture_is_averaged_not_skipped() {
        // Fine stripes shrunk to a fifth must turn grey, not into coarse bands.
        let (w, h) = (100, 100);
        let mut px: Vec<u32> =
            (0..w * h).map(|i| if i % 2 == 0 { 0xffff_ffff } else { 0xff00_0000 }).collect();
        remap(&mut Picture { px: &mut px, w, h }, Edge::Wrap, |x, y| From {
            x: 5.0 * x,
            y,
            on: true,
        });
        assert!(px.iter().all(|c| (60..=195).contains(&(c & 255))));
    }

    #[test]
    fn colour_split_leaves_no_black_fringe() {
        // A white disc on clear stays light at its torn rim.
        let fx = fx("glitch");
        let v = values(fx, &[("density", 0.), ("split", 8.), ("lines", 0.)]);
        let mut px: Vec<u32> = art(160, 140, 1.0)
            .iter()
            .map(|c| if c >> 24 == 255 { 0xffff_ffff } else { 0 })
            .collect();
        apply(
            fx,
            &mut Picture { px: &mut px, w: 160, h: 140 },
            &Values::new(fx, &v),
            &View::centred(160, 140),
        );
        for c in px {
            let [r, g, b, a] = unpack(c);
            assert!(r.min(g).min(b) >= 0.7 * a, "{c:08x}");
        }
    }

    #[test]
    fn defaults_do_something() {
        for fx in EFFECTS {
            // A ring off the middle, as in the check of the whole list.
            let ring: Vec<u32> = (0..240 * 200)
                .map(|i| {
                    let (x, y) = ((i % 240) as f32, (i / 240) as f32);
                    let d = len(x - 108.0, y - 100.0);
                    let c = 0xff00_0060 | (((x as u32 * 5) & 255) << 16) | ((y as u32 & 255) << 8);
                    if d < 44.0 && d > 13.0 { c } else { 0 }
                })
                .collect();
            let v = values(fx, &[]);
            let mut px = ring.clone();
            let view = View { frame: 5.0, ..View::centred(240, 200) };
            apply(fx, &mut Picture { px: &mut px, w: 240, h: 200 }, &Values::new(fx, &v), &view);
            let changed = px.iter().zip(&ring).filter(|(a, b)| a != b).count();
            assert!(changed > 60, "{}: {changed}", fx.id);
        }
    }

    #[test]
    fn a_kaleidoscope_is_symmetric() {
        let px = run("kaleidoscope", &[("segments", 4.)], 120, 120, 1.0);
        for i in 0..120 * 120 {
            let (x, y) = (i % 120, i / 120);
            let other = px[(119 - x) * 120 + y];
            let far = (0..4).map(|k| (px[i] >> (8 * k) & 255).abs_diff(other >> (8 * k) & 255));
            assert!(far.max() <= Some(3), "{x},{y}");
        }
    }
}
