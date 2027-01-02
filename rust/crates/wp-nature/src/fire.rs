//! Fire: a rising noise field in the shape of a flame, cut at a few levels.

use crate::noise::{Field, fract, noise, rnd, smooth};
use crate::{Kind, Params, Shape};

pub fn fire(kind: Kind, p: &Params, t: f64, out: &mut Vec<Shape>) {
    let (wide, high, tongues) = match kind {
        Kind::Torch => (0.14, 0.34, 1),
        Kind::Campfire => (0.34, 0.46, 3),
        _ => (0.9, 0.62, 7),
    };
    let w = wide * p.height * p.size;
    let h = high * p.height * p.size * (0.75 + 0.25 * p.amount.min(2.0));
    let (cx, base) = (p.width * 0.5, p.ground * p.height);
    let t = t * p.speed;
    let k = if kind == Kind::Blaze { 6.0 } else { 3.0 } / w;
    let seed = p.seed;
    let lean = p.wind * 0.45;
    // How far a point is inside the flame; positive inside.
    let field = move |x: f64, y: f64| {
        let up = (base - y) / h; // 0 at the base, 1 at the top
        if !(-0.3..=1.5).contains(&up) {
            return -1.0;
        }
        let dx = x - cx - lean * h * up * up;
        // Rises faster the higher it is.
        let v = (base - y) * k - t * 4.2;
        let warp = noise(dx * k * 0.6, v * 0.5, seed ^ 5) * w * 0.17 * up.max(0.0);
        let dx = dx + warp;
        // A round foot and a pointed top, split into tongues.
        let point = if tongues > 1 { 0.5 } else { 0.6 };
        let taper = (1.0 - up.max(0.0) * if tongues > 1 { 0.85 } else { 1.0 }).max(0.0);
        let half = w * 0.5 * taper.powf(point) * smooth((up + 0.22) * 4.0);
        let mut d = half - dx.abs();
        if tongues > 1 {
            let lane =
                (dx / w + 0.5) * f64::from(tongues) + noise(up * 2.5 - t * 3.0, 11.0, seed) * 0.35;
            let lick = noise(lane.floor() * 7.3, t * 2.6, seed ^ 9);
            let tip = 0.75 + 0.35 * lick;
            let mid = 1.0 - (fract(lane) - 0.5).abs() * 1.7;
            let reach = (tip * mid.max(0.0) - up) * h * 0.45;
            d = d.min(reach.max((0.3 - up) * h * 0.7));
        }
        let n = noise(dx * k * 1.5, v * 0.9, seed) * 0.65
            + noise(dx * k * 3.1, v * 1.8, seed ^ 1) * 0.35;
        d / (w.min(h * 0.8) * 0.5) + n * (0.16 + 0.6 * up.clamp(0.0, 1.0))
            - (up - 0.7).max(0.0) * 1.6
    };
    let area = [cx - w * 0.85, base - h * 1.35, cx + w * 0.85, base + h * 0.25];
    let cell = (p.height / 240.0).min(w / 26.0);
    let outer = Field::new(area, cell, field);
    let levels: &[f32] = match p.tones {
        2 => &[0.08, 0.5],
        3 => &[0.08, 0.34, 0.64],
        _ => &[0.08, 0.28, 0.5, 0.74],
    };
    for (tone, &level) in levels.iter().enumerate() {
        // The inner tones sit lower, as the heart of a flame does.
        let sink = tone as f32 * (h * 0.035) as f32;
        for mut points in outer.outlines(level) {
            for q in &mut points {
                q[1] += sink;
            }
            let mut s = Shape::fill(tone as u8, 1.0, points);
            s.outline = tone == 0;
            out.push(s);
        }
    }
    // Sparks that leave the flame.
    let sparks = (p.amount * if kind == Kind::Torch { 7.0 } else { 22.0 }) as u32;
    for i in 0..sparks {
        let at = t * (0.6 + rnd(seed, i, 2)) + rnd(seed, i, 3);
        let life = fract(at);
        let turn = (at.floor() as i64 as u32).wrapping_mul(53).wrapping_add(i);
        let x = cx
            + (rnd(seed, turn, 4) - 0.5) * w * 0.7
            + lean * h * life
            + noise(at * 3.0, f64::from(i), seed) * w * 0.2;
        let y = base - h * (0.35 + 1.1 * life);
        let r = (p.height / 1080.0) * 7.0 * (1.0 - life) * p.size.sqrt();
        let (x, y, r) = (x as f32, y as f32, r as f32);
        out.push(Shape::fill(
            (1 + i % (p.tones - 1)) as u8,
            1.0,
            vec![[x, y - r * 1.8], [x + r * 0.7, y], [x, y + r], [x - r * 0.7, y]],
        ));
    }
}
