//! Brushes on a dense mesh: one dab per call.

use crate::math::*;
use crate::mesh::Mesh;

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Brush {
    Draw,
    Smooth,
    Grab,
    Inflate,
    Pinch,
    Flatten,
}

pub struct Dab {
    pub brush: Brush,
    /// Where, in the object's space.
    pub at: V3,
    pub radius: f64,
    pub strength: f64,
    /// Grab: how far to pull.
    pub pull: V3,
    /// Do the same on the other side of this axis.
    pub mirror: Option<usize>,
}

pub fn dab(m: &mut Mesh, d: &Dab) {
    one(m, d, d.at, d.pull);
    if let Some(axis) = d.mirror {
        let flip = |mut v: V3| {
            v[axis] = -v[axis];
            v
        };
        // A dab on the mirror is not made twice.
        if d.at[axis].abs() > d.radius * 0.05 {
            one(m, d, flip(d.at), flip(d.pull));
        }
    }
}

fn one(m: &mut Mesh, d: &Dab, at: V3, pull: V3) {
    let r = d.radius.max(1e-6);
    let mut near: Vec<(usize, f64)> = Vec::new();
    for (i, p) in m.pos.iter().enumerate() {
        let t = dist(f64s(*p), at) / r;
        if t < 1.0 {
            let w = 1.0 - t * t;
            near.push((i, w * w));
        }
    }
    if near.is_empty() {
        return;
    }
    let normals = m.vert_normals();
    let sum: f64 = near.iter().map(|n| n.1).sum();
    let mean = |f: &dyn Fn(usize) -> V3| {
        mul(near.iter().fold([0.0; 3], |s, &(i, w)| add(s, mul(f(i), w))), 1.0 / sum)
    };
    let normal = norm(mean(&|i| normals[i]));
    let centre = mean(&|i| f64s(m.pos[i]));
    let s = d.strength;
    match d.brush {
        Brush::Smooth => {
            let mut w = vec![0.0; m.pos.len()];
            for &(i, k) in &near {
                w[i] = k;
            }
            crate::edit::smooth(m, &w, s, 2);
        }
        _ => {
            for &(i, w) in &near {
                let p = f64s(m.pos[i]);
                let move_by = match d.brush {
                    Brush::Draw => mul(normal, s * r * 0.2 * w),
                    Brush::Inflate => mul(normals[i], s * r * 0.2 * w),
                    Brush::Grab => mul(pull, w * s),
                    Brush::Pinch => {
                        let to = sub(centre, p);
                        let flat = sub(to, mul(normal, dot(to, normal)));
                        mul(flat, (s * 0.5 * w).clamp(-1.0, 1.0))
                    }
                    Brush::Flatten => {
                        mul(normal, -dot(sub(p, centre), normal) * (s * w).clamp(-1.0, 1.0))
                    }
                    Brush::Smooth => [0.0; 3],
                };
                m.pos[i] = f32s(add(p, move_by));
            }
        }
    }
}
