mod common;
use common::*;
use wp_3d::render::{self, View};

fn alpha(p: u32) -> u32 {
    p >> 24
}
fn rgb(p: u32) -> [u32; 3] {
    [(p >> 16) & 255, (p >> 8) & 255, p & 255]
}

fn looking_front(script: &str) -> wp_3d::Space {
    make(&format!("{script}\ncam eye=0,0,4 target=0,0,0 lens=48"))
}

#[test]
fn a_cube_is_seen_flat_coloured_with_ink_round_it() {
    let s = looking_front("obj + cube color=#c04020\nline width=3 color=#000000");
    let view = View::new(200, 200);
    let f = render::render(&s, &view, render::COLOR | render::FLAT | render::DEPTH | render::ID)
        .unwrap();
    let at = |x: usize, y: usize| y * 200 + x;
    assert_eq!(alpha(f.color[at(5, 5)]), 0, "the background is clear");
    assert_eq!(rgb(f.flat[at(100, 100)]), [0xc0, 0x40, 0x20]);
    assert!((f.depth[at(100, 100)] - 3.5).abs() < 0.01);
    assert_eq!(f.id[at(100, 100)], s.state.sel.obj);
    assert!(f.depth[at(5, 5)].is_infinite());
    // The front face is 1 m wide at 3.5 m: 2 * 200 / 3.5 pixels, its left edge.
    let left = (100.0 - 400.0 / 3.5 / 2.0) as usize;
    assert!(rgb(f.color[at(left, 100)])[0] < 60, "a line at the edge");
    assert_eq!(f.paths.iter().filter(|l| l.points.len() > 1).count(), f.paths.len());
    assert!(!f.paths.is_empty());
}

#[test]
fn hidden_lines_are_left_out_and_crossings_drawn() {
    let s = looking_front("obj + cube size=0.4 at=0,0,-1\nobj + cube size=1");
    let f = render::render(&s, &View::new(200, 200), render::LINES).unwrap();
    let hidden = s.state.objects.keys().next().copied().unwrap();
    assert!(f.paths.iter().all(|l| l.object != hidden), "the cube behind shows no line");
    let s = looking_front("obj + cube\nobj + cube size=0.6 at=0,0,0.5");
    let f = render::render(&s, &View::new(200, 200), render::LINES).unwrap();
    let s2 = looking_front("obj + plane size=2\nrot 90 0 0\nobj + cube\nrot 0 45 0");
    let f2 = render::render(&s2, &View::new(200, 200), render::LINES).unwrap();
    assert!(f.paths.len() >= 2);
    assert!(f2.paths.iter().any(|l| l.kind == render::lines::INTERSECTION), "plane through cube");
}

#[test]
fn shade_shadow_and_layers() {
    let s = make(
        "obj + plane size=6 color=#808080\nobj + sph r=0.6 at=0,1.2,0 color=#ffffff\n\
         lt 2 az=0 el=60\ncam eye=0,3,5 target=0,0.5,0 lens=35\nline on=0",
    );
    let v = View::new(240, 180);
    let f = render::render(&s, &v, render::COLOR | render::SHADE | render::SHADOW | render::NORMAL)
        .unwrap();
    let grey = |p: u32| rgb(p)[0];
    assert!(f.shadow.iter().any(|&p| alpha(p) == 255 && grey(p) < 200), "a cast shadow");
    assert!(f.shadow.iter().any(|&p| alpha(p) == 255 && grey(p) == 255));
    assert!(f.shade.iter().any(|&p| alpha(p) == 255 && grey(p) < 200), "a shaded side");
    assert!(f.normal.iter().any(|&p| alpha(p) == 255));
    let mut off = v.clone();
    off.flags = render::NO_SHADOW;
    let g = render::render(&s, &off, render::COLOR).unwrap();
    assert_ne!(f.color, g.color);
}

#[test]
fn the_same_picture_every_time_and_on_one_thread() {
    let s = make(
        "obj + mannequin\nenv sky=1 grid=1 ao=1\nmat + g alpha=0.5 color=#3060ff\nobj + cube at=0.4,1,0.4 mat=g",
    );
    let v = View::new(320, 240);
    let a = render::render(&s, &v, render::COLOR).unwrap();
    let pool = rayon::ThreadPoolBuilder::new().num_threads(1).build().unwrap();
    let b = pool.install(|| render::render(&s, &v, render::COLOR).unwrap());
    assert!(a.color == b.color);
    assert!(a.color.iter().any(|&p| alpha(p) == 255));
}

#[test]
fn see_through_cameras_and_sizes() {
    let solid = looking_front("obj + plane size=1\nrot 90 0 0\nline on=0");
    let mut glass = solid.clone();
    let material = *glass.state.materials.keys().next().unwrap();
    wp_3d::apply(&mut glass, &format!("mat {material} alpha=0.5")).unwrap();
    let v = View::new(100, 100);
    let f = render::render(&glass, &v, render::COLOR).unwrap();
    assert!((i64::from(alpha(f.color[50 * 100 + 50])) - 128).abs() <= 2);
    for script in [
        "obj + cube\ncam ortho=3",
        "obj + cube\ncam upright=1 eye=0,0.2,4 target=0,2,0",
        "obj + cube size=30\ncam eye=0,0,1 target=0,0,0",
        "obj + cube\ncam eye=0,5,0 target=0,0,0",
    ] {
        let s = make(script);
        for (w, h) in [(1, 1), (65, 63), (300, 200)] {
            let mut v = View::new(w, h);
            v.flags = render::DRAFT | render::GRID;
            render::render(&s, &v, render::COLOR | render::LINES).unwrap();
        }
    }
    assert!(render::render(&solid, &View::new(0, 10), render::COLOR).is_err());
    assert!(render::render(&solid, &View::new(100_000, 100_000), render::COLOR).is_err());
}

#[test]
fn pictures_on_materials() {
    let mut s = looking_front("obj + plane size=1\nrot 90 0 0\nline on=0");
    let id = s.new_id();
    // Red on the left half, nothing on the right.
    let px = (0..64).map(|i| if i % 8 < 4 { 0xffff0000u32 } else { 0 }).collect();
    s.pictures.insert(id, wp_3d::model::Picture { w: 8, h: 8, px }.into());
    let material = *s.state.materials.keys().next().unwrap();
    wp_3d::apply(&mut s, &format!("mat {material} picture={id} color=#ffffff mode=flat")).unwrap();
    let f = render::render(&s, &View::new(100, 100), render::COLOR).unwrap();
    assert_eq!(f.color[50 * 100 + 40], 0xffff0000);
    assert_eq!(alpha(f.color[50 * 100 + 60]), 0);
}

#[test]
fn picking_and_projecting() {
    let s = looking_front("obj + cube");
    let v = View::new(200, 200);
    let hit = wp_3d::pick::pick(&s, &v, 110.0, 90.0).unwrap();
    assert_eq!(hit.object, s.state.sel.obj);
    assert_eq!(hit.face, 0, "the front");
    assert!((hit.point[2] - 0.5).abs() < 1e-6);
    assert_eq!(wp_3d::pick::pick(&s, &v, 2.0, 2.0).unwrap().object, 0);
    let (at, depth) = wp_3d::pick::project(&s, &v, [0.0, 0.0, 0.0]).unwrap();
    assert!((at[0] - 100.0).abs() < 1e-6 && (depth - 4.0).abs() < 1e-6);
    let lines = wp_3d::pick::overlay(&s, &v, s.state.sel.obj).unwrap();
    assert_eq!(lines.len(), 12);
    let mut doll = make("obj + mannequin\ncam eye=0,0.9,4 target=0,0.9,0");
    let v = View::new(400, 400);
    let (at, _) = wp_3d::pick::project(&doll, &v, [0.0, 1.55, 0.0]).unwrap();
    let hit = wp_3d::pick::pick(&doll, &v, at[0], at[1]).unwrap();
    assert!(hit.bone >= 0 && hit.bone_object == doll.state.sel.obj);
    wp_3d::apply(&mut doll, "sel obj none").unwrap();
}

#[test]
fn paint_over_the_picture_goes_onto_what_shows_there() {
    use wp_3d::render::{self, View};
    let mut s = wp_3d::Space::new();
    wp_3d::apply(
        &mut s,
        "obj + cube color=#808080 name=Box\nobj dup Box at=3,0,0\n\
         cam eye=0,0,5 target=0,0,0 lens=48\nline on=0\nenv shadow=0",
    )
    .unwrap();
    let mut view = View::new(200, 200);
    view.flags = render::NO_LINES;
    let shot = |s: &wp_3d::Space| render::render(s, &view, render::FLAT).unwrap().flat;
    let before = shot(&s);
    // A red stroke over the left half of the box, across its edge.
    let mut paint = vec![0u32; 200 * 200];
    for y in 90..110 {
        for x in 20..100 {
            paint[y * 200 + x] = 0xffff_0000;
        }
    }
    assert_eq!(wp_3d::project::paint_onto(&mut s, &view, &paint, 256).unwrap(), 1);
    let after = shot(&s);
    let at = |p: &[u32], x: usize, y: usize| p[y * 200 + x];
    assert_eq!(at(&after, 80, 100), 0xffff_0000);
    assert_eq!(at(&after, 120, 100), at(&before, 120, 100), "not painted there");
    assert_eq!(at(&after, 80, 70), at(&before, 80, 70));
    assert_eq!(at(&after, 30, 100), 0, "beside the box there is still nothing");
    // One face, not every face at once: the top, seen from above, has none.
    wp_3d::apply(&mut s, "cam eye=0,5,0.01 target=0,0,0").unwrap();
    assert!(!shot(&s).contains(&0xffff_0000));
    wp_3d::apply(&mut s, "cam eye=0,0,5 target=0,0,0").unwrap();
    // The copy keeps its own look, and the paint is saved.
    assert_eq!(s.pictures.len(), 1);
    let back = wp_3d::save::load(&wp_3d::save::save(&s)).unwrap();
    assert_eq!(at(&shot(&back), 80, 100), 0xffff_0000);
}

/// The picture of a script, and one pixel's red, green, blue and cover.
fn pixels(script: &str) -> impl Fn(usize, usize) -> [u32; 4] + use<> {
    use wp_3d::render::{self, View};
    let s = common::make(script);
    let view = View::new(200, 200);
    let px = render::render(&s, &view, render::COLOR).unwrap().color;
    move |x, y| {
        let c = px[y * 200 + x];
        [(c >> 16) & 255, (c >> 8) & 255, c & 255, c >> 24]
    }
}

const BOXES: &str = "obj + cube color=#606060 name=A at=-0.8,0,0\nobj + cube color=#606060 name=B at=0.8,0,0\n\
                     cam eye=0,0,5 target=0,0,0 lens=40\nline on=0\nenv shadow=0\n";

#[test]
fn lamps_spots_and_windows_light_what_they_are_meant_to() {
    let plain = pixels(BOXES);
    let (a, b) = (plain(73, 100), plain(127, 100));
    assert_eq!(a, b);
    let lamp = pixels(&format!("{BOXES}lt + point pos=0,0,2 color=#ff8000"));
    assert!(lamp(73, 100)[0] > a[0] + 40 && lamp(127, 100)[0] > a[0] + 40);
    let only = pixels(&format!("{BOXES}lt + point pos=0,0,2 color=#ff8000 only=A"));
    assert!(only(73, 100)[0] > a[0] + 40);
    assert_eq!(only(127, 100), b, "the other is not lit");
    let spot = pixels(&format!("{BOXES}lt + spot pos=-0.8,0,3 aim=-0.8,0,0 cone=25"));
    assert!(spot(73, 100)[0] > a[0] + 40);
    assert_eq!(spot(127, 100), b, "outside the cone");
    // A window behind the boxes does not light their fronts.
    let behind = pixels(&format!("{BOXES}lt + window pos=0,0,-2 az=180"));
    assert_eq!(behind(73, 100), a);
    let front = pixels(&format!("{BOXES}lt + window pos=0,0,2 az=180"));
    assert!(front(73, 100)[0] > a[0] + 40);
}

#[test]
fn shadow_colour_rim_metal_and_glass_change_the_look() {
    let ball = "obj + sph r=1 seg=48 rings=24 color=#808080 name=A\ncam eye=0,0,4 target=0,0,0 lens=40\nline on=0\nenv shadow=0\nlt 2 az=0 el=60\n";
    let plain = pixels(ball);
    let low = plain(100, 150);
    let dark = pixels(&format!("{ball}lt 2 dark=#ff4040"));
    assert!(dark(100, 150)[0] > dark(100, 150)[2] * 2, "{:?}", dark(100, 150));
    assert_eq!(dark(100, 70), plain(100, 70), "the lit side stays");
    let rim = pixels(&format!("{ball}env rim=1 rim_color=#00ff00"));
    assert!(rim(100 + 83, 100)[1] > 200 && rim(100 + 83, 100)[0] < 120, "{:?}", rim(183, 100));
    assert_eq!(rim(100, 100), plain(100, 100));
    let metal =
        pixels(&format!("{ball}mat A0 mode=metal").replace(
            "mat A0",
            "obj sel A\nsel all\nmat + m color=#808080 mode=metal\nmat use m\n#",
        ));
    assert_ne!(metal(100, 150), low);
    assert!(metal(100, 45)[0] > plain(100, 45)[0], "the sky in it");
    let glass = pixels(&ball.replace(
        "color=#808080 name=A",
        "color=#80c0ff name=A\nmat + g color=#80c0ff mode=glass\nsel all\nmat use g",
    ));
    assert!(glass(100, 100)[3] < 100, "seen through: {:?}", glass(100, 100));
    assert!(glass(100 + 66, 100)[3] > glass(100, 120)[3]);
}

#[test]
fn hidden_edges_can_be_drawn_dashed_and_lines_left_off_an_object() {
    use wp_3d::render::{self, View};
    let cube = "obj + cube name=A\ncam eye=2,2,4 target=0,0,0 lens=40\n";
    let lines = |script: &str| {
        let s = common::make(script);
        render::render(&s, &View::new(200, 200), render::COLOR | render::LINES)
            .unwrap()
            .lines
            .iter()
            .filter(|&&p| p >> 24 > 128)
            .count()
    };
    let seen = lines(cube);
    let all = lines(&format!("{cube}line hidden=1"));
    assert!(all > seen + 60 && all < seen * 2, "{seen} {all}");
    assert_eq!(lines(&format!("{cube}obj lines A 0")), 0);
}
