//! Vectors, matrices and rotations. All trigonometry goes through `libm`, so
//! that the same operations give the same numbers on every system.

pub type V2 = [f64; 2];
pub type V3 = [f64; 3];

pub const PI: f64 = std::f64::consts::PI;

pub fn rad(degrees: f64) -> f64 {
    degrees * (PI / 180.0)
}
pub fn deg(radians: f64) -> f64 {
    radians * (180.0 / PI)
}
pub fn sin(a: f64) -> f64 {
    libm::sin(a)
}
pub fn cos(a: f64) -> f64 {
    libm::cos(a)
}
pub fn tan(a: f64) -> f64 {
    libm::tan(a)
}
pub fn atan2(y: f64, x: f64) -> f64 {
    libm::atan2(y, x)
}
pub fn acos(a: f64) -> f64 {
    libm::acos(a.clamp(-1.0, 1.0))
}
pub fn asin(a: f64) -> f64 {
    libm::asin(a.clamp(-1.0, 1.0))
}

pub fn add(a: V3, b: V3) -> V3 {
    [a[0] + b[0], a[1] + b[1], a[2] + b[2]]
}
pub fn sub(a: V3, b: V3) -> V3 {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
pub fn mul(a: V3, s: f64) -> V3 {
    [a[0] * s, a[1] * s, a[2] * s]
}
pub fn had(a: V3, b: V3) -> V3 {
    [a[0] * b[0], a[1] * b[1], a[2] * b[2]]
}
pub fn dot(a: V3, b: V3) -> f64 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}
pub fn cross(a: V3, b: V3) -> V3 {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}
pub fn len(a: V3) -> f64 {
    dot(a, a).sqrt()
}
pub fn dist(a: V3, b: V3) -> f64 {
    len(sub(a, b))
}
pub fn norm(a: V3) -> V3 {
    let l = len(a);
    if l > 1e-12 { mul(a, 1.0 / l) } else { [0.0; 3] }
}
pub fn lerp(a: V3, b: V3, t: f64) -> V3 {
    [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t]
}
/// Any unit vector at right angles to `a`.
pub fn perpendicular(a: V3) -> V3 {
    let other = if a[0].abs() < 0.9 { [1.0, 0.0, 0.0] } else { [0.0, 1.0, 0.0] };
    norm(cross(a, other))
}
pub fn f32s(a: V3) -> [f32; 3] {
    [a[0] as f32, a[1] as f32, a[2] as f32]
}
pub fn f64s(a: [f32; 3]) -> V3 {
    [a[0] as f64, a[1] as f64, a[2] as f64]
}

/// An affine transform: `p' = m * p + t`.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Xf {
    /// Rows of the 3 x 3 part.
    pub m: [V3; 3],
    pub t: V3,
}

impl Default for Xf {
    fn default() -> Self {
        Xf::ID
    }
}

impl Xf {
    pub const ID: Xf = Xf { m: [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]], t: [0.0; 3] };

    pub fn point(&self, p: V3) -> V3 {
        add(self.dir(p), self.t)
    }
    pub fn dir(&self, p: V3) -> V3 {
        [dot(self.m[0], p), dot(self.m[1], p), dot(self.m[2], p)]
    }
    /// `self` after `first`.
    pub fn then_of(&self, first: &Xf) -> Xf {
        let col = |j: usize| [first.m[0][j], first.m[1][j], first.m[2][j]];
        let c = [col(0), col(1), col(2)];
        let row = |r: V3| [dot(r, c[0]), dot(r, c[1]), dot(r, c[2])];
        Xf { m: [row(self.m[0]), row(self.m[1]), row(self.m[2])], t: self.point(first.t) }
    }
    pub fn translate(t: V3) -> Xf {
        Xf { t, ..Xf::ID }
    }
    pub fn scale(s: V3) -> Xf {
        Xf { m: [[s[0], 0.0, 0.0], [0.0, s[1], 0.0], [0.0, 0.0, s[2]]], t: [0.0; 3] }
    }
    pub fn quat(q: Quat) -> Xf {
        let [x, y, z, w] = q.0;
        Xf {
            m: [
                [1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - z * w), 2.0 * (x * z + y * w)],
                [2.0 * (x * y + z * w), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - x * w)],
                [2.0 * (x * z - y * w), 2.0 * (y * z + x * w), 1.0 - 2.0 * (x * x + y * y)],
            ],
            t: [0.0; 3],
        }
    }
    pub fn trs(t: V3, q: Quat, s: V3) -> Xf {
        let mut r = Xf::quat(q);
        for row in &mut r.m {
            *row = had(*row, s);
        }
        r.t = t;
        r
    }
    pub fn det(&self) -> f64 {
        dot(self.m[0], cross(self.m[1], self.m[2]))
    }
    /// The transform that undoes this one; identity when it cannot be undone.
    pub fn inverse(&self) -> Xf {
        let d = self.det();
        if d.abs() < 1e-18 {
            return Xf::ID;
        }
        let [a, b, c] = self.m;
        let c0 = mul(cross(b, c), 1.0 / d);
        let c1 = mul(cross(c, a), 1.0 / d);
        let c2 = mul(cross(a, b), 1.0 / d);
        let mut r = Xf {
            m: [[c0[0], c1[0], c2[0]], [c0[1], c1[1], c2[1]], [c0[2], c1[2], c2[2]]],
            t: [0.0; 3],
        };
        r.t = mul(r.dir(self.t), -1.0);
        r
    }
    /// For normals: the inverse transpose of the 3 x 3 part.
    pub fn normal_matrix(&self) -> Xf {
        let i = self.inverse();
        Xf {
            m: [
                [i.m[0][0], i.m[1][0], i.m[2][0]],
                [i.m[0][1], i.m[1][1], i.m[2][1]],
                [i.m[0][2], i.m[1][2], i.m[2][2]],
            ],
            t: [0.0; 3],
        }
    }
    /// The rotation part, without scale.
    pub fn rotation(&self) -> Quat {
        let col = |j: usize| norm([self.m[0][j], self.m[1][j], self.m[2][j]]);
        let (x, y, mut z) = (col(0), col(1), col(2));
        if self.det() < 0.0 {
            z = mul(z, -1.0);
        }
        Quat::from_columns(x, y, z)
    }
}

/// A rotation (x, y, z, w).
#[derive(Clone, Copy, Debug, PartialEq, serde::Serialize, serde::Deserialize)]
pub struct Quat(pub [f64; 4]);

impl Default for Quat {
    fn default() -> Self {
        Quat::ID
    }
}

impl Quat {
    pub const ID: Quat = Quat([0.0, 0.0, 0.0, 1.0]);

    pub fn axis(axis: V3, degrees: f64) -> Quat {
        let a = norm(axis);
        let h = rad(degrees) * 0.5;
        let s = sin(h);
        Quat([a[0] * s, a[1] * s, a[2] * s, cos(h)])
    }
    /// Degrees about X, then Y, then Z.
    pub fn euler(e: V3) -> Quat {
        Quat::axis([0.0, 0.0, 1.0], e[2])
            .after(Quat::axis([0.0, 1.0, 0.0], e[1]))
            .after(Quat::axis([1.0, 0.0, 0.0], e[0]))
    }
    /// The inverse of [`Quat::euler`].
    pub fn to_euler(self) -> V3 {
        let m = Xf::quat(self).m;
        let sy = -m[2][0];
        if sy.abs() < 0.999_999 {
            [deg(atan2(m[2][1], m[2][2])), deg(asin(sy)), deg(atan2(m[1][0], m[0][0]))]
        } else {
            [deg(atan2(-m[1][2], m[1][1])), deg(asin(sy)), 0.0]
        }
    }
    /// `self` after `first`.
    pub fn after(self, first: Quat) -> Quat {
        let [ax, ay, az, aw] = self.0;
        let [bx, by, bz, bw] = first.0;
        Quat([
            aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz,
        ])
    }
    pub fn conj(self) -> Quat {
        let [x, y, z, w] = self.0;
        Quat([-x, -y, -z, w])
    }
    pub fn normalised(self) -> Quat {
        let l = self.0.iter().map(|v| v * v).sum::<f64>().sqrt();
        if l > 1e-12 { Quat(self.0.map(|v| v / l)) } else { Quat::ID }
    }
    pub fn rotate(self, p: V3) -> V3 {
        Xf::quat(self).dir(p)
    }
    /// The shortest turn that takes direction `a` to direction `b`.
    pub fn between(a: V3, b: V3) -> Quat {
        let (a, b) = (norm(a), norm(b));
        let c = dot(a, b);
        if c < -0.999_999 {
            return Quat::axis(perpendicular(a), 180.0);
        }
        let x = cross(a, b);
        Quat([x[0], x[1], x[2], 1.0 + c]).normalised()
    }
    pub fn slerp(self, other: Quat, t: f64) -> Quat {
        let mut b = other.0;
        let mut c: f64 = (0..4).map(|i| self.0[i] * b[i]).sum();
        if c < 0.0 {
            b = b.map(|v| -v);
            c = -c;
        }
        let (wa, wb) = if c > 0.9995 {
            (1.0 - t, t)
        } else {
            let a = acos(c);
            (sin((1.0 - t) * a) / sin(a), sin(t * a) / sin(a))
        };
        Quat(std::array::from_fn(|i| self.0[i] * wa + b[i] * wb)).normalised()
    }
    /// The rotation whose matrix has these unit columns.
    pub fn from_columns(x: V3, y: V3, z: V3) -> Quat {
        let (m00, m10, m20) = (x[0], x[1], x[2]);
        let (m01, m11, m21) = (y[0], y[1], y[2]);
        let (m02, m12, m22) = (z[0], z[1], z[2]);
        let tr = m00 + m11 + m22;
        let q = if tr > 0.0 {
            let s = (tr + 1.0).sqrt() * 2.0;
            [(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25 * s]
        } else if m00 > m11 && m00 > m22 {
            let s = (1.0 + m00 - m11 - m22).sqrt() * 2.0;
            [0.25 * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s]
        } else if m11 > m22 {
            let s = (1.0 + m11 - m00 - m22).sqrt() * 2.0;
            [(m01 + m10) / s, 0.25 * s, (m12 + m21) / s, (m02 - m20) / s]
        } else {
            let s = (1.0 + m22 - m00 - m11).sqrt() * 2.0;
            [(m02 + m20) / s, (m12 + m21) / s, 0.25 * s, (m10 - m01) / s]
        };
        Quat(q).normalised()
    }
}
