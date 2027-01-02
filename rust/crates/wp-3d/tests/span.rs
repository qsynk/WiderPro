//! The quick way for the finished picture gives what the full way gives.
use wp_3d::render::{self, View};

/// The same everywhere but at single pixels on an edge, where one or the other of
/// its two sides is asked, and there nearly.
fn same_distances(name: &str, a: &[f32], b: &[f32]) {
    let mut off = 0;
    for (a, b) in a.iter().zip(b) {
        assert_eq!(a.is_finite(), b.is_finite(), "{name}: {a} and {b}");
        if a != b && (a - b).abs() > a.abs() * 1e-3 {
            assert!((a - b).abs() < a.abs() * 0.05, "{name}: {a} and {b}");
            off += 1;
        }
    }
    assert!(off * 200 < a.len(), "{name}: {off} of {} distances differ", a.len());
}

fn compare(name: &str, script: &str, flags: u32) {
    let mut space = wp_3d::Space::new();
    wp_3d::apply(&mut space, script).unwrap();
    let mut view = View::new(700, 420);
    view.flags = flags;
    // Asking for another pass as well takes the full way.
    let full = render::render(&space, &view, render::COLOR | render::FLAT | render::DEPTH).unwrap();
    let quick = render::render(&space, &view, render::COLOR | render::DEPTH).unwrap();
    let (mut worst, mut off) = (0, 0);
    for (a, b) in full.color.iter().zip(&quick.color) {
        let d = [0, 8, 16, 24].map(|s| ((a >> s) & 255).abs_diff((b >> s) & 255)).into_iter().max();
        worst = worst.max(d.unwrap());
        off += usize::from(d.unwrap() > 3);
    }
    // A level of rounding, and single pixels where the edge of a shade runs
    // between two triangles of a round surface.
    assert!(off * 1000 < full.color.len(), "{name}: {off} pixels differ, by up to {worst}");
    same_distances(name, &full.depth, &quick.depth);
}

#[test]
fn the_quick_way_gives_the_same_picture() {
    let objects = "obj + plane size=8 color=#b8c8a0\n\
        obj + sph r=0.8 seg=40 rings=20 at=-1.5,0.8,0 color=#e0b090\n\
        obj + cube at=0.4,0.5,0.3 color=#90a0e0\n\
        obj + torus at=1.9,0.5,-0.4 color=#d06060\n\
        cam eye=0,3,6 target=0,0.4,0 lens=40\n";
    for flags in [0, render::NO_LINES, render::NO_LINES | render::NO_SHADOW, render::DRAFT] {
        compare("scene", objects, flags);
    }
    for more in ["cam ortho=5", "lt + point pos=1,2,2 range=6"] {
        compare(more, &format!("{objects}{more}\n"), 0);
    }
}

#[test]
fn a_model_that_is_inside_out_shows_its_outside() {
    let picture = |more: &str| {
        let mut space = wp_3d::Space::new();
        let script = format!(
            "obj + cube color=#90a0e0\ncam eye=2,2,4 target=0,0,0\nsel mode f\nsel all\n{more}"
        );
        wp_3d::apply(&mut space, &script).unwrap();
        render::render(&space, &View::new(200, 150), render::DEPTH | render::COLOR).unwrap()
    };
    let (right, turned) = (picture(""), picture("flip\n"));
    same_distances("turned", &right.depth, &turned.depth);
}
