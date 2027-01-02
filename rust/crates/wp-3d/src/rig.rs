//! Bones: poses, limits, reaching (inverse kinematics), hands, clips.

use crate::args::{Args, number, unquote, vec3};
use crate::math::*;
use crate::model::*;
use std::collections::BTreeMap;
use std::sync::Arc;

fn rest_local(b: &Bone) -> Xf {
    Xf::trs(b.pos, b.rot, b.scl)
}

/// Every bone's rest place in the skeleton's space.
pub fn rest_world(s: &Skeleton) -> Vec<Xf> {
    chain(s, |i| rest_local(&s.bones[i]))
}

fn chain(s: &Skeleton, local: impl Fn(usize) -> Xf) -> Vec<Xf> {
    let mut out: Vec<Xf> = Vec::with_capacity(s.bones.len());
    for (i, b) in s.bones.iter().enumerate() {
        let l = local(i);
        out.push(match usize::try_from(b.parent).ok().filter(|&p| p < i) {
            Some(p) => out[p].then_of(&l),
            None => l,
        });
    }
    out
}

/// A bone's whole local value from a clip, where it has one.
#[derive(Clone, Copy, Default)]
struct Keyed {
    turn: Option<Quat>,
    shift: Option<V3>,
    size: Option<V3>,
}

fn sample(track: &Track, time: f64, width: usize) -> Option<Vec<f64>> {
    let n = track.times.len();
    if n == 0 || track.values.len() < n * width {
        return None;
    }
    let row = |i: usize| -> Vec<f64> {
        track.values[i * width..(i + 1) * width].iter().map(|&v| f64::from(v)).collect()
    };
    let after = track.times.partition_point(|&t| f64::from(t) <= time);
    if after == 0 {
        return Some(row(0));
    }
    if after >= n {
        return Some(row(n - 1));
    }
    let (t0, t1) = (f64::from(track.times[after - 1]), f64::from(track.times[after]));
    let t = ((time - t0) / (t1 - t0).max(1e-9)).clamp(0.0, 1.0);
    let (a, b) = (row(after - 1), row(after));
    if matches!(track.channel, Channel::Turn) {
        let q = |v: &[f64]| Quat([v[0], v[1], v[2], v[3]]);
        Some(q(&a).slerp(q(&b), t).0.to_vec())
    } else {
        Some(a.iter().zip(&b).map(|(a, b)| a + (b - a) * t).collect())
    }
}

struct Sampled {
    bones: BTreeMap<u32, Keyed>,
    shapes: BTreeMap<String, f64>,
    object: Keyed,
}

fn sample_clip(o: &Object, name: &str, time: f64) -> Sampled {
    let mut out =
        Sampled { bones: BTreeMap::new(), shapes: BTreeMap::new(), object: Keyed::default() };
    let Some(clip) = o.clips.iter().find(|c| c.name == name) else { return out };
    for t in &clip.tracks {
        let target = match t.bone {
            Some(b) => out.bones.entry(b).or_default(),
            None => &mut out.object,
        };
        match &t.channel {
            Channel::Turn => {
                if let Some(v) = sample(t, time, 4) {
                    target.turn = Some(Quat([v[0], v[1], v[2], v[3]]).normalised());
                }
            }
            Channel::Move | Channel::Size => {
                if let Some(v) = sample(t, time, 3) {
                    let v = Some([v[0], v[1], v[2]]);
                    if t.channel == Channel::Move {
                        target.shift = v;
                    } else {
                        target.size = v;
                    }
                }
            }
            Channel::Shape(names) => {
                if let Some(v) = sample(t, time, names.len().max(1)) {
                    out.shapes.extend(names.iter().cloned().zip(v));
                }
            }
        }
    }
    out
}

/// Each bone's local transform with the playing clip and the pose applied.
fn locals(o: &Object, s: &Skeleton) -> Vec<Xf> {
    let playing = o.playing.as_ref();
    let first = playing.map(|p| sample_clip(o, &p.name, p.time));
    let second = playing
        .and_then(|p| p.mix.as_ref())
        .map(|(name, time, w)| (sample_clip(o, name, *time), w.clamp(0.0, 1.0)));
    s.bones
        .iter()
        .enumerate()
        .map(|(i, b)| {
            let keyed = |x: &Sampled| {
                let k = x.bones.get(&(i as u32)).copied().unwrap_or_default();
                (k.turn.unwrap_or(b.rot), k.shift.unwrap_or(b.pos), k.size.unwrap_or(b.scl))
            };
            let (mut turn, mut shift, mut size) =
                first.as_ref().map_or((b.rot, b.pos, b.scl), keyed);
            if let Some((other, w)) = &second {
                let (t, p, z) = keyed(other);
                turn = turn.slerp(t, *w);
                shift = lerp(shift, p, *w);
                size = lerp(size, z, *w);
            }
            let pose = o.pose.get(&(i as u32)).copied().unwrap_or_default();
            Xf::trs(add(shift, pose.pos), turn.after(pose.rot), size)
        })
        .collect()
}

/// Every bone's place in one moment of a clip, without the pose.
pub fn clip_world(o: &Object, s: &Skeleton, name: &str, time: f64) -> Vec<Xf> {
    let keyed = sample_clip(o, name, time);
    chain(s, |i| {
        let b = &s.bones[i];
        let k = keyed.bones.get(&(i as u32)).copied().unwrap_or_default();
        Xf::trs(k.shift.unwrap_or(b.pos), k.turn.unwrap_or(b.rot), k.size.unwrap_or(b.scl))
    })
}

/// Every bone's place now, in the skeleton's space.
pub fn bone_world(space: &Space, obj: u32) -> Vec<Xf> {
    let Ok(o) = space.object(obj) else { return Vec::new() };
    let Some(s) = o.skel.as_deref() else { return Vec::new() };
    let l = locals(o, s);
    chain(s, |i| l[i])
}

/// The weights of a mesh's named shapes: from the clip, then the object that
/// holds the bones, then the object itself.
pub fn shape_weights(space: &Space, obj: u32) -> BTreeMap<String, f64> {
    let mut out = BTreeMap::new();
    let Ok(o) = space.object(obj) else { return out };
    for id in [o.skin_to, obj] {
        let Ok(x) = space.object(id) else { continue };
        if let Some(p) = &x.playing {
            let mut s = sample_clip(x, &p.name, p.time).shapes;
            if let Some((name, time, w)) = &p.mix {
                for (k, v) in sample_clip(x, name, *time).shapes {
                    let e = s.entry(k).or_insert(0.0);
                    *e += (v - *e) * w;
                }
            }
            out.extend(s);
        }
        out.extend(x.shapes.clone());
    }
    out
}

pub fn bone_index(s: &Skeleton, name: &str) -> Result<usize, String> {
    let name = unquote(name);
    s.bones
        .iter()
        .position(|b| b.name == name)
        .or_else(|| s.bones.iter().position(|b| b.human == name))
        .ok_or(format!("there is no bone {name}"))
}

fn skeleton(space: &Space, obj: u32) -> Result<Arc<Skeleton>, String> {
    space.object(obj)?.skel.clone().ok_or(format!("{} has no bones", space.object(obj)?.name))
}

fn limited(b: &Bone, e: V3) -> V3 {
    match &b.limit {
        Some(l) => std::array::from_fn(|i| e[i].clamp(l[i][0], l[i][1])),
        None => e,
    }
}

/// Sets one number of a bone's pose: `x y z` degrees, `px py pz` metres.
pub fn set_bone(space: &mut Space, obj: u32, bone: &str, what: &str, v: f64) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    let i = bone_index(&s, bone)?;
    let o = space.object_mut(obj)?;
    let p = o.pose.entry(i as u32).or_default();
    match what {
        "x" | "y" | "z" => {
            let mut e = p.rot.to_euler();
            e[crate::args::axis(what)?] = v;
            p.rot = Quat::euler(limited(&s.bones[i], e));
        }
        "px" => p.pos[0] = v,
        "py" => p.pos[1] = v,
        "pz" => p.pos[2] = v,
        _ => return Err(format!("a bone has x, y, z, px, py, pz, not {what}")),
    }
    Ok(())
}

/// The bone of the other side: left and right in the name.
pub fn partner(s: &Skeleton, i: usize) -> usize {
    let swaps = [("left", "right"), ("Left", "Right"), (".L", ".R"), ("_L", "_R"), ("_l_", "_r_")];
    let find = |name: &str, human: bool| {
        for (a, b) in swaps {
            for (from, to) in [(a, b), (b, a)] {
                if name.contains(from) {
                    let other = name.replacen(from, to, 1);
                    let found = s
                        .bones
                        .iter()
                        .position(|x| if human { x.human == other } else { x.name == other });
                    if found.is_some() {
                        return found;
                    }
                }
            }
        }
        None
    };
    let b = &s.bones[i];
    (!b.human.is_empty())
        .then(|| find(&b.human, true))
        .flatten()
        .or_else(|| find(&b.name, false))
        .unwrap_or(i)
}

/// The pose of bone `i` seen in the mirror, for bone `j`.
fn mirrored(rest: &[Xf], i: usize, j: usize, p: BonePose) -> BonePose {
    let (ri, rj) = (rest[i].rotation(), rest[j].rotation());
    let world = ri.after(p.rot).after(ri.conj());
    let [x, y, z, w] = world.0;
    let flipped = Quat([x, -y, -z, w]);
    BonePose {
        rot: rj.conj().after(flipped).after(rj).normalised(),
        pos: [-p.pos[0], p.pos[1], p.pos[2]],
    }
}

/// Swaps the two sides (`None`), or copies one side onto the other.
pub fn mirror_pose(space: &mut Space, obj: u32, from_left: Option<bool>) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    let rest = rest_world(&s);
    let o = space.object_mut(obj)?;
    let old = o.pose.clone();
    for i in 0..s.bones.len() {
        let j = partner(&s, i);
        let label = if s.bones[i].human.is_empty() { &s.bones[i].name } else { &s.bones[i].human };
        let left = label.contains("left")
            || label.contains("Left")
            || label.ends_with(".L")
            || label.ends_with("_L");
        match from_left {
            Some(side) if i == j || left != side => {}
            _ => {
                let p = old.get(&(i as u32)).copied().unwrap_or_default();
                o.pose.insert(j as u32, mirrored(&rest, i, j, p));
            }
        }
    }
    o.pose.retain(|_, p| *p != BonePose::default());
    Ok(())
}

/// Turns bone `i` so that its world turn becomes `delta` after what it is now.
fn turn_in_world(space: &mut Space, obj: u32, i: usize, delta: Quat) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    let world = bone_world(space, obj);
    let now = world[i].rotation();
    let o = space.object_mut(obj)?;
    // local = clip * pose, and world = parent * local: change the pose only.
    let pose = o.pose.get(&(i as u32)).copied().unwrap_or_default();
    let before_pose = now.after(pose.rot.conj());
    let new = before_pose.conj().after(delta.after(now)).normalised();
    let new = if s.bones[i].limit.is_some() {
        Quat::euler(limited(&s.bones[i], new.to_euler()))
    } else {
        new
    };
    o.pose.entry(i as u32).or_default().rot = new;
    Ok(())
}

/// Bends the two bones above `end` so that it reaches `target` (world), with
/// the joint towards `pole`.
pub fn reach(
    space: &mut Space,
    obj: u32,
    end: &str,
    target: V3,
    pole: Option<V3>,
) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    let (c, knee) = match end {
        "leftArm" => (bone_index(&s, "leftHand")?, false),
        "rightArm" => (bone_index(&s, "rightHand")?, false),
        "leftLeg" => (bone_index(&s, "leftFoot")?, true),
        "rightLeg" => (bone_index(&s, "rightFoot")?, true),
        name => (bone_index(&s, name)?, false),
    };
    let up = |i: usize| usize::try_from(s.bones[i].parent).ok().filter(|&p| p < i);
    let b = up(c).ok_or("reaching needs two bones above")?;
    let a = up(b).ok_or("reaching needs two bones above")?;
    let back = space.world(obj).inverse();
    let target = back.point(target);
    let pole = pole.map(|p| back.point(p));
    let world = bone_world(space, obj);
    let (pa, pb, pc) = (world[a].t, world[b].t, world[c].t);
    let (l1, l2) = (dist(pa, pb), dist(pb, pc));
    if l1 < 1e-9 || l2 < 1e-9 {
        return Err("these bones have no length".into());
    }
    let to = sub(target, pa);
    let d = len(to).clamp((l1 - l2).abs() + 1e-6, l1 + l2 - 1e-6);
    let u = if len(to) > 1e-9 { norm(to) } else { norm(sub(pc, pa)) };
    // Which way the joint points: to the pole, else as a person bends.
    let hint = match pole {
        Some(p) => sub(p, pa),
        None => [0.0, 0.0, if knee { 1.0 } else { -1.0 }],
    };
    let mut v = norm(sub(hint, mul(u, dot(hint, u))));
    if v == [0.0; 3] {
        v = perpendicular(u);
    }
    let cos_a = ((l1 * l1 + d * d - l2 * l2) / (2.0 * l1 * d)).clamp(-1.0, 1.0);
    let joint = add(pa, add(mul(u, l1 * cos_a), mul(v, l1 * (1.0 - cos_a * cos_a).sqrt())));
    turn_in_world(space, obj, a, Quat::between(sub(pb, pa), sub(joint, pa)))?;
    let world = bone_world(space, obj);
    let end_at = add(pa, mul(u, d));
    turn_in_world(
        space,
        obj,
        b,
        Quat::between(sub(world[c].t, world[b].t), sub(end_at, world[b].t)),
    )
}

/// The shortest turn that takes the segment from bone `i`'s joint to `from`
/// (a point that moves with it) towards `to`. Points in the skeleton's space.
fn swing(space: &mut Space, obj: u32, i: usize, from: V3, to: V3) -> Result<(), String> {
    let at = bone_world(space, obj)[i].t;
    let (a, b) = (sub(from, at), sub(to, at));
    if len(a) < 1e-9 || len(b) < 1e-9 {
        return Ok(());
    }
    turn_in_world(space, obj, i, Quat::between(a, b))
}

/// Gives bone `i` this turn in the skeleton's space.
fn set_rotation(space: &mut Space, obj: u32, i: usize, q: Quat) -> Result<(), String> {
    let now = bone_world(space, obj)[i].rotation();
    turn_in_world(space, obj, i, q.after(now.conj()))
}

fn parent_of(s: &Skeleton, i: usize) -> Option<usize> {
    usize::try_from(s.bones[i].parent).ok().filter(|&p| p < i)
}

/// Where a bone ends: its first child of the same chain, else its tail.
fn end_of(s: &Skeleton, world: &[Xf], i: usize) -> V3 {
    let next = match s.bones[i].human.as_str() {
        "spine" => "chest",
        "chest" => "neck",
        "neck" => "head",
        "leftShoulder" => "leftUpperArm",
        "rightShoulder" => "rightUpperArm",
        "leftUpperArm" => "leftLowerArm",
        "rightUpperArm" => "rightLowerArm",
        "leftLowerArm" => "leftHand",
        "rightLowerArm" => "rightHand",
        "leftUpperLeg" => "leftLowerLeg",
        "rightUpperLeg" => "rightLowerLeg",
        "leftLowerLeg" => "leftFoot",
        "rightLowerLeg" => "rightFoot",
        _ => "",
    };
    match s.bones.iter().position(|b| !next.is_empty() && b.human == next) {
        Some(c) => world[c].t,
        None => world[i].point(s.bones[i].tail),
    }
}

/// Turns a bone so that it points the way `dir` (in the figure's own axes).
pub fn point_bone(space: &mut Space, obj: u32, bone: &str, dir: V3) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    let Ok(i) = bone_index(&s, bone) else { return Ok(()) };
    let world = bone_world(space, obj);
    let at = world[i].t;
    let reach = dist(at, end_of(&s, &world, i)).max(1e-6);
    swing(space, obj, i, end_of(&s, &world, i), add(at, mul(norm(dir), reach)))
}

/// Turns one bone so that it points at `target` (world).
pub fn aim(space: &mut Space, obj: u32, bone: &str, target: V3) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    let i = bone_index(&s, bone)?;
    let target = space.world(obj).inverse().point(target);
    let world = bone_world(space, obj);
    swing(space, obj, i, end_of(&s, &world, i), target)
}

/// Turns a bone by degrees about an axis of the world through its joint.
pub fn spin(space: &mut Space, obj: u32, bone: &str, axis: V3, degrees: f64) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    let i = bone_index(&s, bone)?;
    let axis = space.world(obj).inverse().dir(axis);
    if len(axis) < 1e-9 {
        return Err("the axis has no direction".into());
    }
    turn_in_world(space, obj, i, Quat::axis(norm(axis), degrees))
}

/// Takes the joint of a bone and drags it towards `target` (world), as a hand
/// does with a doll: a wrist or ankle bends the limb, the hips carry the body
/// while the feet stay, the head and chest lean, any other joint swings the
/// bone it hangs on.
pub fn grab(space: &mut Space, obj: u32, bone: &str, target: V3) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    let i = bone_index(&s, bone)?;
    let human = s.bones[i].human.as_str();
    let back = space.world(obj).inverse();
    let local = back.point(target);
    let world = bone_world(space, obj);
    let limb = match human {
        "leftHand" => Some(("leftArm", false)),
        "rightHand" => Some(("rightArm", false)),
        "leftFoot" => Some(("leftLeg", true)),
        "rightFoot" => Some(("rightLeg", true)),
        _ => None,
    };
    if let Some((name, leg)) = limb {
        let joint = parent_of(&s, i).ok_or("this limb has no elbow")?;
        // The joint keeps the side it is on; a straight limb bends as a
        // person's does.
        let lean = dist(world[joint].t, world[i].t).max(1e-6) * if leg { 0.4 } else { -0.4 };
        let pole = add(world[joint].t, [0.0, 0.0, lean]);
        let keep = world[i].rotation();
        let here = space.world(obj);
        reach(space, obj, name, target, Some(here.point(pole)))?;
        if leg {
            set_rotation(space, obj, i, keep)?;
        }
        return Ok(());
    }
    match human {
        "hips" => {
            let feet: Vec<(usize, V3, Quat, V3)> = ["leftFoot", "rightFoot"]
                .iter()
                .filter_map(|n| s.bones.iter().position(|b| b.human == *n))
                .filter_map(|f| {
                    let knee = parent_of(&s, f)?;
                    Some((f, world[f].t, world[f].rotation(), world[knee].t))
                })
                .collect();
            // The movement is kept in the parent's axes.
            let shift = sub(local, world[i].t);
            let shift = match parent_of(&s, i) {
                Some(p) => world[p].rotation().conj().rotate(shift),
                None => shift,
            };
            let pose = space.object_mut(obj)?.pose.entry(i as u32).or_default();
            pose.pos = add(pose.pos, shift);
            let here = space.world(obj);
            for (f, at, turn, knee) in feet {
                let leg = if s.bones[f].human == "leftFoot" { "leftLeg" } else { "rightLeg" };
                let lean = dist(knee, at).max(1e-6) * 0.6;
                let pole = add(knee, [0.0, 0.0, lean]);
                reach(space, obj, leg, here.point(at), Some(here.point(pole)))?;
                set_rotation(space, obj, f, turn)?;
            }
            Ok(())
        }
        "head" => {
            let neck = parent_of(&s, i).ok_or("the head has no neck")?;
            let middle = world[i].point(mul(s.bones[i].tail, 0.5));
            swing(space, obj, neck, middle, local)
        }
        _ => {
            let up = parent_of(&s, i).ok_or("this joint cannot be dragged")?;
            swing(space, obj, up, world[i].t, local)
        }
    }
}

pub const HANDS: [&str; 7] = ["open", "relax", "fist", "point", "peace", "grip", "thumb"];

/// Shapes a whole hand. `side`: "left" or "right".
pub fn hand(
    space: &mut Space,
    obj: u32,
    side: &str,
    shape: &str,
    amount: f64,
) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    // Degrees of curl for thumb, index, middle, ring, little; and the spread.
    let (curl, spread): ([f64; 5], f64) = match shape {
        "open" => ([0.0; 5], 6.0),
        "relax" => ([10.0, 15.0, 22.0, 28.0, 34.0], 0.0),
        "fist" => ([45.0, 85.0, 88.0, 88.0, 88.0], -2.0),
        "point" => ([40.0, 0.0, 85.0, 88.0, 88.0], 0.0),
        "peace" => ([45.0, 0.0, 0.0, 88.0, 88.0], 10.0),
        "grip" => ([20.0, 45.0, 50.0, 55.0, 55.0], -1.0),
        "thumb" => ([-10.0, 88.0, 88.0, 88.0, 88.0], -2.0),
        _ => return Err(format!("a hand can be: {}", HANDS.join(", "))),
    };
    let mut found = false;
    for (k, finger) in FINGERS.iter().enumerate() {
        let fan = if k > 0 { spread * (2.5 - k as f64) * amount } else { 0.0 };
        found |= curl_finger(space, obj, &s, side, finger, curl[k] * amount, fan)?;
    }
    if !found {
        return Err("this figure has no finger bones".into());
    }
    Ok(())
}

pub const FINGERS: [&str; 5] = ["Thumb", "Index", "Middle", "Ring", "Little"];

/// Bends the three bones of one finger by `curl` degrees each and spreads it
/// by `fan`. False: the figure has no such finger.
fn curl_finger(
    space: &mut Space,
    obj: u32,
    s: &Skeleton,
    side: &str,
    finger: &str,
    curl: f64,
    fan: f64,
) -> Result<bool, String> {
    let rest = rest_world(s);
    let sign = if side == "left" { 1.0 } else { -1.0 };
    let mut found = false;
    for (j, part) in ["Proximal", "Intermediate", "Distal"].iter().enumerate() {
        let human = format!("{side}{finger}{part}");
        let Some(i) = s.bones.iter().position(|b| b.human == human) else { continue };
        found = true;
        // In the rest pose the arms are out to the sides, palms down:
        // fingers curl about the front axis, the thumb across the palm.
        let fan = if j == 0 { fan } else { 0.0 };
        let world = if finger == "Thumb" {
            Quat::axis([0.0, 1.0, 0.0], sign * curl)
                .after(Quat::axis([0.0, 0.0, 1.0], -sign * curl * 0.4))
        } else {
            Quat::axis([0.0, 1.0, 0.0], -sign * fan)
                .after(Quat::axis([0.0, 0.0, 1.0], -sign * curl))
        };
        let r = rest[i].rotation();
        let local = r.conj().after(world).after(r).normalised();
        space.object_mut(obj)?.pose.entry(i as u32).or_default().rot = local;
    }
    Ok(found)
}

/// Turns a bone by degrees about the world's axes, as if the skeleton stood
/// in its rest pose.
pub fn rest_turn(space: &mut Space, obj: u32, human: &str, euler: V3) -> Result<(), String> {
    let s = skeleton(space, obj)?;
    let Ok(i) = bone_index(&s, human) else { return Ok(()) };
    let r = rest_world(&s)[i].rotation();
    let local = r.conj().after(Quat::euler(euler)).after(r).normalised();
    space.object_mut(obj)?.pose.entry(i as u32).or_default().rot = local;
    Ok(())
}

pub fn apply(space: &mut Space, a: &Args) -> Result<(), String> {
    let verb = a.need(0, "verb")?;
    if verb == "figure" {
        return crate::mannequin::remake(space, a);
    }
    let obj = crate::ops::object_ref(space, a.need(1, "the object")?)?;
    match verb {
        "grab" | "aim" => {
            let bone = a.need(2, "the bone")?;
            let t = [a.num(3, "x")?, a.num(4, "y")?, a.num(5, "z")?];
            if verb == "grab" {
                grab(space, obj, bone, t)?;
            } else {
                aim(space, obj, bone, t)?;
            }
        }
        "spin" => {
            let bone = a.need(2, "the bone")?;
            let axis = [a.num(3, "x")?, a.num(4, "y")?, a.num(5, "z")?];
            spin(space, obj, bone, axis, a.num(6, "the degrees")?)?;
        }
        "finger" => {
            let side = match a.need(2, "L or R")? {
                "L" | "left" => "left",
                "R" | "right" => "right",
                o => return Err(format!("L or R, not {o}")),
            };
            let which = a.need(3, "the finger")?;
            let finger = FINGERS
                .iter()
                .find(|f| f.eq_ignore_ascii_case(which))
                .ok_or("a finger is thumb, index, middle, ring or little")?;
            let amount = a.num(4, "how much it bends")?.clamp(-0.3, 1.2);
            let s = skeleton(space, obj)?;
            let most = if *finger == "Thumb" { 45.0 } else { 88.0 };
            if !curl_finger(space, obj, &s, side, finger, most * amount, 0.0)? {
                return Err("this figure has no such finger".into());
            }
        }
        "pose" => {
            let what = a.need(2, "a bone or what to do")?;
            match what {
                "point" => {
                    let bone = a.need(3, "the bone")?;
                    let d = [a.num(4, "x")?, a.num(5, "y")?, a.num(6, "z")?];
                    point_bone(space, obj, bone, d)?;
                }
                "reset" => match a.word(3) {
                    Some(b) => {
                        let i = bone_index(&*skeleton(space, obj)?, b)? as u32;
                        space.object_mut(obj)?.pose.remove(&i);
                    }
                    None => space.object_mut(obj)?.pose.clear(),
                },
                "mirror" => mirror_pose(space, obj, None)?,
                "copy" => {
                    let left = match a.need(3, "left or right")? {
                        "left" | "L" => true,
                        "right" | "R" => false,
                        o => return Err(format!("left or right, not {o}")),
                    };
                    mirror_pose(space, obj, Some(left))?;
                }
                "save" => {
                    let s = skeleton(space, obj)?;
                    let name = unquote(a.need(3, "a name")?).to_string();
                    let list = space
                        .object(obj)?
                        .pose
                        .iter()
                        .filter_map(|(&i, &p)| Some((s.bones.get(i as usize)?.name.clone(), p)))
                        .collect();
                    space.state.poses.insert(name, list);
                }
                "load" => {
                    let s = skeleton(space, obj)?;
                    let name = unquote(a.need(3, "a name")?);
                    let list = space
                        .state
                        .poses
                        .get(name)
                        .ok_or(format!("there is no pose {name}"))?
                        .clone();
                    let mix = a.f("mix", 1.0)?.clamp(0.0, 1.0);
                    let o = space.object_mut(obj)?;
                    for (i, b) in s.bones.iter().enumerate() {
                        let target = list.iter().find(|x| x.0 == b.name).map(|x| x.1);
                        let now = o.pose.get(&(i as u32)).copied().unwrap_or_default();
                        let to = target.unwrap_or_default();
                        let new = BonePose {
                            rot: now.rot.slerp(to.rot, mix),
                            pos: lerp(now.pos, to.pos, mix),
                        };
                        if new == BonePose::default() {
                            o.pose.remove(&(i as u32));
                        } else {
                            o.pose.insert(i as u32, new);
                        }
                    }
                }
                "move" => {
                    let b = a.need(3, "the bone")?;
                    let s = skeleton(space, obj)?;
                    let i = bone_index(&s, b)? as u32;
                    let pos = [a.num(4, "x")?, a.num(5, "y")?, a.num(6, "z")?];
                    space.object_mut(obj)?.pose.entry(i).or_default().pos = pos;
                }
                "limit" => {
                    let b = a.need(3, "the bone")?;
                    let mut s = (*skeleton(space, obj)?).clone();
                    let i = bone_index(&s, b)?;
                    s.bones[i].limit = if a.word(4) == Some("off") {
                        None
                    } else {
                        let mut l = [[0.0; 2]; 3];
                        for (k, v) in l.iter_mut().flatten().enumerate() {
                            *v = a.num(4 + k, "a limit")?;
                        }
                        Some(l)
                    };
                    space.object_mut(obj)?.skel = Some(Arc::new(s));
                }
                bone => {
                    let s = skeleton(space, obj)?;
                    let i = bone_index(&s, bone)?;
                    let e = [a.num(3, "x")?, a.num(4, "y")?, a.num(5, "z")?];
                    let rot = Quat::euler(limited(&s.bones[i], e));
                    space.object_mut(obj)?.pose.entry(i as u32).or_default().rot = rot;
                }
            }
        }
        "ik" => {
            let end = a.need(2, "leftArm, rightArm, leftLeg, rightLeg or a bone")?;
            let t = [a.num(3, "x")?, a.num(4, "y")?, a.num(5, "z")?];
            let pole = a.get("pole").map(vec3).transpose()?;
            reach(space, obj, end, t, pole)?;
        }
        "hand" => {
            let side = match a.need(2, "L or R")? {
                "L" | "left" => "left",
                "R" | "right" => "right",
                o => return Err(format!("L or R, not {o}")),
            };
            hand(space, obj, side, a.need(3, "the shape")?, a.f("amount", 1.0)?.clamp(0.0, 1.5))?;
        }
        "clip" => {
            if a.word(2) == Some("copy") {
                let from = crate::ops::object_ref(space, a.need(3, "the other object")?)?;
                return crate::retarget::copy_clips(space, from, obj, a.get("name"));
            }
            let name = unquote(a.need(2, "the clip")?).to_string();
            let o = space.object_mut(obj)?;
            if name == "none" {
                o.playing = None;
            } else {
                let has = |n: &str| o.clips.iter().any(|c| c.name == n);
                if !has(&name) {
                    return Err(format!("there is no animation {name}"));
                }
                let mix = match a.get("mix") {
                    Some(m) if has(m) => {
                        Some((m.to_string(), a.f("mixtime", 0.0)?, a.f("w", 0.5)?))
                    }
                    Some(m) => return Err(format!("there is no animation {m}")),
                    None => None,
                };
                let time = a.f("time", 0.0)?;
                // Any setting of the timeline makes the clip run with it.
                let keys = ["start", "speed", "loop", "from", "to", "step", "fps"];
                let run = if keys.iter().any(|k| a.get(k).is_some()) {
                    let old = o.playing.as_ref().filter(|p| p.name == name).and_then(|p| p.run);
                    let length = o.clips.iter().find(|c| c.name == name).map_or(0.0, |c| c.length);
                    let was = old.unwrap_or(Run {
                        start: 0.0,
                        speed: 1.0,
                        looping: true,
                        from: 0.0,
                        to: length,
                        step: 1,
                        fps: 24.0,
                    });
                    let from = a.f("from", was.from)?.clamp(0.0, length);
                    Some(Run {
                        start: a.f("start", was.start)?,
                        speed: a.f("speed", was.speed)?.clamp(0.01, 100.0),
                        looping: a.f("loop", f64::from(u8::from(was.looping)))? >= 0.5,
                        from,
                        to: a.f("to", was.to)?.clamp(from, length),
                        step: a.f("step", f64::from(was.step))?.clamp(1.0, 12.0) as u32,
                        fps: a.f("fps", was.fps)?.clamp(1.0, 240.0),
                    })
                } else {
                    None
                };
                let time = run.map_or(time, |r| r.time(time * r.fps + r.start));
                o.playing = Some(Playing { name, time, mix, run });
            }
        }
        "shape" => {
            let name = unquote(a.need(2, "the shape")?).to_string();
            let v = number(a.need(3, "the weight")?)?.clamp(-2.0, 2.0);
            let o = space.object_mut(obj)?;
            if v == 0.0 {
                o.shapes.remove(&name);
            } else {
                o.shapes.insert(name, v);
            }
        }
        "expr" => {
            let name = unquote(a.need(2, "the expression")?);
            let s = skeleton(space, obj)?;
            let w = a.num_or(3, 1.0)?.clamp(0.0, 1.0);
            let list = s.expressions.get(name).ok_or(format!("there is no expression {name}"))?;
            let o = space.object_mut(obj)?;
            for (shape, v) in list {
                if w == 0.0 {
                    o.shapes.remove(shape);
                } else {
                    o.shapes.insert(shape.clone(), v * w);
                }
            }
        }
        _ => return Err(format!("unknown: {verb}")),
    }
    Ok(())
}
