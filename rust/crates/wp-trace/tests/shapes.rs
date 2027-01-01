use wp_trace::{Art, Options, trace};
const INK: [u8; 4] = [0, 0, 0, 255];
const RED: [u8; 4] = [255, 0, 0, 255];
const AIR: [u8; 4] = [0; 4];
fn image(w: usize, h: usize, f: impl Fn(i32, i32) -> [u8; 4]) -> Vec<u8> {
    (0..w * h).flat_map(|i| f((i % w) as i32, (i / w) as i32)).collect()
}
fn lines(f: impl Fn(i32, i32) -> bool) -> Art {
    trace(&image(101, 101, |x, y| if f(x, y) { INK } else { AIR }), 101, 101, Options::default())
        .unwrap()
}
#[test]
fn circle() {
    let art = lines(|x, y| (27 * 27..=33 * 33).contains(&((x - 50).pow(2) + (y - 50).pow(2))));
    assert_eq!(art.strokes.len(), 1);
    let s = &art.strokes[0];
    assert!(s.closed);
    assert!((8..45).contains(&s.points.len()), "{s:?}");
    let mut error = 0.;
    let mut width = 0.;
    for k in 0..360 {
        let (x, y) = (k as f32).to_radians().sin_cos();
        let mut best = f32::MAX;
        for (a, b) in s.points.iter().zip(s.points.iter().cycle().skip(1)) {
            let u = 50.5 + 30. * x - a.x;
            let v = 50.5 + 30. * y - a.y;
            let dx = b.x - a.x;
            let dy = b.y - a.y;
            let t = ((u * dx + v * dy) / (dx * dx + dy * dy)).clamp(0., 1.);
            best = best.min((u - dx * t).hypot(v - dy * t))
        }
        error += best;
    }
    for a in &s.points {
        width += a.width
    }
    assert!(error / 360. < 1., "{error}");
    assert!((width / s.points.len() as f32 - 6.).abs() < 1., "{s:?}");
}
#[test]
fn crossing() {
    let art = lines(|x, y| (x - 50).abs() <= 2 || (y - 50).abs() <= 2);
    assert_eq!(art.strokes.len(), 2, "{art:?}");
    for s in art.strokes {
        let a = s.points[0];
        let b = s.points.last().unwrap();
        assert!((a.x - b.x).abs().max((a.y - b.y).abs()) > 92.);
        assert_eq!(a.width, 5.);
    }
}
#[test]
fn taper() {
    let art = lines(|x, y| (y - 50).abs() <= x / 12);
    let p = &art.strokes[0].points;
    assert!((p[0].width - p.last().unwrap().width).abs() > 10.);
    assert!(p.len() < 20);
}
#[test]
fn extremes() {
    for (w, h) in [(1, 1), (2, 2), (20000, 10), (64, 64)] {
        let opt = Options { what: 3, specks: 1, ..Options::default() };
        assert_eq!(trace(&vec![0; 4 * w * h], w, h, opt), Some(Art::default()));
        let art = trace(&INK.repeat(w * h), w, h, opt).unwrap();
        assert_eq!(art.fills[0].rings[0].len(), 13);
        assert!(!art.strokes.is_empty(), "{w}");
    }
    assert!(trace(&[], 1, 1, Options::default()).is_none());
    assert!(lines(|x, y| x % 7 == 0 && y % 13 == 0).strokes.is_empty());
}
#[test]
fn areas_and_threads() {
    let data = image(30, 20, |x, y| {
        if x >= 15 {
            RED
        } else if (4..9).contains(&x) && (5..10).contains(&y) {
            AIR
        } else {
            INK
        }
    });
    let run = |n| {
        rayon::ThreadPoolBuilder::new().num_threads(n).build().unwrap().install(|| {
            trace(&data, 30, 20, Options { what: 3, separate: 1, ..Options::default() }).unwrap()
        })
    };
    let a = run(1);
    assert_eq!(format!("{a:?}").as_bytes(), format!("{:?}", run(4)).as_bytes());
    assert_eq!(a.fills.len(), 2);
    assert_eq!(a.fills[0].rings.len(), 2);
    for f in &a.fills {
        let ring = &f.rings[0];
        assert_eq!(ring.first(), ring.last());
        assert_eq!(ring.iter().skip(3).step_by(3).filter(|p| p.x == 15.).count(), 2);
    }
    assert_eq!(a.strokes.len(), 2, "{a:?}");
}
#[test]
fn gaps() {
    let data = image(40, 5, |x, y| if y == 2 && !(18..21).contains(&x) { INK } else { AIR });
    for (gap, n) in [(2, 2), (3, 1)] {
        assert_eq!(
            trace(&data, 40, 5, Options { gap, ..Options::default() }).unwrap().strokes.len(),
            n
        )
    }
}

#[test]
fn uneven_paper_and_light_ink() {
    let paper = image(128, 32, |x, y| {
        let v = (175 + x / 2 - if (14..19).contains(&y) { 50 } else { 0 }) as u8;
        [v, v, v, 255]
    });
    let a = trace(&paper, 128, 32, Options::default()).unwrap();
    assert_eq!(a.strokes.len(), 1);
    assert!(a.strokes[0].points.iter().all(|p| (p.y - 16.5).abs() < 1.));
    let white = image(50, 20, |_, y| if y == 10 { [255; 4] } else { AIR });
    assert_eq!(trace(&white, 50, 20, Options::default()).unwrap().strokes.len(), 1);
}

#[test]
fn every_small_mask_has_closed_boundaries() {
    let opt = Options { what: 3, specks: 1, ..Options::default() };
    rayon::ThreadPoolBuilder::new().num_threads(1).build().unwrap().install(|| {
        for bits in 1..512 {
            let data = image(3, 3, |x, y| if bits & (1 << (3 * y + x)) != 0 { INK } else { AIR });
            let art = trace(&data, 3, 3, opt).unwrap();
            for ring in &art.fills[0].rings {
                assert_eq!(ring.first(), ring.last());
                assert_eq!(ring.len() % 3, 1);
            }
        }
    });
}

/// A round brush drawn along `way`, with soft edges.
fn brush(w: usize, h: usize, way: &[(f32, f32)], radius: f32) -> Vec<u8> {
    let mut alpha = vec![0f32; w * h];
    for pair in way.windows(2) {
        let (a, b) = (pair[0], pair[1]);
        let (dx, dy) = (b.0 - a.0, b.1 - a.1);
        let long = (dx * dx + dy * dy).max(1e-6);
        for y in 0..h {
            for x in 0..w {
                let (px, py) = (x as f32 + 0.5 - a.0, y as f32 + 0.5 - a.1);
                let t = ((px * dx + py * dy) / long).clamp(0., 1.);
                let away = (px - t * dx).hypot(py - t * dy);
                let k = &mut alpha[y * w + x];
                *k = k.max((radius + 0.5 - away).clamp(0., 1.));
            }
        }
    }
    alpha.iter().flat_map(|a| [0, 0, 0, (a * 255.) as u8]).collect()
}

fn lay(a: &mut [u8], b: &[u8]) {
    for (x, y) in a.iter_mut().zip(b) {
        *x = (*x).max(*y);
    }
}

#[test]
fn one_line_stays_one_line_in_every_direction() {
    for step in 0..36 {
        let turn = step as f32 * 5f32.to_radians();
        let (x, y) = (70. * turn.cos(), 70. * turn.sin());
        let (left, top) = [(0., 0.), (0.5, 0.), (0.3, 0.7), (0.5, 0.5)][step % 4];
        let (x, y) = (x + left, y + top);
        for radius in [1.2, 2.5, 4.3, 7.] {
            let pixels = brush(200, 200, &[(100. - x, 100. - y), (100. + x, 100. + y)], radius);
            let art = trace(&pixels, 200, 200, Options::default()).unwrap();
            assert_eq!(art.strokes.len(), 1, "{} degrees, radius {radius}", step * 5);
            let p = &art.strokes[0].points;
            for a in p {
                let wrong = (a.width - radius * 2.).abs();
                assert!(wrong < 1. + radius * 0.15, "{} wide, radius {radius}", a.width);
            }
            let long = (p[0].x - p[p.len() - 1].x).hypot(p[0].y - p[p.len() - 1].y);
            assert!((long - 140.).abs() < radius * 2. + 3., "{long} at {} degrees", step * 5);
        }
    }
}

#[test]
fn a_cross_in_a_ring_keeps_its_arms() {
    for shift in [0., 0.5] {
        cross_in_a_ring(shift);
    }
}

fn cross_in_a_ring(o: f32) {
    let ring: Vec<_> = (0..=90)
        .map(|i| (i as f32 * 4f32.to_radians()).sin_cos())
        .map(|(s, c)| (150. + 80. * c, 150. + 80. * s))
        .collect();
    let mut pixels = brush(300, 300, &ring, 4.);
    lay(&mut pixels, &brush(300, 300, &[(30. + o, 30.), (270. + o, 270.)], 4.));
    lay(&mut pixels, &brush(300, 300, &[(270. + o, 30.), (30. + o, 270.)], 4.));
    let art = trace(&pixels, 300, 300, Options::default()).unwrap();
    // Two arms and the ring, however the ring is cut at the crossings.
    assert!(art.strokes.len() <= 8, "{} pieces", art.strokes.len());
    for end in [(30., 30.), (270., 270.), (270., 30.), (30., 270.)] {
        let near = art
            .strokes
            .iter()
            .flat_map(|s| &s.points)
            .any(|p| (p.x - end.0).hypot(p.y - end.1) < 7.);
        assert!(near, "nothing at {end:?}");
    }
    let straight = art
        .strokes
        .iter()
        .filter(|s| {
            let (a, b) = (s.points[0], s.points[s.points.len() - 1]);
            (a.x - b.x).hypot(a.y - b.y) > 320.
        })
        .count();
    assert_eq!(straight, 2, "both diagonals go through the crossings in one piece");
}

#[test]
fn no_piece_is_much_longer_than_the_next() {
    let way = [(20., 60.), (150., 40.), (160., 41.), (580., 90.)];
    let art = trace(&brush(600, 120, &way, 4.), 600, 120, Options::default()).unwrap();
    assert_eq!(art.strokes.len(), 1);
    let long: Vec<f32> = art.strokes[0]
        .points
        .windows(2)
        .map(|p| (p[0].x - p[1].x).hypot(p[0].y - p[1].y))
        .collect();
    for pair in long.windows(2) {
        let (a, b) = (pair[0].max(2.), pair[1].max(2.));
        assert!(a < b * 5. && b < a * 5., "{long:?}");
    }
    assert!(long.len() < 24, "{long:?}");
}
