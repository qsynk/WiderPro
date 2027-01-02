use super::*;
use std::collections::VecDeque;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct Weights {
    // Zero is the unbound drawing, joints are numbered from one.
    pub first: u32,
    pub second: u32,
    pub mix: f64,
    pub amount: f64,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Grid {
    pub origin: Point,
    pub dx: f64,
    pub dy: f64,
    pub width: i32,
    pub height: i32,
}
impl Grid {
    pub fn count(self) -> Option<usize> {
        let n = i64::from(self.width) * i64::from(self.height);
        (self.width > 1
            && self.height > 1
            && n <= 4_000_000
            && self.dx > 0.
            && self.dy > 0.
            && self.dx <= 1e7
            && self.dy <= 1e7
            && self.origin.valid())
        .then_some(n as usize)
    }
    pub fn point(self, i: usize) -> Point {
        self.origin
            + Point {
                x: (i % self.width as usize) as f64 * self.dx,
                y: (i / self.width as usize) as f64 * self.dy,
            }
    }
}
fn neighbours(i: usize, w: usize, n: usize) -> impl Iterator<Item = usize> {
    [
        (i % w != 0).then(|| i - 1),
        (i % w != w - 1).then_some(i + 1),
        i.checked_sub(w),
        (i + w < n).then_some(i + w),
    ]
    .into_iter()
    .flatten()
}
/// Seed the occupied cells along each segment. A wave can only advance
/// through connected paint. Keep the strongest two arrivals at each vertex.
pub fn bind(bones: &[Bone], g: Grid, mask: &[u8]) -> Option<Vec<Weights>> {
    let n = g.count()?;
    if mask.len() != n || !valid(bones) {
        return None;
    }
    let w = g.width as usize;
    let mut out = vec![Weights::default(); n];
    let mut distance = vec![u32::MAX; n];
    let mut queue = VecDeque::new();
    let mut touched = Vec::new();
    for (j, b) in bones.iter().enumerate() {
        let edge = b.b - b.a;
        let steps = ((edge.x / g.dx).abs().max((edge.y / g.dy).abs()) * 2.)
            .ceil()
            .clamp(1., 100000.) as usize;
        for k in 0..=steps {
            let v = b.a + edge * (k as f64 / steps as f64) - g.origin;
            let x = libm::round(v.x / g.dx) as i32;
            let y = libm::round(v.y / g.dy) as i32;
            if !(0..g.width).contains(&x) || !(0..g.height).contains(&y) {
                continue;
            }
            let i = y as usize * w + x as usize;
            if mask[i] != 0 && distance[i] == u32::MAX {
                distance[i] = 0;
                queue.push_back(i);
            }
        }
        let unit = g.dx.min(g.dy);
        while let Some(i) = queue.pop_front() {
            touched.push(i);
            let d = f64::from(distance[i]) * unit;
            let strength = 1. - (d / (b.radius * 2. + unit)).min(1.);
            let weight = strength * strength * (3. - 2. * strength);
            let a = &mut out[i];
            if weight > a.amount {
                a.second = a.first;
                a.mix = a.amount;
                a.first = j as u32 + 1;
                a.amount = weight;
            } else if weight > a.mix {
                a.second = j as u32 + 1;
                a.mix = weight;
            }
            if strength > 0. {
                for k in neighbours(i, w, n) {
                    if mask[k] != 0 && distance[k] == u32::MAX {
                        distance[k] = distance[i] + 1;
                        queue.push_back(k);
                    }
                }
            }
        }
        for i in touched.drain(..) {
            distance[i] = u32::MAX;
        }
    }
    for (i, a) in out.iter_mut().enumerate() {
        if mask[i] != 0 {
            queue.push_back(i);
            distance[i] = 0;
        }
        if a.amount > 0. {
            let ratio = a.mix / a.amount;
            a.mix = ratio.powi(4) / (1. + ratio.powi(4));
            a.amount = (a.amount * 2.).min(1.);
        }
    }
    // Extend outwards only after solving, for the mesh fringe at the silhouette.
    while let Some(i) = queue.pop_front() {
        if distance[i] >= 2 {
            continue;
        }
        for k in neighbours(i, w, n) {
            if distance[k] == u32::MAX {
                distance[k] = distance[i] + 1;
                out[k] = out[i];
                queue.push_back(k);
            }
        }
    }
    Some(out)
}

/// Blend rigid motions with a normalised half-angle rotor. A point rotating
/// about a common elbow stays on its circle, even with equal weights.
pub fn deform(bones: &[Bone], poses: &[Pose], p: Point, w: Weights) -> Option<Point> {
    if w.first == 0 || w.amount == 0. {
        return Some(p);
    }
    let i = w.first as usize - 1;
    let a = *poses.get(i)?;
    let mut result = a.map(bones.get(i)?, p);
    if w.second != 0 && w.mix > 0. {
        let j = w.second as usize - 1;
        let b = *poses.get(j)?;
        let next = b.map(bones.get(j)?, p);
        let t = w.mix;
        let z = unit(wrap(b.turn - a.turn) * 0.5);
        let h = Point { x: 1. - t, y: 0. } + z * t;
        let ratio = z.complex(Point { x: h.x, y: -h.y }) * (t / h.dot(h));
        // Divide the dual translation by the conjugate of the blended rotor.
        result = result + (next - result).complex(Point { x: ratio.x, y: -ratio.y });
    }
    Some(p + (result - p) * w.amount)
}
