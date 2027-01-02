mod common;
use common::*;
use wp_3d::Space;
use wp_3d::math::*;

/// Where a bone of the current figure begins, in the world.
fn joint(s: &Space, human: &str) -> V3 {
    let id = s.state.sel.obj;
    let skel = s.object(id).unwrap().skel.clone().unwrap();
    let i = skel.bones.iter().position(|b| b.human == human).unwrap();
    s.world(id).point(wp_3d::rig::bone_world(s, id)[i].t)
}

fn run(s: &mut Space, script: &str) {
    wp_3d::apply(s, script).unwrap();
}

#[test]
fn a_mannequin_has_the_proportions_asked_for() {
    for (heads, height) in [(3.0, 1.0), (7.0, 1.65), (8.5, 1.9)] {
        let s = make(&format!("obj + mannequin heads={heads} height={height}"));
        let head = height - joint(&s, "head")[1];
        assert!((head - height / heads).abs() < 1e-3, "{heads} heads: {head}");
        assert!(joint(&s, "leftFoot")[1] < height * 0.08);
    }
    let mut s = make("obj + mannequin name=a");
    run(&mut s, "pose a head 0 30 0");
    let narrow = joint(&s, "leftUpperArm")[0];
    run(&mut s, "figure a shoulders=1.4 heads=5");
    assert!(joint(&s, "leftUpperArm")[0] > narrow);
    assert!(!s.object(s.state.sel.obj).unwrap().pose.is_empty(), "the pose is kept");
}

#[test]
fn reaching_bends_the_limb_to_the_point_with_the_joint_to_the_pole() {
    let mut s = make("obj + mannequin name=a");
    let shoulder = joint(&s, "leftUpperArm");
    let target = add(shoulder, [0.15, -0.1, 0.3]);
    run(&mut s, &format!("ik a leftArm {} {} {}", target[0], target[1], target[2]));
    assert!(dist(joint(&s, "leftHand"), target) < 1e-4, "{:?}", joint(&s, "leftHand"));
    let pole = add(shoulder, [1.0, 0.0, 0.0]);
    run(
        &mut s,
        &format!(
            "ik a leftArm {} {} {} pole={},{},{}",
            target[0], target[1], target[2], pole[0], pole[1], pole[2]
        ),
    );
    assert!(dist(joint(&s, "leftHand"), target) < 1e-4);
    assert!(joint(&s, "leftLowerArm")[0] > (shoulder[0] + target[0]) / 2.0);
    // Too far: the arm stretches towards it.
    run(&mut s, "ik a rightLeg -0.1 0.5 3");
    assert!(joint(&s, "rightFoot")[2] > 0.4);
}

#[test]
fn mirroring_swaps_and_copies_sides_and_poses_are_kept() {
    let mut s = make("obj + mannequin name=a pose=0");
    run(&mut s, "pose a leftUpperArm 0 0 60\npose a leftLowerArm 0 -40 0\nhand a L point");
    let flip = |p: V3| [-p[0], p[1], p[2]];
    let left = joint(&s, "leftHand");
    let tip = joint(&s, "leftIndexDistal");
    run(&mut s, "pose a copy left");
    assert!(dist(joint(&s, "rightHand"), flip(left)) < 1e-6);
    assert!(dist(joint(&s, "rightIndexDistal"), flip(tip)) < 1e-6);
    run(&mut s, "pose a reset rightUpperArm\npose a mirror");
    assert!(dist(joint(&s, "rightHand"), flip(left)) < 1e-6);
    run(&mut s, "pose a save wave\npose a reset");
    let rest = joint(&s, "rightHand");
    run(&mut s, "pose a load wave mix=0.5");
    let half = joint(&s, "rightHand");
    run(&mut s, "pose a reset\npose a load wave");
    assert!(dist(joint(&s, "rightHand"), flip(left)) < 1e-6);
    assert!(dist(half, rest) > 0.05 && dist(half, flip(left)) > 0.05);
}

#[test]
fn limits_hold_and_the_skin_follows() {
    let mut s = make("obj + mannequin name=a pose=0");
    run(&mut s, "pose a limit head -20 20 -30 30 -10 10\npose a head 90 0 0");
    let bone = s.object(s.state.sel.obj).unwrap().skel.clone().unwrap();
    let i = bone.bones.iter().position(|b| b.human == "head").unwrap() as u32;
    let turn = s.object(s.state.sel.obj).unwrap().pose[&i].rot.to_euler();
    assert!((turn[0] - 20.0).abs() < 1e-6, "{turn:?}");
    let tall = |s: &Space| {
        let p = wp_3d::eval::posed(s, s.state.sel.obj).unwrap();
        p.pos.iter().map(|p| p[1]).fold(0.0, f64::max)
    };
    let before = tall(&s);
    run(&mut s, "pose a spine 70 0 0");
    assert!(tall(&s) < before - 0.15);
}

#[test]
fn a_hand_makes_shapes() {
    let mut s = make("obj + hand side=R name=h");
    let tip = |s: &Space| joint(s, "rightMiddleDistal");
    let open = tip(&s);
    for shape in wp_3d::rig::HANDS {
        run(&mut s, &format!("hand h R {shape}"));
    }
    run(&mut s, "hand h R fist");
    assert!(dist(tip(&s), open) > 0.03 && tip(&s)[1] < open[1], "curls to the palm");
    closed_enough(&s);
}

fn closed_enough(s: &Space) {
    mesh(s).check().unwrap();
}

#[test]
fn a_grabbed_wrist_goes_where_it_is_dragged() {
    let mut s = make("obj + mannequin name=a");
    let w = joint(&s, "rightHand");
    let to = [w[0] - 0.05, w[1] + 0.35, w[2] + 0.2];
    run(&mut s, &format!("grab a rightHand {} {} {}", to[0], to[1], to[2]));
    assert!(dist(joint(&s, "rightHand"), to) < 0.01);
    // Out of reach: the arm is stretched towards it.
    run(&mut s, "grab a rightHand -5 1.4 0");
    let (shoulder, hand) = (joint(&s, "rightUpperArm"), joint(&s, "rightHand"));
    assert!(dist(shoulder, hand) > 0.4 && hand[0] < shoulder[0] - 0.4);
}

#[test]
fn dragged_hips_leave_the_feet_where_they_stand() {
    let mut s = make("obj + mannequin name=a");
    let (left, right) = (joint(&s, "leftFoot"), joint(&s, "rightFoot"));
    let hips = joint(&s, "hips");
    run(&mut s, &format!("grab a hips {} {} {}", hips[0], hips[1] - 0.25, hips[2]));
    assert!((joint(&s, "hips")[1] - (hips[1] - 0.25)).abs() < 1e-3);
    assert!(dist(joint(&s, "leftFoot"), left) < 0.01);
    assert!(dist(joint(&s, "rightFoot"), right) < 0.01);
    // The knees bend forwards.
    assert!(joint(&s, "leftLowerLeg")[2] > left[2] + 0.1);
}

#[test]
fn head_chest_and_elbow_follow_and_bones_can_be_pointed() {
    let mut s = make("obj + mannequin name=a");
    let head = joint(&s, "head");
    run(&mut s, &format!("grab a head {} {} {}", head[0] + 0.2, head[1] + 0.05, head[2]));
    assert!(joint(&s, "head")[0] > head[0] + 0.01);
    run(&mut s, "pose a reset\npose a point leftUpperArm 0 0 1\npose a point leftLowerArm 0 1 0");
    let (a, b, c) = (joint(&s, "leftUpperArm"), joint(&s, "leftLowerArm"), joint(&s, "leftHand"));
    assert!(b[2] - a[2] > 0.2 && (b[1] - a[1]).abs() < 0.01, "forwards");
    assert!(c[1] - b[1] > 0.18 && (c[2] - b[2]).abs() < 0.01, "up");
    run(&mut s, "grab a leftLowerArm 0.2 3 0");
    assert!(joint(&s, "leftLowerArm")[1] > joint(&s, "leftUpperArm")[1] + 0.2);
}

#[test]
fn one_finger_bends_alone() {
    let mut s = make("obj + mannequin name=a pose=0");
    let tip = |s: &Space, n: &str| joint(s, n)[1];
    let (index, middle) = (tip(&s, "leftIndexDistal"), tip(&s, "leftMiddleDistal"));
    run(&mut s, "finger a L index 1");
    assert!(tip(&s, "leftIndexDistal") < index - 0.01);
    assert!((tip(&s, "leftMiddleDistal") - middle).abs() < 1e-9);
    let q = wp_3d::query::query(&s, "bones a").unwrap();
    assert!(q.contains("\"leftIndexDistal\"") && q.contains("\"head\""));
}

#[test]
fn a_posed_figure_stands_on_the_ground() {
    let mut s = make("obj + mannequin name=a");
    run(
        &mut s,
        "pose a point leftUpperLeg 0 0 1\npose a point rightUpperLeg 0 0 1\npose a point leftLowerLeg 0 -1 0\npose a point rightLowerLeg 0 -1 0\nobj ground a",
    );
    // Sitting: the feet are on the floor and the hips a shin's length up.
    let (hip, knee, foot) =
        (joint(&s, "leftUpperLeg"), joint(&s, "leftLowerLeg"), joint(&s, "leftFoot"));
    assert!((hip[1] - knee[1]).abs() < 0.01 && foot[1] < 0.12 && hip[1] > 0.3, "{hip:?}");
    run(&mut s, "pose a reset\npose a hips -90 0 0\nobj ground a");
    let (head, foot) = (joint(&s, "head"), joint(&s, "leftFoot"));
    assert!(head[1] < 0.4 && foot[1] < 0.4, "{head:?} {foot:?}");
}

/// A mannequin with a one second clip that lifts its left arm and crouches.
fn with_a_clip(space: &mut Space) {
    use wp_3d::model::*;
    let id = space.state.sel.obj;
    let skel = space.object(id).unwrap().skel.clone().unwrap();
    let find = |h: &str| skel.bones.iter().position(|b| b.human == h).unwrap();
    let (arm, hips) = (find("leftUpperArm"), find("hips"));
    let rest = wp_3d::rig::rest_world(&skel);
    let above = rest[skel.bones[arm].parent as usize].rotation();
    let turn = above.conj().after(Quat::axis([0.0, 0.0, 1.0], 60.0)).after(rest[arm].rotation());
    let down: Vec<f32> = [skel.bones[hips].pos, sub(skel.bones[hips].pos, [0.0, 0.3, 0.0])]
        .iter()
        .flatten()
        .map(|&v| v as f32)
        .collect();
    let turns: Vec<f32> =
        [skel.bones[arm].rot, turn].iter().flat_map(|q| q.0).map(|v| v as f32).collect();
    let track = |bone: usize, channel, values| Track {
        bone: Some(bone as u32),
        channel,
        times: vec![0.0, 1.0],
        values,
    };
    space.object_mut(id).unwrap().clips = std::sync::Arc::new(vec![Clip {
        name: "wave".into(),
        length: 1.0,
        tracks: vec![track(arm, Channel::Turn, turns), track(hips, Channel::Move, down)],
    }]);
}

#[test]
fn a_clip_runs_with_the_frames_trimmed_looped_and_held() {
    let mut s = make("obj + mannequin name=a pose=0");
    with_a_clip(&mut s);
    let low = joint(&s, "leftHand")[1] - joint(&s, "hips")[1];
    run(&mut s, "clip a wave start=10 speed=1 fps=24 step=2 loop=1");
    let at = |s: &mut Space, frame: u32| {
        run(s, &format!("set frame {frame}"));
        joint(s, "leftHand")[1] - joint(s, "hips")[1]
    };
    assert!((at(&mut s, 0) - low).abs() < 1e-6, "before its start it waits");
    let half = at(&mut s, 22);
    assert!(half > low + 0.05);
    assert_eq!(at(&mut s, 23), half, "on twos");
    assert!(at(&mut s, 32) > half);
    assert!((at(&mut s, 34) - low).abs() < 1e-6, "round again after one second");
    run(&mut s, "clip a wave loop=0 speed=2 to=0.5");
    assert_eq!(at(&mut s, 60), half, "stops at the end of the part");
    // Kept in the file, and the same from a saved copy.
    let mut back = wp_3d::save::load(&wp_3d::save::save(&s)).unwrap();
    assert_eq!(at(&mut back, 60), half);
}

#[test]
fn another_figure_plays_the_clip() {
    let mut s = make("obj + mannequin name=a pose=0");
    with_a_clip(&mut s);
    // Taller, and made with its arms out instead of hanging.
    run(&mut s, "obj + mannequin name=b height=2.2 at=3,0,0");
    run(&mut s, "clip b copy a\nclip a wave time=1\nclip b wave time=1");
    let bone = |s: &Space, name: &str, human: &str| {
        let id = s.state.objects.iter().find(|(_, o)| o.name == name).map(|(&i, _)| i).unwrap();
        let skel = s.object(id).unwrap().skel.clone().unwrap();
        let i = skel.bones.iter().position(|b| b.human == human).unwrap();
        s.world(id).point(wp_3d::rig::bone_world(s, id)[i].t)
    };
    let arm = |s: &Space, who: &str| {
        norm(sub(bone(s, who, "leftLowerArm"), bone(s, who, "leftUpperArm")))
    };
    assert!(dot(arm(&s, "a"), arm(&s, "b")) > 0.999, "{:?} {:?}", arm(&s, "a"), arm(&s, "b"));
    let dropped = |s: &Space, who: &str| bone(s, who, "hips")[1];
    let (a, b) = (dropped(&s, "a"), dropped(&s, "b"));
    run(&mut s, "clip a none\nclip b none");
    let ratio = (dropped(&s, "b") - b) / (dropped(&s, "a") - a);
    assert!(ratio > 1.2 && ratio < 1.5, "a taller figure crouches further: {ratio}");
}

#[test]
fn bones_of_files_are_known_by_their_names() {
    use wp_3d::retarget::part_of;
    let part =
        |name: &str| part_of(&wp_3d::model::Bone { name: name.into(), ..Default::default() });
    for (name, is) in [
        ("mixamorig:LeftForeArm", "leftLowerArm"),
        ("upper_arm.R", "rightUpperArm"),
        ("Right_Thigh", "rightUpperLeg"),
        ("Shin.L", "leftLowerLeg"),
        ("Pelvis", "hips"),
        ("Spine1", "chest"),
    ] {
        assert_eq!(part(name).as_deref(), Some(is), "{name}");
    }
    assert_eq!(part("LeftHandIndex1"), None);
}
