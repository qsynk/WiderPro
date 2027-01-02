//! A drawing doll and a hand, made from numbers, with bones.

use crate::args::Args;
use crate::math::*;
use crate::mesh::{Face, Mesh, SHARP, Weights, edge};
use crate::model::{Bone, Object, Skeleton, Space};
use std::collections::BTreeMap;
use std::sync::Arc;

/// The numbers a figure is made with, and their usual values.
pub const MEASURES: [(&str, f64, f64, f64); 9] = [
    // name, usual, least, most
    ("height", 1.65, 0.2, 10.0),
    ("heads", 7.0, 2.0, 10.0),
    ("shoulders", 1.0, 0.4, 2.0),
    ("waist", 1.0, 0.4, 2.0),
    ("hips", 1.0, 0.4, 2.0),
    ("arms", 1.0, 0.5, 1.6),
    ("legs", 1.0, 0.6, 1.4),
    ("thick", 1.0, 0.4, 2.0),
    ("head", 1.0, 0.6, 1.6),
];

struct Build {
    mesh: Mesh,
    bones: Vec<Bone>,
    /// Each bone's place in the figure's space.
    at: Vec<V3>,
}

impl Build {
    fn bone(&mut self, human: &str, parent: Option<usize>, at: V3, tail: V3) -> usize {
        let from = parent.map_or([0.0; 3], |p| self.at[p]);
        self.bones.push(Bone {
            name: human.into(),
            human: human.into(),
            parent: parent.map_or(-1, |p| p as i32),
            pos: sub(at, from),
            tail: sub(tail, at),
            ..Bone::default()
        });
        self.at.push(at);
        self.bones.len() - 1
    }

    /// Rings round a line from `from` to `to`: (how far along, half width,
    /// half depth). `weights(t)` says which bones move a ring.
    fn loft(
        &mut self,
        from: V3,
        to: V3,
        rings: &[(f64, f64, f64)],
        sides: u32,
        weights: impl Fn(f64) -> Weights,
    ) {
        let axis = norm(sub(to, from));
        // "Width" lies across, "depth" to the front, as far as possible.
        let front = if axis[2].abs() > 0.9 { [0.0, 1.0, 0.0] } else { [0.0, 0.0, 1.0] };
        let across = norm(cross(axis, front));
        let deep = cross(axis, across);
        let mut last: Vec<u32> = Vec::new();
        for (i, &(t, rx, rz)) in rings.iter().enumerate() {
            let centre = lerp(from, to, t);
            let w = weights(t);
            let flat = rx <= 1e-6 && rz <= 1e-6;
            let n = if flat { 1 } else { sides };
            let ring: Vec<u32> = (0..n)
                .map(|j| {
                    let a = 2.0 * PI * f64::from(j) / f64::from(sides);
                    let p = add(centre, add(mul(across, rx * cos(a)), mul(deep, rz * sin(a))));
                    let v = self.mesh.add_vert(if flat { centre } else { p });
                    self.mesh.skin.resize(self.mesh.pos.len(), Weights::default());
                    self.mesh.skin[v as usize] = w;
                    v
                })
                .collect();
            if i > 0 {
                for j in 0..sides as usize {
                    let k = (j + 1) % sides as usize;
                    let at = |r: &[u32], j: usize| r[j % r.len()];
                    let mut v = vec![at(&last, j), at(&last, k), at(&ring, k), at(&ring, j)];
                    v.dedup();
                    if v.len() > 1 && v[0] == v[v.len() - 1] {
                        v.pop();
                    }
                    if v.len() >= 3 {
                        self.mesh.push(&Face { v, uv: Vec::new(), mat: 0, smooth: true });
                    }
                }
            }
            last = ring;
        }
    }

    /// A ball at a joint.
    fn ball(&mut self, at: V3, r: f64, bone: usize) {
        let up = [at[0], at[1] + r, at[2]];
        let down = [at[0], at[1] - r, at[2]];
        let rings: Vec<(f64, f64, f64)> = (0..=10)
            .map(|i| {
                let a = PI * f64::from(i) / 10.0;
                let w = if i == 0 || i == 10 { 0.0 } else { r * sin(a) };
                ((1.0 - cos(a)) * 0.5, w, w)
            })
            .collect();
        self.loft(down, up, &rings, 16, |_| solid(bone));
    }

    /// A rounded limb from joint to joint, thinner at the far end.
    fn limb(&mut self, from: V3, to: V3, r0: f64, r1: f64, bone: usize) {
        self.rod(from, to, r0, r1, bone, 16);
    }

    /// As `limb`, with this many sides: fingers are too small on the picture
    /// for more.
    fn rod(&mut self, from: V3, to: V3, r0: f64, r1: f64, bone: usize, sides: u32) {
        let l = dist(from, to).max(1e-6);
        let cap0 = (r0 * 0.6 / l).min(0.2);
        let cap1 = (r1 * 0.6 / l).min(0.2);
        let mid = (r0 + r1) * 0.5;
        let rings = [
            (0.0, 0.0, 0.0),
            (cap0 * 0.35, r0 * 0.7, r0 * 0.7),
            (cap0, r0 * 0.95, r0 * 0.95),
            (0.3, (r0 * 0.6 + mid * 0.4) * 1.05, (r0 * 0.6 + mid * 0.4) * 1.05),
            (1.0 - cap1, r1, r1),
            (1.0 - cap1 * 0.35, r1 * 0.7, r1 * 0.7),
            (1.0, 0.0, 0.0),
        ];
        self.loft(from, to, &rings, sides, |_| solid(bone));
    }
}

/// A profile of rings with one more between every two, on a smooth curve
/// through them, so that the outline has no corners.
fn rounded(rings: &[(f64, f64, f64)]) -> Vec<(f64, f64, f64)> {
    let at = |i: isize| rings[i.clamp(0, rings.len() as isize - 1) as usize];
    let mut out = Vec::with_capacity(rings.len() * 2);
    for i in 0..rings.len() as isize - 1 {
        let (a, b, c, d) = (at(i - 1), at(i), at(i + 1), at(i + 2));
        let half = |a: f64, b: f64, c: f64, d: f64| ((9.0 * (b + c) - a - d) / 16.0).max(0.0);
        out.push(b);
        out.push(((b.0 + c.0) * 0.5, half(a.1, b.1, c.1, d.1), half(a.2, b.2, c.2, d.2)));
    }
    out.push(at(rings.len() as isize - 1));
    out
}

fn solid(bone: usize) -> Weights {
    let mut w = Weights::default();
    w[0] = (bone as u16, 1.0);
    w
}

/// A hand at the end of bone `wrist`, pointing along x (`side` 1 or -1), palm
/// down, `length` from wrist to the longest finger tip.
fn hand(b: &mut Build, wrist: usize, side: f64, length: f64, thick: f64) {
    let prefix = if side > 0.0 { "left" } else { "right" };
    let w = b.at[wrist];
    let palm = length * 0.5;
    let half = length * 0.22;
    let flat = length * 0.07 * thick;
    let end = [w[0] + side * palm, w[1], w[2]];
    let rings = [
        (0.0, 0.0, 0.0),
        (0.04, half * 0.55, flat * 0.9),
        (0.3, half * 0.85, flat * 1.15),
        (0.85, half, flat),
        (0.97, half * 0.92, flat * 0.7),
        (1.0, 0.0, 0.0),
    ];
    // Across the hand is along z here, depth is up.
    let axis = norm(sub(end, w));
    let across = [0.0, 0.0, 1.0];
    let up = norm(cross(across, axis));
    let mut last: Vec<u32> = Vec::new();
    for (i, &(t, rx, ry)) in rings.iter().enumerate() {
        let c = lerp(w, end, t);
        let n = if rx == 0.0 { 1 } else { 12 };
        let ring: Vec<u32> = (0..n)
            .map(|j| {
                let a = 2.0 * PI * f64::from(j) / 12.0 * side;
                let p = add(c, add(mul(across, rx * cos(a)), mul(up, ry * sin(a) * side)));
                let v = b.mesh.add_vert(if rx == 0.0 { c } else { p });
                b.mesh.skin.resize(b.mesh.pos.len(), Weights::default());
                b.mesh.skin[v as usize] = solid(wrist);
                v
            })
            .collect();
        if i > 0 {
            for j in 0..12 {
                let at = |r: &[u32], j: usize| r[j % r.len()];
                let mut v = vec![at(&last, j), at(&ring, j), at(&ring, j + 1), at(&last, j + 1)];
                v.dedup();
                if v.len() > 1 && v[0] == v[v.len() - 1] {
                    v.pop();
                }
                if v.len() >= 3 {
                    let f = Face { v, uv: Vec::new(), mat: 0, smooth: true };
                    b.mesh.push(&f);
                }
            }
        }
        last = ring;
    }
    // Fingers: where across the palm, and how long.
    let fingers = [
        ("Index", 0.66, 0.44),
        ("Middle", 0.22, 0.5),
        ("Ring", -0.22, 0.46),
        ("Little", -0.66, 0.37),
    ];
    for (name, across_at, long) in fingers {
        let long = length * long;
        let base = [end[0] - side * length * 0.03, w[1], w[2] + half * across_at];
        let mut from = base;
        let mut parent = wrist;
        for (j, (part, share)) in
            [("Proximal", 0.44), ("Intermediate", 0.31), ("Distal", 0.25)].iter().enumerate()
        {
            let to = [from[0] + side * long * share, from[1], from[2]];
            let bone = b.bone(&format!("{prefix}{name}{part}"), Some(parent), from, to);
            let r = half * 0.22 * thick.sqrt() * (1.0 - 0.14 * j as f64);
            b.rod(from, to, r, r * 0.86, bone, 10);
            parent = bone;
            from = to;
        }
    }
    // The thumb starts near the wrist and points forward and out.
    let dir = norm([side * 0.7, -0.15, 0.7]);
    let mut from = [w[0] + side * palm * 0.28, w[1] - flat * 0.3, w[2] + half * 0.6];
    let mut parent = wrist;
    for (j, (part, share)) in
        [("Proximal", 0.17), ("Intermediate", 0.13), ("Distal", 0.11)].iter().enumerate()
    {
        let to = add(from, mul(dir, length * share));
        let bone = b.bone(&format!("{prefix}Thumb{part}"), Some(parent), from, to);
        let r = half * 0.3 * thick.sqrt() * (1.0 - 0.18 * j as f64);
        b.rod(from, to, r, r * 0.85, bone, 10);
        parent = bone;
        from = to;
    }
}

fn measures(given: &BTreeMap<String, f64>) -> [f64; MEASURES.len()] {
    MEASURES.map(|(name, usual, lo, hi)| given.get(name).copied().unwrap_or(usual).clamp(lo, hi))
}

/// The mannequin: standing on the ground, facing +z, arms out to the sides.
pub fn figure(given: &BTreeMap<String, f64>) -> (Mesh, Skeleton) {
    let [height, heads, shoulders, waist, hips, arms, legs, thick, head] = measures(given);
    let unit = height / heads;
    let body = height - unit;
    // 1 for a person of seven heads, less for small round figures.
    let grown = body / (height * 6.0 / 7.0);
    let neck = body * 0.04;
    let leg = body * 0.545 * legs.min(1.25);
    let torso = body - neck - leg;
    let y_hip = leg;
    let y_chest = y_hip + torso * 0.52;
    let y_neck = y_hip + torso;
    let y_chin = height - unit;
    let shoulder = height * 0.105 * shoulders * grown.sqrt();
    let hip = height * 0.052 * hips * grown.sqrt();
    let r = height * 0.026 * thick * grown.sqrt();

    let mut b = Build { mesh: Mesh::default(), bones: Vec::new(), at: Vec::new() };
    b.mesh.starts = vec![0];
    let pelvis =
        b.bone("hips", None, [0.0, y_hip + torso * 0.08, 0.0], [0.0, y_hip + torso * 0.25, 0.0]);
    let spine =
        b.bone("spine", Some(pelvis), [0.0, y_hip + torso * 0.25, 0.0], [0.0, y_chest, 0.0]);
    let chest = b.bone("chest", Some(spine), [0.0, y_chest, 0.0], [0.0, y_neck, 0.0]);
    let neck_bone = b.bone("neck", Some(chest), [0.0, y_neck, 0.0], [0.0, y_chin, 0.0]);
    let head_bone = b.bone("head", Some(neck_bone), [0.0, y_chin, 0.0], [0.0, height, 0.0]);

    // Pelvis, waist and rib cage.
    let w = shoulder;
    let up = |y: f64| [0.0, y, 0.0];
    let hw = hip + r * 1.15;
    b.loft(
        up(y_hip - torso * 0.06),
        up(y_hip + torso * 0.24),
        &rounded(&[
            (0.0, 0.0, 0.0),
            (0.12, hw * 0.75, r * 1.5),
            (0.45, hw * 1.1, r * 1.9),
            (0.9, hw * 0.9, r * 1.6),
            (1.0, 0.0, 0.0),
        ]),
        24,
        |_| solid(pelvis),
    );
    let waist_r = w * 0.55 * waist;
    b.loft(
        up(y_hip + torso * 0.2),
        up(y_chest + torso * 0.04),
        &rounded(&[
            (0.0, 0.0, 0.0),
            (0.1, waist_r * 0.9, r * 1.25),
            (0.5, waist_r * 0.85, r * 1.2),
            (0.9, waist_r * 0.95, r * 1.35),
            (1.0, 0.0, 0.0),
        ]),
        24,
        |_| solid(spine),
    );
    b.loft(
        up(y_chest - torso * 0.02),
        up(y_neck + neck * 0.15),
        &rounded(&[
            (0.0, 0.0, 0.0),
            (0.1, w * 0.68, r * 1.6),
            (0.45, w * 0.86, r * 2.0),
            (0.78, w * 0.98, r * 1.75),
            (0.93, w * 0.72, r * 1.3),
            (1.0, 0.0, 0.0),
        ]),
        24,
        |_| solid(chest),
    );
    b.limb(up(y_neck - neck * 0.3), up(y_chin + unit * 0.12), r * 0.95, r * 0.9, neck_bone);

    // The head: an egg with a pointed chin.
    let hh = unit * head;
    let wide = hh * 0.38;
    let first = b.mesh.pos.len() as u32;
    let rings = [
        (0.0, 0.0, 0.0),
        (0.05, wide * 0.3, wide * 0.34),
        (0.16, wide * 0.62, wide * 0.72),
        (0.32, wide * 0.86, wide * 0.94),
        (0.5, wide * 0.98, wide * 1.06),
        (0.68, wide * 1.0, wide * 1.1),
        (0.82, wide * 0.89, wide * 0.98),
        (0.9, wide * 0.73, wide * 0.81),
        (0.955, wide * 0.53, wide * 0.59),
        (0.988, wide * 0.29, wide * 0.32),
        (1.0, 0.0, 0.0),
    ];
    b.loft(up(y_chin), up(y_chin + hh), &rounded(&rings), 36, |_| solid(head_bone));
    // Guide lines: down the middle of the face and across at the eyes.
    let face: Vec<u32> = (first..b.mesh.pos.len() as u32).collect();
    let edges = b.mesh.edges();
    let eye_level = y_chin + hh * 0.5;
    for e in &edges.list {
        if !face.contains(&e.a) || !face.contains(&e.b) {
            continue;
        }
        let (p, q) = (b.mesh.p(e.a), b.mesh.p(e.b));
        let front = p[2] > wide * 0.2 && q[2] > wide * 0.2;
        let middle = p[0].abs() < 1e-4 && q[0].abs() < 1e-4 && p[2] >= 0.0 && q[2] >= 0.0;
        let eyes = front && (p[1] - eye_level).abs() < 1e-4 && (q[1] - eye_level).abs() < 1e-4;
        if middle || eyes {
            b.mesh.marks.insert(edge(e.a, e.b), SHARP);
        }
    }

    for side in [1.0, -1.0] {
        let p = if side > 0.0 { "left" } else { "right" };
        let y_arm = y_neck - torso * 0.09;
        let clavicle = b.bone(
            &format!("{p}Shoulder"),
            Some(chest),
            [side * w * 0.18, y_arm, 0.0],
            [side * w, y_arm, 0.0],
        );
        let upper = height * 0.172 * arms * grown;
        let lower = height * 0.148 * arms * grown;
        let a = [side * (w + r * 0.35), y_arm, 0.0];
        let elbow = [a[0] + side * upper, y_arm, 0.0];
        let wrist = [elbow[0] + side * lower, y_arm, 0.0];
        let ua = b.bone(&format!("{p}UpperArm"), Some(clavicle), a, elbow);
        let la = b.bone(&format!("{p}LowerArm"), Some(ua), elbow, wrist);
        let tip = [wrist[0] + side * height * 0.05, y_arm, 0.0];
        let ha = b.bone(&format!("{p}Hand"), Some(la), wrist, tip);
        b.ball(a, r * 1.15, ua);
        b.limb(a, elbow, r * 0.95, r * 0.72, ua);
        b.ball(elbow, r * 0.76, la);
        b.limb(elbow, wrist, r * 0.78, r * 0.48, la);
        b.ball(wrist, r * 0.52, ha);
        hand(&mut b, ha, side, height * 0.108 * grown, thick);

        let hip_at = [side * hip, y_hip, 0.0];
        let knee = [side * hip * 1.02, y_hip * 0.52, 0.0];
        let ankle = [side * hip * 1.04, height * 0.042 * grown, 0.0];
        let ul = b.bone(&format!("{p}UpperLeg"), Some(pelvis), hip_at, knee);
        let ll = b.bone(&format!("{p}LowerLeg"), Some(ul), knee, ankle);
        let toe = [ankle[0], ankle[1] * 0.4, height * 0.085 * grown];
        let foot = b.bone(&format!("{p}Foot"), Some(ll), ankle, toe);
        b.ball(hip_at, r * 1.35, ul);
        b.limb(hip_at, knee, r * 1.45, r * 0.95, ul);
        b.ball(knee, r * 0.98, ll);
        b.limb(knee, ankle, r * 1.0, r * 0.55, ll);
        b.ball(ankle, r * 0.6, foot);
        let heel = [ankle[0], ankle[1] * 0.55, -height * 0.02 * grown];
        let flat = ankle[1] * 0.55;
        b.loft(
            heel,
            toe,
            &rounded(&[
                (0.0, 0.0, 0.0),
                (0.1, r * 0.7, flat),
                (0.5, r * 0.9, flat * 0.9),
                (0.92, r * 0.85, ankle[1] * 0.35),
                (1.0, 0.0, 0.0),
            ]),
            16,
            |_| solid(foot),
        );
    }
    b.mesh.weld(height * 1e-6, None);
    (b.mesh, Skeleton { bones: b.bones, expressions: BTreeMap::new() })
}

/// One hand of `size` metres from wrist to finger tip, wrist at the origin.
pub fn lone_hand(left: bool, size: f64) -> (Mesh, Skeleton) {
    let mut b = Build { mesh: Mesh::default(), bones: Vec::new(), at: Vec::new() };
    b.mesh.starts = vec![0];
    let side = if left { 1.0 } else { -1.0 };
    let name = if left { "leftHand" } else { "rightHand" };
    let wrist = b.bone(name, None, [0.0; 3], [side * size * 0.5, 0.0, 0.0]);
    b.limb([-side * size * 0.3, 0.0, 0.0], [0.0; 3], size * 0.13, size * 0.12, wrist);
    hand(&mut b, wrist, side, size, 1.0);
    (b.mesh, Skeleton { bones: b.bones, expressions: BTreeMap::new() })
}

/// The pose a new mannequin stands in: arms hanging a little away.
pub fn stand(space: &mut Space, obj: u32) -> Result<(), String> {
    for (bone, turn) in [
        ("leftUpperArm", [0.0, 0.0, -72.0]),
        ("rightUpperArm", [0.0, 0.0, 72.0]),
        ("leftLowerArm", [0.0, -8.0, -4.0]),
        ("rightLowerArm", [0.0, 8.0, 4.0]),
    ] {
        crate::rig::rest_turn(space, obj, bone, turn)?;
    }
    crate::rig::hand(space, obj, "left", "relax", 1.0)?;
    crate::rig::hand(space, obj, "right", "relax", 1.0)
}

/// `figure <obj> height= heads= ...`: makes the doll again, keeping its pose.
pub fn remake(space: &mut Space, a: &Args) -> Result<(), String> {
    let obj = crate::ops::object_ref(space, a.need(1, "the object")?)?;
    let mut given = space.object(obj)?.figure.clone();
    if given.is_empty() {
        return Err("this object is not a mannequin".into());
    }
    for (name, ..) in MEASURES {
        if let Some(v) = a.get(name) {
            given.insert(name.into(), crate::args::number(v)?);
        }
    }
    let (mesh, skeleton) = figure(&given);
    mesh.check()?;
    *space.mesh_mut(obj)? = mesh;
    if space.state.sel.obj == obj {
        space.state.sel.clear();
    }
    let o = space.object_mut(obj)?;
    o.skel = Some(Arc::new(skeleton));
    o.figure = given;
    Ok(())
}

/// `obj + mannequin` and `obj + hand`.
pub fn put(space: &mut Space, kind: &str, a: &Args) -> Result<(), String> {
    let mut o = Object::default();
    let (mesh, skeleton) = if kind == "hand" {
        let side = a.get("side").unwrap_or("R");
        let left = matches!(side, "L" | "left");
        o.name = if left { "Left hand" } else { "Right hand" }.into();
        lone_hand(left, a.f("size", 0.18)?.clamp(0.01, 10.0))
    } else {
        o.name = "Mannequin".into();
        for (name, usual, lo, hi) in MEASURES {
            o.figure.insert(name.into(), a.f(name, usual)?.clamp(lo, hi));
        }
        figure(&o.figure)
    };
    o.skel = Some(Arc::new(skeleton));
    let id = crate::ops::objects::add(space, o, Some(mesh), a)?;
    space.object_mut(id)?.skin_to = id;
    if kind != "hand" && a.b("pose", true)? {
        stand(space, id)?;
    }
    Ok(())
}
