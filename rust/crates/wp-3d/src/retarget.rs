//! A clip of one figure played by another: bones are paired by the part of a
//! person they are, and their turns from the rest pose are carried over.

use crate::math::*;
use crate::model::*;
use std::sync::Arc;

/// Samples a second of a copied clip.
const RATE: f64 = 24.0;
const MOST_SAMPLES: usize = 24 * 120;

/// The part of a person a bone is, from its human name or, for files without
/// one, from the usual words in its name.
pub fn part_of(bone: &Bone) -> Option<String> {
    if !bone.human.is_empty() {
        return Some(bone.human.clone());
    }
    let lower = bone.name.to_lowercase();
    let name = lower.rsplit([':', '|']).next().unwrap_or(&lower);
    let flat: String = name.chars().filter(char::is_ascii_alphanumeric).collect();
    let ends = |side: &str| {
        ['.', '_', '-', ' '].iter().any(|&c| {
            name.ends_with(&format!("{c}{side}")) || name.starts_with(&format!("{side}{c}"))
        })
    };
    let side = if flat.contains("left") || ends("l") {
        "left"
    } else if flat.contains("right") || ends("r") {
        "right"
    } else {
        ""
    };
    let has = |words: &[&str]| words.iter().any(|w| flat.contains(w));
    if has(&["thumb", "index", "middle", "ring", "little", "pinky", "finger", "ik", "pole"]) {
        return None;
    }
    let limb = if side.is_empty() {
        None
    } else if has(&["forearm", "lowerarm", "elbow"]) {
        Some("LowerArm")
    } else if has(&["shoulder", "clavicle"]) {
        Some("Shoulder")
    } else if has(&["hand", "wrist"]) {
        Some("Hand")
    } else if has(&["arm"]) {
        Some("UpperArm")
    } else if has(&["upleg", "upperleg", "thigh"]) {
        Some("UpperLeg")
    } else if has(&["toe"]) {
        Some("Toes")
    } else if has(&["foot", "ankle"]) {
        Some("Foot")
    } else if has(&["leg", "shin", "calf", "knee"]) {
        Some("LowerLeg")
    } else {
        None
    };
    if let Some(limb) = limb {
        return Some(format!("{side}{limb}"));
    }
    let part = if has(&["hips", "pelvis"]) {
        "hips"
    } else if has(&["upperchest", "spine2", "spine3"]) {
        "upperChest"
    } else if has(&["chest", "spine1"]) {
        "chest"
    } else if has(&["spine"]) {
        "spine"
    } else if has(&["neck"]) {
        "neck"
    } else if has(&["head"]) && !has(&["end", "top"]) {
        "head"
    } else {
        return None;
    };
    Some(part.into())
}

struct Figure {
    rest: Vec<Xf>,
    parts: Vec<Option<String>>,
}

impl Figure {
    fn new(skel: &Skeleton) -> Self {
        let mut parts: Vec<Option<String>> = skel.bones.iter().map(part_of).collect();
        // One bone a part: the first, which is the one nearest the root.
        for i in 0..parts.len() {
            if parts[..i].contains(&parts[i]) {
                parts[i] = None;
            }
        }
        Figure { rest: crate::rig::rest_world(skel), parts }
    }
    fn find(&self, part: &str) -> Option<usize> {
        self.parts.iter().position(|p| p.as_deref() == Some(part))
    }
    fn place(&self, part: &str) -> Option<V3> {
        self.find(part).map(|i| self.rest[i].t)
    }
    /// Across to the figure's left, up, and ahead: how its skeleton lies.
    fn frame(&self) -> Option<Quat> {
        let left = self.place("leftUpperLeg").or_else(|| self.place("leftUpperArm"))?;
        let right = self.place("rightUpperLeg").or_else(|| self.place("rightUpperArm"))?;
        let up = sub(self.place("head").or_else(|| self.place("chest"))?, self.place("hips")?);
        let across = norm(sub(left, right));
        let up = norm(sub(up, mul(across, dot(up, across))));
        if across == [0.0; 3] || up == [0.0; 3] {
            return None;
        }
        Some(Quat::from_columns(across, up, cross(across, up)))
    }
    /// How high the hips stand over the lower foot.
    fn height(&self, up: V3) -> f64 {
        let hips = self.place("hips").map_or(0.0, |p| dot(p, up));
        let foot = ["leftFoot", "rightFoot"]
            .iter()
            .filter_map(|f| self.place(f))
            .map(|p| dot(p, up))
            .fold(f64::INFINITY, f64::min);
        if foot.is_finite() { (hips - foot).abs() } else { 0.0 }
    }
    /// The way an arm or leg bone points at rest.
    fn direction(&self, part: &str) -> Option<V3> {
        let (side, limb) =
            ["left", "right"].iter().find_map(|s| part.strip_prefix(s).map(|l| (*s, l)))?;
        let next = match limb {
            "UpperArm" => "LowerArm",
            "LowerArm" => "Hand",
            "UpperLeg" => "LowerLeg",
            "LowerLeg" => "Foot",
            _ => return None,
        };
        let a = self.place(part)?;
        let b = self.place(&format!("{side}{next}"))?;
        Some(norm(sub(b, a)))
    }
}

/// Copies the clips of `from` (or the one called `only`) onto the bones of `to`.
pub fn copy_clips(space: &mut Space, from: u32, to: u32, only: Option<&str>) -> Result<(), String> {
    let (source, target) = (space.object(from)?.clone(), space.object(to)?.clone());
    let (Some(ss), Some(ts)) = (source.skel.as_deref(), target.skel.as_deref()) else {
        return Err("both need bones".into());
    };
    if from == to {
        return Err("these are the figure's own animations".into());
    }
    if source.clips.is_empty() {
        return Err(format!("{} has no animation", source.name));
    }
    let (a, b) = (Figure::new(ss), Figure::new(ts));
    let pairs: Vec<Option<usize>> =
        b.parts.iter().map(|p| p.as_deref().and_then(|p| a.find(p))).collect();
    let (Some(fa), Some(fb)) = (a.frame(), b.frame()) else {
        return Err("the bones do not match: hips, head and both legs are needed".into());
    };
    if pairs.iter().flatten().count() < 6 {
        return Err("the bones do not match".into());
    }
    // From the source skeleton's space into the target's.
    let align = fb.after(fa.conj()).normalised();
    let up = fb.rotate([0.0, 1.0, 0.0]);
    let scale = {
        let (ha, hb) = (a.height(fa.rotate([0.0, 1.0, 0.0])), b.height(up));
        if ha > 1e-6 && hb > 1e-6 { hb / ha } else { 1.0 }
    };
    // Arms held out and arms hanging at rest are brought together first. A
    // hand or foot goes by the correction of the bone above it.
    let mut correct = vec![Quat::ID; ts.bones.len()];
    for (i, part) in b.parts.iter().enumerate() {
        let Some(part) = part else { continue };
        if let (Some(d), Some(e)) = (b.direction(part), a.direction(part)) {
            correct[i] = Quat::between(d, align.rotate(e));
        } else if (part.ends_with("Hand") || part.ends_with("Foot"))
            && let Ok(p) = usize::try_from(ts.bones[i].parent)
        {
            correct[i] = correct[p];
        }
    }

    let mut clips: Vec<Clip> = (*target.clips).clone();
    let mut made = 0;
    for clip in source.clips.iter().filter(|c| only.is_none_or(|n| c.name == n)) {
        let samples = ((clip.length * RATE).ceil() as usize).min(MOST_SAMPLES) + 1;
        let mut turns: Vec<Vec<f32>> = vec![Vec::new(); ts.bones.len()];
        let mut moves: Vec<f32> = Vec::new();
        let mut times = Vec::with_capacity(samples);
        let mut before = vec![Quat::ID; ts.bones.len()];
        for k in 0..samples {
            let time = (k as f64 / RATE).min(clip.length);
            times.push(time as f32);
            let now = crate::rig::clip_world(&source, ss, &clip.name, time);
            let mut world: Vec<Quat> = Vec::with_capacity(ts.bones.len());
            for (i, bone) in ts.bones.iter().enumerate() {
                let parent = usize::try_from(bone.parent).ok().filter(|&p| p < i);
                let above = parent.map_or(Quat::ID, |p| world[p]);
                let w = match pairs[i] {
                    Some(j) => {
                        let moved = now[j].rotation().after(a.rest[j].rotation().conj());
                        align
                            .after(moved)
                            .after(align.conj())
                            .after(correct[i])
                            .after(b.rest[i].rotation())
                            .normalised()
                    }
                    None => above.after(bone.rot).normalised(),
                };
                world.push(w);
                if let Some(j) = pairs[i] {
                    let mut local = above.conj().after(w).normalised();
                    // The same half of the sphere as before: no long way round.
                    if k > 0 && (0..4).map(|c| local.0[c] * before[i].0[c]).sum::<f64>() < 0.0 {
                        local = Quat(local.0.map(|v| -v));
                    }
                    before[i] = local;
                    turns[i].extend(local.0.iter().map(|&v| v as f32));
                    if b.parts[i].as_deref() == Some("hips") {
                        let step = mul(align.rotate(sub(now[j].t, a.rest[j].t)), scale);
                        let place = add(b.rest[i].t, step);
                        let local = parent.map_or(place, |p| b.rest[p].inverse().point(place));
                        moves.extend(local.iter().map(|&v| v as f32));
                    }
                }
            }
        }
        let mut tracks = Vec::new();
        for (i, values) in turns.into_iter().enumerate() {
            if !values.is_empty() {
                let bone = Some(i as u32);
                tracks.push(Track { bone, channel: Channel::Turn, times: times.clone(), values });
            }
        }
        if let (Some(hips), false) = (b.find("hips"), moves.is_empty()) {
            let bone = Some(hips as u32);
            tracks.push(Track { bone, channel: Channel::Move, times, values: moves });
        }
        let copy = Clip { name: clip.name.clone(), length: clip.length, tracks };
        match clips.iter_mut().find(|c| c.name == copy.name) {
            Some(old) => *old = copy,
            None => clips.push(copy),
        }
        made += 1;
    }
    if made == 0 {
        return Err("there is no such animation".into());
    }
    let o = space.object_mut(to)?;
    o.clips = Arc::new(clips);
    // The clip says how these bones stand: a pose on top would be added to it.
    o.pose.retain(|&i, _| pairs.get(i as usize).copied().flatten().is_none());
    Ok(())
}
