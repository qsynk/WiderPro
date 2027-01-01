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
