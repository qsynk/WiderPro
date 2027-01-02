use std::f64::consts::PI;
use wp_rig::{mesh::*, *};
fn p(x: f64, y: f64) -> Point {
    Point { x, y }
}
fn bone(i: i32) -> Bone {
    let x = f64::from(i) * 10.;
    Bone {
        a: p(x, 0.),
        b: p(x + 10., 0.),
        parent: i - 1,
        order: 0,
        radius: 10.,
        low: -PI,
        high: PI,
        turn: 0.,
        scale: 1.,
    }
}
#[test]
fn pin_and_limits() {
    let mut b = [bone(0), bone(1)];
    let mut pin =
        Pin { goal: p(10., 10.), end: 1, links: 2, bend: 1, stretch: 0, first: 12, last: 40 };
    assert_eq!(reach(&mut b, pin, 11).unwrap()[1].b, p(20., 0.));
    let x = reach(&mut b, pin, 12).unwrap();
    assert!((x[1].b - pin.goal).norm() < 1e-9);
    assert!((x[0].b - p(10., 0.)).norm() < 1e-9);
    pin.bend = -1;
    assert!((reach(&mut b, pin, 40).unwrap()[0].b - p(0., 10.)).norm() < 1e-9);
    b[1].low = -0.3;
    reach(&mut b, pin, 30).unwrap();
    assert_eq!(b[1].turn, -0.3);
    pin.stretch = 1;
    pin.goal = p(26., 0.);
    assert!((reach(&mut b, pin, 20).unwrap()[1].b - pin.goal).norm() < 1e-6);
    let mut long = [bone(0), bone(1), bone(2)];
    pin.end = 2;
    pin.links = 3;
    pin.goal = p(14., 12.);
    assert!((reach(&mut long, pin, 18).unwrap()[2].b - pin.goal).norm() < 0.01);
    long[1].parent = 1;
    assert!(pose(&long).is_none());
}
#[test]
fn elbow_area() {
    let mut b = [bone(0), bone(1)];
    b[1].turn = 2.3;
    let x = pose(&b).unwrap();
    let w = Weights { first: 1, second: 2, mix: 0.5, amount: 1. };
    let at = |dx, dy| deform(&b, &x, p(10. + dx, dy), w).unwrap() - p(10., 0.);
    let a = at(1., 0.);
    let c = at(0., 1.);
    assert!((a.x * c.y - a.y * c.x - 1.).abs() < 1e-10);
}
#[test]
fn no_shortcut_across_air() {
    let g = Grid { origin: p(0., 0.), dx: 1., dy: 1., width: 11, height: 6 };
    let mut mask = [1; 66];
    mask[22..33].fill(0);
    let w = bind(&[bone(0)], g, &mask).unwrap();
    assert_eq!(w[12].first, 1);
    assert_eq!(w[34].first, 0);
}
#[test]
fn seam_and_crop() {
    let g = Grid { origin: p(0., 0.), dx: 4., dy: 4., width: 3, height: 3 };
    let mut nodes: Vec<_> = (0..9).map(|i| g.point(i)).collect();
    let a = Raster { width: 8, height: 8, x: 0, y: 0 };
    let src: Vec<_> = (0..64).map(|i| [i, 65535_u16, 1234, 65535]).collect();
    let mut dst = vec![[0; 4]; 64];
    warp(&src, a, &mut dst, a, g, &nodes).unwrap();
    assert_eq!(dst, src);
    nodes[4] = p(6.2, 3.5);
    warp(&src, a, &mut dst, a, g, &nodes).unwrap();
    // The outer pixel may sample transparent space beyond the source.
    assert!(dst.iter().all(|c| c[3] > 32767));
    for row in dst.chunks(8).skip(1).take(6) {
        assert!(row[1..7].iter().all(|c| c[3] == 65535));
    }
    let mut tile = [[0; 4]; 4];
    warp(&src, a, &mut tile, Raster { width: 2, height: 2, x: 3, y: 4 }, g, &nodes).unwrap();
    assert_eq!(tile, [dst[35], dst[36], dst[43], dst[44]]);
}

#[test]
fn stationary_runs_and_soft_edges() {
    let g = Grid { origin: p(0., 0.), dx: 1., dy: 1., width: 17, height: 5 };
    let mut nodes: Vec<_> = (0..85).map(|i| g.point(i)).collect();
    let r = Raster { width: 16, height: 4, x: 0, y: 0 };
    let mut src: Vec<_> = (0..64).map(|k| [255u8, k, 0, 255]).collect();
    src[0] = [0, 255, 0, 0];
    let mut dst = vec![[0; 4]; 64];
    warp(&src, r, &mut dst, r, g, &nodes).unwrap();
    assert_eq!(src, dst);
    nodes[35].x += 0.25;
    warp(&src, r, &mut dst, r, g, &nodes).unwrap();
    assert_eq!(&dst[35..48], &src[35..48]);
    for node in &mut nodes {
        node.x += 0.5;
    }
    warp(&src, r, &mut dst, r, g, &nodes).unwrap();
    assert_eq!(dst[1], [255, 1, 0, 128]);
}
