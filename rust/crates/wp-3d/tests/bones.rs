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
