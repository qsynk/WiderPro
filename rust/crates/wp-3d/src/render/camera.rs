//! From the world to the picture and back.

use crate::math::*;
use crate::model::Camera;

#[derive(Clone, Copy, Debug)]
pub struct Lens {
    pub eye: V3,
    pub right: V3,
    pub up: V3,
    /// The way the camera looks.
    pub ahead: V3,
    /// Pixels per metre at 1 m (perspective) or everywhere (orthographic).
    pub scale: f64,
    pub ortho: bool,
    /// Where the camera axis meets the picture, pixels.
    pub centre: V2,
    pub near: f64,
    pub far: f64,
    pub width: usize,
    pub height: usize,
}

impl Lens {
    pub fn new(c: &Camera, width: usize, height: usize) -> Lens {
        let mut ahead = norm(sub(c.target, c.eye));
        if ahead == [0.0; 3] {
            ahead = [0.0, 0.0, -1.0];
        }
        let mut shift = c.shift;
        let ortho = c.ortho > 0.0;
        let scale =
            if ortho { height as f64 / c.ortho } else { height as f64 * c.lens.max(1.0) / 24.0 };
        if c.upright && !ortho {
            // Level the camera and move the picture to the target instead.
            let level = [ahead[0], 0.0, ahead[2]];
            if len(level) > 1e-6 {
                ahead = norm(level);
                let to = sub(c.target, c.eye);
                let depth = dot(to, ahead).max(1e-6);
                shift[1] += scale * to[1] / depth / height as f64;
            }
        }
        let world_up =
            if ahead[1].abs() > 0.999 { [0.0, 0.0, -ahead[1].signum()] } else { [0.0, 1.0, 0.0] };
        let mut right = norm(cross(ahead, world_up));
        let mut up = cross(right, ahead);
        if c.roll != 0.0 {
            let turn = Quat::axis(ahead, c.roll);
            right = turn.rotate(right);
            up = turn.rotate(up);
        }
        let h = height as f64;
        Lens {
            eye: c.eye,
            right,
            up,
            ahead,
            scale,
            ortho,
            centre: [width as f64 * 0.5 - shift[0] * h, h * 0.5 + shift[1] * h],
            near: 0.02,
            far: 10_000.0,
            width,
            height,
        }
    }

    /// Right, up and distance ahead.
    pub fn view(&self, p: V3) -> V3 {
        let d = sub(p, self.eye);
        [dot(d, self.right), dot(d, self.up), dot(d, self.ahead)]
    }

    /// The pixel of a point already in camera space (distance above zero).
    pub fn screen(&self, v: V3) -> V2 {
        let k = if self.ortho { self.scale } else { self.scale / v[2] };
        [self.centre[0] + v[0] * k, self.centre[1] - v[1] * k]
    }

    /// Larger is nearer; changes evenly across a flat face on the screen.
    pub fn depth(&self, distance: f64) -> f32 {
        if self.ortho {
            ((self.far - distance) / (self.far - self.near)) as f32
        } else {
            (self.near / distance) as f32
        }
    }

    /// The ray through a pixel: start and unit direction.
    pub fn ray(&self, x: f64, y: f64) -> (V3, V3) {
        let u = (x - self.centre[0]) / self.scale;
        let v = (self.centre[1] - y) / self.scale;
        if self.ortho {
            (add(self.eye, add(mul(self.right, u), mul(self.up, v))), self.ahead)
        } else {
            (self.eye, norm(add(self.ahead, add(mul(self.right, u), mul(self.up, v)))))
        }
    }

    /// Pixels that one metre spans at this distance.
    pub fn pixels_per_metre(&self, distance: f64) -> f64 {
        if self.ortho { self.scale } else { self.scale / distance.max(self.near) }
    }
}
