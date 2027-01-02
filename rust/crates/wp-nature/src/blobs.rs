//! Smoke, steam and dust: puffs that rise and swell, drawn as one cloud.

use crate::noise::{Field, fract, noise, rnd, smooth};
use crate::{Kind, Params, Shape};

/// Puff: centre, radius.
pub fn cloud(
    puffs: &[[f64; 3]],
    cell: f64,
    tones: u32,
    seed: u32,
    wobble: f64,
    alpha: f32,
    out: &mut Vec<Shape>,
) {
    if puffs.is_empty() {
        return;
    }
    let mut area = [f64::MAX, f64::MAX, f64::MIN, f64::MIN];
    for &[x, y, r] in puffs {
        area = [
            area[0].min(x - r * 1.3),
            area[1].min(y - r * 1.3),
            area[2].max(x + r * 1.3),
            area[3].max(y + r * 1.3),
        ];
    }
    // Inside a puff: positive. The light comes from above and the left, so
    // each inner tone is the same puffs moved that way and made smaller.
    let level = |shift: f64, shrink: f64| {
        Field::new(area, cell, |x, y| {
            let mut best = -1.0f64;
            for &[cx, cy, r] in puffs {
                let (dx, dy) = (x - (cx - r * shift), y - (cy - r * shift));
                let far = 1.0 - (dx * dx + dy * dy).sqrt() / (r * shrink).max(0.001);
                best = best.max(far);
            }
            best + noise(x / wobble, y / wobble, seed) * 0.1
        })
    };
    for tone in 0..tones.min(3) {
        let t = f64::from(tone);
        for points in level(0.14 * t, 1.0 - 0.25 * t).outlines(0.02) {
            let mut s = Shape::fill(tone as u8, alpha, points);
            s.outline = tone == 0;
            out.push(s);
        }
    }
}

pub fn clouds(kind: Kind, p: &Params, t: f64, out: &mut Vec<Shape>) {
    let (cx, base) = (p.width * 0.5, p.ground * p.height);
    let unit = p.height * p.size;
    let t = t * p.speed;
    let seed = p.seed;
    // How many puffs, how long each lives, how far it climbs and how it swells.
    let (count, life, climb, small, big, spread) = match kind {
        Kind::Chimney => (22.0, 4.2, 0.66, 0.03, 0.14, 0.05),
        Kind::Steam => (14.0, 2.4, 0.38, 0.022, 0.085, 0.14),
        _ => (26.0, 2.6, 0.1, 0.025, 0.1, 0.55),
    };
    let n = ((count * p.amount) as u32).clamp(1, 120);
    let mut puffs = Vec::new();
    for i in 0..n {
        let at = t / life + f64::from(i) / f64::from(n);
        let age = fract(at);
        let turn = (at.floor() as i64 as u32).wrapping_mul(131).wrapping_add(i);
        let grow = small + (big - small) * smooth(age * 1.3);
        // It goes away by shrinking, as drawn smoke does.
        let r =
            unit * grow * (0.75 + 0.5 * rnd(seed, turn, 1)) * (1.0 - smooth((age - 0.72) / 0.28));
        if r < unit * 0.004 {
            continue;
        }
        let side = rnd(seed, turn, 2) - 0.5;
        let sway = noise(age * 3.0, f64::from(turn % 97), seed) * unit * 0.05 * age;
        let (x, y) = if kind == Kind::Dust {
            // Out over the ground from where it was raised.
            let out_to = side.signum()
                * (side.abs() * 2.0).sqrt()
                * spread
                * unit
                * (1.0 - (1.0 - age) * (1.0 - age));
            (
                cx + out_to + p.wind * unit * 0.4 * age + sway,
                base - r * 0.65 - unit * climb * age * rnd(seed, turn, 3),
            )
        } else {
            (
                cx + side * unit * spread
                    + (p.wind + if kind == Kind::Chimney { 0.3 } else { 0.0 })
                        * unit
                        * 0.55
                        * age
                        * age
                    + sway * 2.0,
                base - unit * climb * age.powf(0.85) * (0.9 + 0.2 * rnd(seed, turn, 3)),
            )
        };
        puffs.push([x, y, r]);
    }
    let alpha = if kind == Kind::Steam { 0.75 } else { 1.0 };
    let cell = (p.height / 260.0).max(unit * small / 3.0);
    cloud(&puffs, cell, p.tones, seed, unit * 0.025, alpha, out);
}
