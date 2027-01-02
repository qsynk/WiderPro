//! Water: rings, a sea with foam, a waterfall and rain on a puddle.

use crate::noise::{fract, noise, rnd, smooth};
use crate::{Kind, Params, Shape, blobs, falling};

use std::f64::consts::{PI, TAU};

fn ellipse(cx: f64, cy: f64, rx: f64, ry: f64, from: f64, to: f64, n: u32) -> Vec<[f32; 2]> {
    (0..=n)
        .map(|k| {
            let a = from + (to - from) * f64::from(k) / f64::from(n);
            [(cx + libm::cos(a) * rx) as f32, (cy + libm::sin(a) * ry) as f32]
        })
        .collect()
}

/// Rings that open on a surface inside the ellipse `c`, `r`.
fn rings(p: &Params, t: f64, c: [f64; 2], r: [f64; 2], count: f64, out: &mut Vec<Shape>) {
    let unit = p.height / 1080.0;
    for i in 0..(count * p.amount) as u32 {
        let at = t * p.speed * (0.55 + 0.3 * rnd(p.seed, i, 31)) + rnd(p.seed, i, 32);
        let turn = (at.floor() as i64 as u32).wrapping_mul(97).wrapping_add(i);
        let life = fract(at);
        let (u, v) = (rnd(p.seed, turn, 33).sqrt() * 0.82, rnd(p.seed, turn, 34) * TAU);
        let (x, y) = (c[0] + libm::cos(v) * u * r[0], c[1] + libm::sin(v) * u * r[1]);
        let persp = 0.65 + 0.35 * ((y - c[1]) / r[1] + 1.0) * 0.5;
        for ring in 0..2 {
            let age = life - 0.18 * f64::from(ring);
            if age <= 0.0 {
                continue;
            }
            let rad = (10.0 + 170.0 * age) * unit * p.size * persp;
            let width = (11.0 * (1.0 - age) * unit * persp) as f32 + 1.0;
            let tone = (p.tones - 1 - ring.min(p.tones - 2)) as u8;
            // Broken into two arcs once it is wide.
            let gap = smooth((age - 0.35) * 2.5) * 1.2;
            for half in 0..2 {
                let from = f64::from(half) * PI + gap * 0.5 + rnd(p.seed, turn, 35 + ring);
                out.push(Shape::line(
                    tone,
                    (1.0 - age * age) as f32,
                    width,
                    ellipse(x, y, rad, rad * 0.3, from, from + PI - gap, 24),
                ));
            }
        }
    }
}

fn sea(p: &Params, t: f64, out: &mut Vec<Shape>) {
    let unit = p.height / 1080.0;
    let horizon = p.ground * p.height;
    let deep = p.height - horizon;
    let t = t * p.speed;
    let bands = 9u32;
    for b in 0..bands {
        let near = (f64::from(b) / f64::from(bands - 1)).powf(1.6);
        let top = horizon + deep * near * 0.92;
        let amp = (3.0 + 30.0 * near) * unit * p.size;
        let long = (90.0 + 420.0 * near) * unit * p.size;
        let shift = t * (0.35 + 0.65 * near) * if p.wind < 0.0 { -1.0 } else { 1.0 }
            + rnd(p.seed, b, 41) * 10.0;
        let wave = |x: f64| {
            let a = libm::sin((x / long + shift) * TAU);
            let c = libm::sin((x / (long * 0.43) - shift * 1.7) * TAU);
            // Pointed crests.
            top - amp * ((1.0 - a.abs()) * 0.9 + c * 0.25 - 0.4)
                + noise(x / long * 2.0, t, p.seed ^ b) * amp * 0.35
        };
        let step = (long / 24.0).max(p.width / 400.0);
        let mut points: Vec<[f32; 2]> = Vec::new();
        let mut x = -step;
        while x <= p.width + step {
            points.push([x as f32, wave(x) as f32]);
            x += step;
        }
        let crest = points.clone();
        points.push([(p.width + step) as f32, p.height as f32 + 10.0]);
        points.push([-step as f32, p.height as f32 + 10.0]);
        out.push(Shape::fill((b % 2) as u8, 1.0, points));
        // The line along the crests, drawn alone: quicker than round the band.
        out.push(Shape::line(((b + 1) % 2) as u8, 1.0, (2.5 * unit) as f32, crest));
        // Foam: short strokes along some crests, coming and going.
        let spots = (p.width / long * 1.6) as u32 + 2;
        for i in 0..spots {
            let at = t * 0.5 + rnd(p.seed, i + b * 101, 42);
            let turn = (at.floor() as i64 as u32).wrapping_add(i * 13 + b * 101);
            let life = libm::sin(fract(at) * PI);
            if rnd(p.seed, turn, 43) > 0.65 * p.amount {
                continue;
            }
            let x0 = rnd(p.seed, turn, 44) * p.width;
            let len = long * 0.45 * life;
            let drop = amp * (0.25 + 0.5 * rnd(p.seed, turn, 45));
            let line = (0..=10).map(|k| {
                let x = x0 + len * (f64::from(k) / 10.0 - 0.5);
                [x as f32, (wave(x) + drop) as f32]
            });
            let width = (life * (2.0 + 7.0 * near) * unit) as f32 + 0.5;
            out.push(Shape::line((p.tones - 1) as u8, 1.0, width, line.collect()));
        }
    }
}

fn waterfall(p: &Params, t: f64, out: &mut Vec<Shape>) {
    let unit = p.height / 1080.0;
    let (cx, foot) = (p.width * 0.5, p.ground * p.height);
    let half = 0.17 * p.height * p.size;
    let t = t * p.speed;
    // The sheet of water, its edges uneven and running down.
    let edge = |side: f64, y: f64| {
        cx + side
            * (half * (0.86 + 0.22 * (y / foot.max(1.0)))
                + noise(y / (90.0 * unit) - t * 7.0, side * 5.0, p.seed) * 14.0 * unit)
    };
    let mut points = Vec::new();
    for k in 0..=40 {
        let y = foot * f64::from(k) / 40.0;
        points.push([edge(-1.0, y) as f32, y as f32]);
    }
    for k in (0..=40).rev() {
        let y = foot * f64::from(k) / 40.0;
        points.push([edge(1.0, y) as f32, y as f32]);
    }
    let mut sheet = Shape::fill(0, 1.0, points);
    sheet.outline = true;
    out.push(sheet);
    for i in 0..(60.0 * p.amount) as u32 {
        let across = rnd(p.seed, i, 51) * 1.7 - 0.85;
        let len = (80.0 + 240.0 * rnd(p.seed, i, 52)) * unit;
        let span = foot + len;
        let y = fract(t * (0.9 + 0.5 * rnd(p.seed, i, 53)) * p.height / span + rnd(p.seed, i, 54))
            * span;
        let x = cx + across * half * (0.86 + 0.22 * (y / foot.max(1.0)));
        let w = (3.0 + 11.0 * rnd(p.seed, i, 55)) * unit;
        let (top, low) = ((y - len).max(0.0), y.min(foot));
        if low - top < 4.0 * unit {
            continue;
        }
        let mid = top + (low - top) * 0.75;
        let pts = [[x, top], [x + w * 0.5, mid], [x, low], [x - w * 0.5, mid]];
        let tone = (1 + i % (p.tones - 1)) as u8;
        out.push(Shape::fill(tone, 1.0, pts.iter().map(|q| [q[0] as f32, q[1] as f32]).collect()));
    }
    // Foam boiling at the foot.
    let mut puffs = Vec::new();
    for i in 0..22u32 {
        let at = t * 1.3 + f64::from(i) / 22.0 + rnd(p.seed, i, 56);
        let age = fract(at);
        let turn = (at.floor() as i64 as u32).wrapping_mul(61).wrapping_add(i);
        let side = (f64::from(i) + 0.5) / 22.0 * 2.0 - 1.0 + (rnd(p.seed, turn, 57) - 0.5) * 0.2;
        let r = half * (0.14 + 0.2 * rnd(p.seed, turn, 58)) * libm::sin(PI * (0.15 + 0.8 * age));
        puffs.push([
            cx + side * half * (1.25 + 0.3 * age),
            foot - half * 0.18 * age * (1.0 - side.abs()),
            r,
        ]);
    }
    let first = out.len();
    blobs::cloud(&puffs, p.height / 300.0, 2, p.seed, 30.0 * unit, 1.0, out);
    for s in &mut out[first..] {
        s.tone += (p.tones - 2) as u8;
    }
    rings(p, t, [cx, foot + half * 0.35], [half * 2.4, half * 0.5], 10.0, out);
}

pub fn water(kind: Kind, p: &Params, t: f64, out: &mut Vec<Shape>) {
    let surface = p.ground * p.height;
    match kind {
        Kind::Sea => sea(p, t, out),
        Kind::Waterfall => waterfall(p, t, out),
        Kind::Ripples => {
            rings(p, t, [p.width * 0.5, surface], [p.width * 0.42, p.height * 0.16], 9.0, out)
        }
        _ => {
            let (c, r) =
                ([p.width * 0.5, surface], [p.width * 0.36 * p.size, p.height * 0.13 * p.size]);
            // An uneven pool.
            let points = (0..80)
                .map(|k| {
                    let a = TAU * f64::from(k) / 80.0;
                    let wob = 1.0 + 0.16 * noise(libm::cos(a) * 2.3, libm::sin(a) * 2.3, p.seed);
                    [
                        (c[0] + libm::cos(a) * r[0] * wob) as f32,
                        (c[1] + libm::sin(a) * r[1] * wob) as f32,
                    ]
                })
                .collect();
            let mut pool = Shape::fill(0, 0.9, points);
            pool.outline = true;
            out.push(pool);
            rings(p, t, c, r, 12.0, out);
            let rain = Params { amount: p.amount * 0.5, ..*p };
            falling::rain(Kind::Rain, &rain, t, out);
        }
    }
}
