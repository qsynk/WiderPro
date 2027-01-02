//! Drawing-local coordinates. Joint turns are clockwise radians relative to rest.
use libm::{acos, atan2, cos, sin, sqrt};
use std::f64::consts::PI;
mod bind;
pub use bind::*;
pub mod mesh;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Point {
    pub x: f64,
    pub y: f64,
}
impl std::ops::Add for Point {
    type Output = Self;
    fn add(self, b: Self) -> Self {
        Self { x: self.x + b.x, y: self.y + b.y }
    }
}
impl std::ops::Sub for Point {
    type Output = Self;
    fn sub(self, b: Self) -> Self {
        Self { x: self.x - b.x, y: self.y - b.y }
    }
}
impl std::ops::Mul<f64> for Point {
    type Output = Self;
    fn mul(self, b: f64) -> Self {
        Self { x: self.x * b, y: self.y * b }
    }
}
impl Point {
    pub fn norm(self) -> f64 {
        sqrt(self.dot(self))
    }
    fn dot(self, b: Self) -> f64 {
        self.x * b.x + self.y * b.y
    }
    fn angle(self) -> f64 {
        atan2(self.y, self.x)
    }
    fn rotate(self, a: f64) -> Self {
        self.complex(unit(a))
    }
    fn complex(self, z: Self) -> Self {
        Self { x: self.x * z.x - self.y * z.y, y: self.x * z.y + self.y * z.x }
    }
    pub fn valid(self) -> bool {
        self.x.abs() <= 1e8 && self.y.abs() <= 1e8
    }
}
fn unit(a: f64) -> Point {
    Point { x: cos(a), y: sin(a) }
}
fn wrap(a: f64) -> f64 {
    atan2(sin(a), cos(a))
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Bone {
    pub a: Point,
    pub b: Point,
    pub parent: i32,
    pub order: i32,
    pub radius: f64,
    pub low: f64,
    pub high: f64,
    pub turn: f64,
    pub scale: f64,
}
#[repr(C)]
#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub struct Pose {
    pub a: Point,
    pub b: Point,
    pub turn: f64,
    pub scale: f64,
}
impl Pose {
    pub fn map(self, b: &Bone, p: Point) -> Point {
        let d = b.b - b.a;
        let v = p - b.a;
        self.a + (v + d * ((self.scale - 1.) * v.dot(d) / d.dot(d))).rotate(self.turn)
    }
}
pub fn valid(bones: &[Bone]) -> bool {
    bones.len() <= 512
        && bones.iter().enumerate().all(|(i, b)| {
            b.a.valid()
                && b.b.valid()
                && (b.b - b.a).norm() > 1e-5
                && (-1..i as i32).contains(&b.parent)
                && (0.001..=1e6).contains(&b.radius)
                && b.low >= -PI
                && b.high <= PI
                && b.low <= b.high
                && b.turn.abs() <= 1e5
                && (0.01..=100.).contains(&b.scale)
        })
}
fn forward(bones: &[Bone], out: &mut [Pose], first: usize) {
    for i in first..bones.len() {
        let b = bones[i];
        let (a, parent) = if let Ok(j) = usize::try_from(b.parent) {
            let p = out[j];
            (p.map(&bones[j], b.a), p.turn)
        } else {
            (b.a, 0.)
        };
        let turn = parent + b.turn.clamp(b.low, b.high);
        out[i] = Pose { a, b: a + (b.b - b.a).rotate(turn) * b.scale, turn, scale: b.scale };
    }
}
pub fn pose(bones: &[Bone]) -> Option<Vec<Pose>> {
    if !valid(bones) {
        return None;
    }
    let mut out = vec![Pose::default(); bones.len()];
    forward(bones, &mut out, 0);
    Some(out)
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct Pin {
    pub goal: Point,
    pub end: i32,
    pub links: i32,
    pub bend: i32,
    pub stretch: i32,
    pub first: i32,
    pub last: i32,
}
/// Solve a connected two-link limb analytically. For longer or offset links
/// use bounded cyclic descent, always visiting the same joints in the same order.
pub fn reach(bones: &mut [Bone], p: Pin, frame: i32) -> Option<Vec<Pose>> {
    let mut out = pose(bones)?;
    let end = usize::try_from(p.end).ok()?;
    if end >= bones.len() || !p.goal.valid() || p.links < 1 || p.first > p.last {
        return None;
    }
    if !(p.first..=p.last).contains(&frame) {
        return Some(out);
    }
    let mut chain = vec![end];
    let mut root = end;
    while chain.len() < p.links as usize && bones[root].parent >= 0 {
        root = bones[root].parent as usize;
        chain.push(root);
    }
    let origin = out[root].a;
    let aim = p.goal - origin;
    let reach = aim.norm();
    let sign = if p.bend < 0 { -1. } else { 1. };
    let length = |i: usize| (out[i].b - out[i].a).norm();
    let total: f64 = chain.iter().copied().map(length).sum();
    if p.stretch != 0 && reach > total {
        for &i in &chain {
            bones[i].scale = (bones[i].scale * reach / total).min(100.);
        }
        forward(bones, &mut out, root);
    }
    if chain.len() == 2 && (bones[root].b - bones[end].a).norm() < 1e-5 {
        let a = (out[root].b - origin).norm();
        let b = (out[end].b - out[end].a).norm();
        let theta = sign * acos(((reach * reach - a * a - b * b) / (2. * a * b)).clamp(-1., 1.));
        let rest = (bones[end].b - bones[end].a).angle() - (bones[root].b - bones[root].a).angle();
        let j = &mut bones[end];
        j.turn = wrap(theta - rest).clamp(j.low, j.high);
        let actual = rest + j.turn;
        let heading = aim.angle() - atan2(b * sin(actual), a + b * cos(actual));
        let delta = heading - (out[root].b - origin).angle();
        let r = &mut bones[root];
        r.turn = wrap(r.turn + delta).clamp(r.low, r.high);
        forward(bones, &mut out, root);
        return Some(out);
    }
    if chain.len() > 2 && (out[end].b - origin).norm() > total - 1e-6 && reach < total {
        let j = &mut bones[chain[1]];
        j.turn = (j.turn + sign * 0.15).clamp(j.low, j.high);
        forward(bones, &mut out, root);
    }
    for _ in 0..40 {
        for &i in &chain {
            let d = out[end].b - out[i].a;
            let goal = p.goal - out[i].a;
            if d.norm() < 1e-9 || goal.norm() < 1e-9 {
                continue;
            }
            let j = &mut bones[i];
            j.turn = wrap(j.turn + goal.angle() - d.angle()).clamp(j.low, j.high);
            forward(bones, &mut out, i);
        }
        if (out[end].b - p.goal).norm() < 1e-6 {
            break;
        }
    }
    Some(out)
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct Spring {
    pub stiffness: f64,
    pub damping: f64,
    pub gravity: f64,
    pub wind: f64,
}
/// Verlet integration with an inextensible link and a spring towards the keyed pose.
pub fn step(
    b: &Bone,
    goal: Pose,
    previous: Point,
    current: Point,
    s: Spring,
    dt: f64,
) -> Option<f64> {
    if !previous.valid()
        || !current.valid()
        || !goal.a.valid()
        || !goal.b.valid()
        || !(0.0..=1.).contains(&s.damping)
        || !(0.0..=10000.).contains(&s.stiffness)
        || !(0.0..=1.).contains(&dt)
        || !(s.wind.abs() <= 1e6 && s.gravity.abs() <= 1e6)
    {
        return None;
    }
    let accel = (goal.b - current) * s.stiffness + Point { x: s.wind, y: s.gravity };
    let next = current + (current - previous) * (1. - s.damping) + accel * (dt * dt);
    let delta = wrap((next - goal.a).angle() - (goal.b - goal.a).angle());
    if !b.low.is_finite() || !b.high.is_finite() || b.low > b.high {
        return None;
    }
    Some((b.turn + delta).clamp(b.low, b.high))
}
