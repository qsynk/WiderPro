mod common;
use common::*;
use wp_3d::Space;

#[test]
fn ready_shapes_are_closed_and_face_outwards() {
    for shape in [
        "cube",
        "cyl",
        "cone",
        "sph",
        "ico",
        "torus",
        "capsule",
        "stairs",
        "arch",
        "pipe",
        "outline pts=0,0;1,0;1,1;0,1 depth=0.3",
        "outline pts=0,0;2,0;2,2;0,2 holes=0.5,0.5;1.5,0.5;1.5,1.5;0.5,1.5 depth=0.4 bevel=0.05",
        "mannequin",
        "hand",
    ] {
        let s = make(&format!("obj + {shape}"));
        let m = mesh(&s);
        m.check().unwrap();
        assert!(volume(&m) > 0.0, "{shape} is inside out");
        if shape != "mannequin" && shape != "hand" {
            closed(&m, shape);
        }
    }
    let flat = mesh(&make("obj + plane"));
    assert_eq!(flat.faces(), 1);
    assert!(flat.normal(0)[1] > 0.99);
}

#[test]
fn a_cube_has_the_volume_and_a_hole_takes_some_away() {
    let v = volume(&mesh(&make("obj + cube size=2")));
    assert!((v - 8.0).abs() < 1e-6);
    let ring = "obj + outline pts=0,0;2,0;2,2;0,2 holes=0.5,0.5;1.5,0.5;1.5,1.5;0.5,1.5 depth=1";
    assert!((volume(&mesh(&make(ring))) - 3.0).abs() < 1e-5);
}

#[test]
fn extrude_and_inset() {
    let s = make("obj + plane size=1\nsel f all\next 1");
    let m = mesh(&s);
    closed(&m, "an extruded plane");
    assert!((volume(&m) - 1.0).abs() < 1e-6);
    let m = mesh(&make("obj + cube\nsel facing up\nins 0.2\next -0.5"));
    closed(&m, "a sunk top");
    assert!((volume(&m) - (1.0 - 0.6 * 0.6 * 0.5)).abs() < 1e-5);
    let m = mesh(&make("obj + cube\nsel f all\next 0.5 mode=each"));
    closed(&m, "every face extruded");
    assert!((volume(&m) - 4.0).abs() < 1e-5);
    let m = mesh(&make("obj + cube\nsel facing up\next 1 mode=normals"));
    assert!((volume(&m) - 2.0).abs() < 1e-5);
}

#[test]
fn bevel_rounds_a_cube() {
    for segs in [1, 2, 4] {
        let m = mesh(&make(&format!("obj + cube\nbev 0.1 {segs}")));
        closed(&m, "a bevelled cube");
        let v = volume(&m);
        assert!(v < 1.0 && v > 0.9, "{segs}: {v}");
    }
    let one = mesh(&make("obj + cube\nsel e 2:3\nbev 0.1"));
    closed(&one, "one bevelled edge");
    assert!((volume(&one) - (1.0 - 0.005)).abs() < 1e-4, "{}", volume(&one));
    let point = mesh(&make("obj + cube\nsel v 7\nbev 0.2 verts=1"));
    closed(&point, "a cut corner");
    assert_eq!(point.faces(), 7);
}

#[test]
fn loop_cut_knife_and_friends() {
    let m = mesh(&make("obj + cube\nsel e 0:1\ncut 2"));
    closed(&m, "loop cut");
    assert_eq!(m.faces(), 14);
    let m = mesh(&make("obj + cube\nknife 0,-1,0 0,1,0"));
    closed(&m, "knife");
    assert_eq!(m.faces(), 10);
    let m = mesh(&make("obj + cube\nsel facing up\ndel\nsel none\nfill"));
    closed(&m, "filled again");
    let m = mesh(&make("obj + cube\nsel facing up\ndel\nsel facing down\next 0.3"));
    m.check().unwrap();
    let m = mesh(&make("obj + cube\nsub 2"));
    closed(&m, "subdivided");
    assert_eq!(m.faces(), 96);
    assert!((volume(&m) - 1.0).abs() < 1e-5);
    let m = mesh(&make("obj + cube\nsub 2 smooth=1"));
    closed(&m, "rounded");
    assert!(volume(&m) < 0.8);
    let m = mesh(&make("obj + cube\nsel f 4\nsub"));
    closed(&m, "one face cut");
    let m = mesh(&make("obj + cube\nsel f all\ndiss"));
    assert_eq!(m.faces(), 6, "a closed shape cannot become one face");
    let m = mesh(&make("obj + cube\nknife 0,-1,0 0,1,0\nsel facing up\ndiss"));
    closed(&m, "two tops joined");
    let m = mesh(&make("obj + cube\nsel v 4,5,6,7\nmerge"));
    closed(&m, "a pyramid");
    let bridge = make("obj + cube\nsel facing up\next 1\nsel facing up\next 1");
    closed(&mesh(&bridge), "tower");
    let m = mesh(&make(
        "obj + plane\nmv 0 1 0\nobj + plane name=low\nobj join Plane low\nsel f all\nbridge",
    ));
    assert_eq!(m.faces(), 4);
}

#[test]
fn selections() {
    let s = make("obj + cyl seg=8\nsel loop 0:1");
    assert_eq!(s.state.sel.edges.len(), 8);
    let s = make("obj + cyl seg=8\nsel ring 0:8");
    assert_eq!(s.state.sel.edges.len(), 8);
    let s = make("obj + cube\nsel f 0\nsel grow");
    assert_eq!(s.state.sel.items.len(), 5);
    let s = make("obj + cube\nsel f 0\nsel linked");
    assert_eq!(s.state.sel.items.len(), 6);
    let s = make("obj + cube\nsel f 0\nsel invert");
    assert_eq!(s.state.sel.items.len(), 5);
    let mut s = make("obj + cube");
    let before = s.hash();
    let e = wp_3d::apply(&mut s, "mv 1 0 0\nsel f 99").unwrap_err();
    assert!(e.starts_with("line 2"), "{e}");
    assert_eq!(s.hash(), before, "a script that fails changes nothing");
    assert!(wp_3d::apply(&mut s, "obj + cube siez=2").is_err());
}

const HOUSE: &str = "
obj + cube w=4 h=2.5 d=3 at=0,1.25,0 name=house color=#e8d9b8
obj + cube w=1 h=1.8 d=1 at=0,0.9,1.5 name=door
obj + cube w=0.8 h=0.8 d=1 at=1.3,1.5,1.5 name=window
obj + cube w=0.8 h=0.8 d=1 at=-1.3,1.5,1.5 name=window2
sel obj house
bool - door
bool - window
bool - window2
";

#[test]
fn a_house_with_a_door_and_windows() {
    let s = make(HOUSE);
    let m = mesh(&s);
    closed(&m, "the house");
    let holes = 1.0 * 1.8 * 0.5 + 2.0 * 0.8 * 0.8 * 0.5;
    assert!((volume(&m) - (30.0 - holes)).abs() < 1e-3, "{}", volume(&m));
    assert!(m.faces() < 40, "the walls are whole again: {}", m.faces());
    // The tool shapes are hidden and can still be moved.
    let mut t = s.clone();
    wp_3d::apply(&mut t, "xf door at=1,0.9,1.5\nsel obj house").unwrap();
    closed(&mesh(&t), "the house with the door moved");
}

#[test]
fn union_and_intersection() {
    for (op, want) in [("+", 1.875), ("&", 0.125), ("-", 0.875)] {
        let s = make(&format!(
            "obj + cube name=a\nobj + cube name=b at=0.5,0.5,0.5\nsel obj a\nbool {op} b"
        ));
        let m = mesh(&s);
        closed(&m, op);
        assert!((volume(&m) - want).abs() < 1e-5, "{op}: {}", volume(&m));
    }
    // Round against flat.
    let s = make("obj + cube name=a\nobj + sph r=0.65 name=b seg=16 rings=8\nsel obj a\nbool - b");
    let m = mesh(&s);
    closed(&m, "a hollowed cube");
}

#[test]
fn modifiers_stay_changeable() {
    let s = make("obj + cube\nmv 1 0 0\nmir x");
    assert!((volume(&mesh(&s)) - 2.0).abs() < 1e-5);
    let mut s = make("obj + cube\nsel f all\nmv 0.5 0 0\nmir x");
    closed(&mesh(&s), "mirrored halves that touch");
    wp_3d::apply(&mut s, "mod - 0\nmod + arr n=3 offset=2,0,0").unwrap();
    assert_eq!(mesh(&s).faces(), 18);
    wp_3d::apply(&mut s, "mod set 0 n=5").unwrap();
    assert_eq!(mesh(&s).faces(), 30);
    wp_3d::apply(&mut s, "mod apply").unwrap();
    assert_eq!(mesh(&s).faces(), 30);
    for (line, what) in [
        ("mod + sol t=0.05", "solidify"),
        ("mod + circle n=6 radius=2", "circle"),
        ("mod + bev w=0.05 segs=2", "bevel"),
        ("mod + sub levels=2", "subdivide"),
        ("mod + bend angle=60", "bend"),
        ("mod + twist angle=90", "twist"),
        ("mod + taper factor=0.5", "taper"),
    ] {
        let shape = if what == "solidify" { "plane" } else { "cube" };
        let m = mesh(&make(&format!("obj + {shape}\n{line}")));
        closed(&m, what);
        assert!(volume(&m) > 0.0, "{what}");
    }
    let vase = mesh(&make("obj + plane size=1 at=0,0,0\nsel f all\nmv 2 0 0\nmod + screw axis=z"));
    closed(&vase, "screw");
    let fine = mesh(&make("obj + sph seg=48 rings=24"));
    let coarse = mesh(&make("obj + sph seg=48 rings=24\nmod + dec ratio=0.2"));
    assert!(coarse.triangle_count() < fine.triangle_count() / 3);
    assert!((volume(&coarse) - volume(&fine)).abs() < 0.05);
}

#[test]
fn sculpting_and_soft_moves() {
    let base = "obj + ico r=1 level=4";
    let plain = volume(&mesh(&make(base)));
    for brush in ["draw", "inflate"] {
        let m = mesh(&make(&format!("{base}\nsculpt {brush} at=0,1,0 r=0.6 s=1")));
        assert!(volume(&m) > plain + 0.001, "{brush}");
    }
    for brush in ["smooth", "grab", "pinch", "flatten"] {
        let mut s = make(base);
        let before = s.hash();
        wp_3d::apply(&mut s, &format!("sculpt {brush} at=0.6,0.8,0 r=0.5 s=1 by=0,0.3,0 mirror=x"))
            .unwrap();
        assert_ne!(s.hash(), before, "{brush}");
    }
    let m = mesh(&make("obj + plane cuts=8\nsel v 40\nmv 0 1 0 soft=0.8"));
    let raised = m.pos.iter().filter(|p| p[1] > 0.01).count();
    assert!(raised > 4 && raised < 40, "{raised}");
}

#[test]
fn texture_coordinates() {
    for way in ["box", "cyl", "sph", "plane", "unwrap"] {
        let s = make(&format!("obj + cyl seg=12\nuv {way}"));
        let m = mesh(&s);
        assert_eq!(m.uvs[0].len(), m.corner.len(), "{way}");
        if way == "unwrap" {
            assert!(m.uvs[0].iter().flatten().all(|&v| (-0.001..=1.001).contains(&v)));
        }
    }
}

#[test]
fn a_clone_is_not_changed_and_the_same_script_gives_the_same_scene() {
    let a = make(HOUSE);
    let mut b = a.clone();
    wp_3d::apply(&mut b, "obj + sph").unwrap();
    assert_ne!(a.hash(), b.hash());
    assert_eq!(a.hash(), make(HOUSE).hash());
    assert!(a.revision != make(HOUSE).revision);
    let mesh_hash = |s: &Space| {
        let mut h = wp_3d::hash::Fnv::default();
        h.bytes(&wp_3d::save::mesh_bytes(&mesh(s)));
        h.0
    };
    // The same number on every system.
    let golden = make(
        "obj + ico level=2\nrot 10 20 30\nsel facing up angle=40\next 0.2\nbev 0.02 2\nmod + sub",
    );
    assert_eq!(mesh_hash(&golden), 5_997_240_386_446_634_573);
}

#[test]
fn bad_input_is_refused_not_fatal() {
    let mut s = make("obj + cube");
    for line in [
        "nonsense",
        "obj + tesseract",
        "sel f 0-4000000000",
        "ext x",
        "sub 99999",
        "bool - nobody",
        "mod + arr n=1000000",
        "obj parent Cube Cube",
        "obj + pipe pts=1,2",
        "sel e 0:99",
        "obj + cube size=nan",
        "set obj/Cube/pos/w 1",
    ] {
        let _ = wp_3d::apply(&mut s, line);
    }
    s.mesh_of(s.state.sel.obj).unwrap().check().unwrap();
    assert!(wp_3d::apply(&mut s, "nonsense").is_err());
    assert!(wp_3d::apply(&mut s, "sel f 0-4000000000").is_err());
    assert!(wp_3d::apply(&mut s, "set obj/Cube/pos/w 1").is_err());
}

#[test]
fn modifiers_can_be_switched_off_and_put_in_another_order() {
    let mut s = make("obj + cube\nmod + arr 3 2 0 0\nmod + sub 1");
    let count = |s: &wp_3d::Space| wp_3d::eval::modified(s, s.state.sel.obj).unwrap().faces();
    let both = count(&s);
    wp_3d::apply(&mut s, "mod off 1").unwrap();
    assert_eq!(count(&s), 18);
    wp_3d::apply(&mut s, "mod move 1 0").unwrap();
    let q = wp_3d::query::query(&s, "object Cube").unwrap();
    assert!(q.find("\"sub\"").unwrap() < q.find("\"arr\"").unwrap() && q.contains("\"on\":false"));
    wp_3d::apply(&mut s, "mod on 0").unwrap();
    assert_eq!(count(&s), both);
    wp_3d::apply(&mut s, "mod off 0\nmod - 0").unwrap();
    assert_eq!(count(&s), 18);
}

#[test]
fn a_choice_can_be_made_smaller() {
    let mut s = make("obj + plane cuts=4\nsel mode f\nsel all");
    wp_3d::apply(&mut s, "sel less").unwrap();
    assert_eq!(s.state.sel.items.len(), 16, "nothing borders on the whole");
    wp_3d::apply(&mut s, "sel f 0,1,2,4,5,6,8,9,10\nsel less").unwrap();
    assert_eq!(s.state.sel.items.len(), 4);
}

#[test]
fn a_profile_turned_round_is_a_closed_solid_with_sharp_corners() {
    let s = make("obj + lathe pts=0.5,0;0.5,1;0.2,1.1 seg=32");
    let m = mesh(&s);
    assert_eq!(open_and_bad(&m), (0, 0));
    let body = std::f64::consts::PI * 0.25;
    let neck = std::f64::consts::PI * 0.1 / 3.0 * (0.25 + 0.1 + 0.04);
    assert!((volume(&m) - body - neck).abs() < 0.02, "{}", volume(&m));
    assert!(m.marks.values().filter(|&&k| k == wp_3d::mesh::SHARP).count() >= 96);
}
