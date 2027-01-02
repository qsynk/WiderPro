//! Rain and snow: every drop has its own hashed place, depth and moment.

use crate::noise::{fract, noise, rnd};
use crate::{Kind, Params, Shape};

/// A drop or stroke, thick at its head and thin at its tail.
fn streak(head: [f64; 2], way: [f64; 2], len: f64, width: f64) -> Vec<[f32; 2]> {
    let side = [-way[1] * width * 0.5, way[0] * width * 0.5];
    let tail = [head[0] - way[0] * len, head[1] - way[1] * len];
    let nose = [head[0] + way[0] * width, head[1] + way[1] * width];
    [tail, [head[0] + side[0], head[1] + side[1]], nose, [head[0] - side[0], head[1] - side[1]]]
        .iter()
        .map(|q| [q[0] as f32, q[1] as f32])
        .collect()
}

pub fn rain(kind: Kind, p: &Params, t: f64, out: &mut Vec<Shape>) {
    let (count, length, fall, slant) = match kind {
        Kind::Drizzle => (220.0, 0.035, 0.75, 0.05),
        Kind::Storm => (650.0, 0.14, 2.3, 0.38),
        _ => (380.0, 0.085, 1.5, 0.12),
    };
    let unit = p.height / 1080.0;
    let floor = p.ground * p.height;
    let splashes = kind == Kind::RainGround;
    let bottom = if splashes { floor } else { p.height };
    // Gusts: the wind leans all drops together.
    let gust = noise(t * 0.7, 3.0, p.seed) * if kind == Kind::Storm { 0.14 } else { 0.05 };
    let lean = slant * if p.wind == 0.0 { 1.0 } else { p.wind.signum() } + p.wind * 0.35 + gust;
    let n = (count * p.amount * (p.width / p.height / 1.78).max(0.3)) as u32;
    for i in 0..n {
        // Three depths: far ones are many, short, thin and slow.
        let depth = (i % 5).min(2);
        let near = [0.5, 0.72, 1.0][depth as usize];
        let speed = fall * near * (0.85 + 0.3 * rnd(p.seed, i, 1)) * p.speed;
        let len = length * near * p.size * p.height;
        let span = bottom * (0.82 + 0.18 * near) + len;
        let cycle = speed * p.height / span;
        let at = t * cycle + rnd(p.seed, i, 2);
        let turn = at.floor() as i64 as u32;
        let phase = fract(at);
        let y = phase * span - len * 0.5;
        let across = p.width * (1.0 + 2.0 * lean.abs());
        let x0 = rnd(p.seed, i.wrapping_add(turn.wrapping_mul(7919)), 3) * across
            - if lean > 0.0 { p.width * 2.0 * lean.abs() } else { 0.0 };
        let x = x0 + lean * y;
        let norm = (1.0 + lean * lean).sqrt();
        let way = [lean / norm, 1.0 / norm];
        let tone = depth.min(p.tones - 1) as u8;
        let width = (1.6 + 2.6 * near * near) * unit * p.size.sqrt();
        out.push(Shape::fill(
            tone,
            [0.55, 0.75, 0.95][depth as usize],
            streak([x, y], way, len, width),
        ));
    }
    if splashes || kind == Kind::Storm {
        splash(
            p,
            t,
            if splashes { floor } else { p.height * 0.985 },
            if splashes { 90.0 } else { 40.0 },
            out,
        );
    }
}

/// Little crowns where drops land, each lasting a few drawings.
pub fn splash(p: &Params, t: f64, floor: f64, count: f64, out: &mut Vec<Shape>) {
    let unit = p.height / 1080.0;
    for i in 0..(count * p.amount) as u32 {
        let at = t * (2.4 + rnd(p.seed, i, 11)) * p.speed.max(0.1) + rnd(p.seed, i, 12);
        let turn = (at.floor() as i64 as u32).wrapping_mul(31).wrapping_add(i);
        let life = fract(at) * 2.2;
        if life >= 1.0 {
            continue;
        }
        let x = rnd(p.seed, turn, 13) * p.width;
        let deep = rnd(p.seed, turn, 14);
        let y = floor + deep * (p.height - floor) * 0.8;
        let r = (10.0 + 22.0 * deep) * unit * p.size * (0.4 + life);
        let w = ((1.0 - life) * (2.0 + 2.0 * deep) * unit) as f32 + 0.6;
        // A flat ring that opens, and two or three drops thrown up.
        let ring: Vec<[f32; 2]> = (0..=14)
            .map(|k| {
                let a = std::f64::consts::PI * (0.08 + 0.84 * f64::from(k) / 14.0);
                [(x + libm::cos(a) * r) as f32, (y + libm::sin(a) * r * 0.3) as f32]
            })
            .collect();
        out.push(Shape::line((p.tones - 1) as u8, 0.9, w, ring));
        for side in [-1.0, 0.15, 1.0] {
            let h = r * 1.2 * life * (1.0 - life) * 2.5;
            let q = [x + side * r * (0.4 + life * 0.6), y - h];
            let way = [side * 0.5, -1.0 + 2.0 * life];
            let l = (way[0] * way[0] + way[1] * way[1]).sqrt().max(1e-6);
            out.push(Shape::fill(
                (p.tones - 1) as u8,
                (1.0 - life) as f32,
                streak(
                    q,
                    [way[0] / l, way[1] / l],
                    r * 0.45 * (1.0 - life),
                    3.2 * unit * (1.0 - life * 0.5),
                ),
            ));
        }
    }
}

pub fn snow(kind: Kind, p: &Params, t: f64, out: &mut Vec<Shape>) {
    let blizzard = kind == Kind::Blizzard;
    let (count, fall, drift) = if blizzard { (900.0, 0.35, 0.75) } else { (260.0, 0.12, 0.02) };
    let unit = p.height / 1080.0;
    let lean = p.wind * 0.6 + drift * if p.wind < 0.0 { -1.0 } else { 1.0 };
    let n = (count * p.amount * (p.width / p.height / 1.78).max(0.3)) as u32;
    for i in 0..n {
        let depth = (i % 7).min(2);
        let near = [0.45, 0.7, 1.0][depth as usize];
        let r = (2.2 + 5.5 * near * near * (0.6 + 0.8 * rnd(p.seed, i, 5))) * unit * p.size;
        let span = p.height + 4.0 * r;
        let y =
            fract(t * fall * near * p.speed * p.height / span + rnd(p.seed, i, 6)) * span - 2.0 * r;
        let sway = noise(t * 0.8 + f64::from(i), y / p.height * 3.0, p.seed) * 40.0 * near * unit;
        let x = fract(
            (rnd(p.seed, i, 7) * p.width + lean * p.speed * t * near * p.height + sway)
                / (p.width + 40.0),
        ) * (p.width + 40.0)
            - 20.0;
        let tone = depth.min(p.tones - 1) as u8;
        // Near flakes are uneven, blown ones stretched along the wind.
        let sides = if depth == 2 { 9 } else { 6 };
        let long = if blizzard { 1.0 + 2.2 * near } else { 1.0 };
        let angle = libm::atan2(fall, lean);
        let (ca, sa) = (libm::cos(angle), libm::sin(angle));
        let points = (0..sides)
            .map(|k| {
                let a = std::f64::consts::TAU * f64::from(k) / f64::from(sides);
                let rr = r * (0.78 + 0.35 * rnd(p.seed, i, 20 + k));
                let (u, v) = (libm::cos(a) * rr * long, libm::sin(a) * rr);
                if blizzard {
                    [(x + u * ca - v * sa) as f32, (y + u * sa + v * ca) as f32]
                } else {
                    [(x + u) as f32, (y + v) as f32]
                }
            })
            .collect();
        let mut s = Shape::fill(tone, [0.6, 0.8, 1.0][depth as usize], points);
        s.outline = depth == 2 && !blizzard;
        out.push(s);
    }
}
