use wp_colour::*;
#[test]
fn references_and_round_trip() {
    let red = [1., 0., 0., 0.];
    for (space, want) in [
        (2, [53.2408, 80.0925, 67.2032]),
        (4, [0.627955, 0.224863, 0.125846]),
        (5, [0., 1., 1.]),
        (3, [53.2408, 104.5518, 39.999]),
    ] {
        let got = convert(0, space, red).unwrap();
        for i in 0..3 {
            assert!((got[i] - want[i]).abs() < 0.002, "{space} {got:?}")
        }
    }
    for v in [red, [0.; 4], [1., 1., 1., 0.], [0.35, 0.245, 0.83, 0.]] {
        for s in 0..7 {
            let back = convert(s, 0, convert(0, s, v).unwrap()).unwrap();
            for i in 0..3 {
                assert!((back[i] - v[i]).abs() < 0.00001, "{s} {v:?} {back:?}")
            }
        }
    }
    assert_eq!(convert(0, 6, red), Some([0., 1., 1., 0.]));
    assert_eq!(average(&[0xff000000, 0xffffffff]), 0xffbcbcbc);
    assert_eq!(average(&[0, 0x80800000]), 0x40400000);
    let [r, g, b] = mix([0., 0., 1.], [1., 1., 0.], 0.5);
    assert!(g > r && g > b);
    assert_eq!(remove_colour(0xff808080, [1.; 3]), 0x7f000000);
}
#[test]
fn gap_and_exterior() {
    let mut a = vec![0; 100];
    for i in 2..=7 {
        for x in [2, 7] {
            a[i * 10 + x] = 0xff000000;
            a[x * 10 + i] = 0xff000000
        }
    }
    a[24] = 0;
    a[25] = 0;
    let at = |gap, outside, similar| {
        region(&a, 10, 44, Fill { gap, outside, similar, ..Default::default() }).unwrap()
    };
    assert_eq!(at(1, false, false)[0], 255);
    let m = at(2, false, false);
    assert_eq!((m[44], m[24], m[0]), (255, 2, 0));
    assert_eq!(at(2, true, false)[44], 0);
    assert_eq!(at(0, false, true)[0], 255);
    let edge = [0, 0x60000000, 0x61000000, 0xff000000];
    let opt = Fill { tolerance: 24, ..Default::default() };
    assert_eq!(region(&edge, 4, 0, opt).unwrap(), [255, 255, 0, 0]);
    let ramp = [0, 0x44000000, 0x88000000, 0xff000000, 0x77000000, 0];
    assert_eq!(
        region(&ramp, 6, 0, Fill { darkest: true, ..Default::default() }).unwrap(),
        [255, 255, 255, 255, 0, 0]
    );
}
#[test]
fn parallel() {
    let run = |n| {
        rayon::ThreadPoolBuilder::new().num_threads(n).build().unwrap().install(|| {
            let mut a: Vec<_> = (0..65536)
                .map(|i| if (i / 64) % 2 == 0 { 0xff33bb44 } else { 0xff000000 })
                .collect();
            let p = palette(&a, 4);
            let masks = shade(&a, 256, 35., 3, true).unwrap();
            let m = region(&a, 256, 0, Fill::default());
            transfer(&mut a, &[0xffbbbbbb, 0xff99cc11], 0.7, 5);
            assert_eq!(a[64], 0xff000000);
            assert_ne!(a[0], 0xff33bb44);
            assert!(masks.0.iter().any(|&p| p != 0) && masks.1.iter().any(|&p| p != 0));
            (p, a, masks, m)
        })
    };
    assert_eq!(run(1), run(4))
}

#[test]
fn curved_shade_follows_light() {
    let circle: Vec<_> = (0i32..129 * 129)
        .map(|i| {
            let x = i % 129 - 64;
            let y = i / 129 - 64;
            if x * x + y * y <= 60 * 60 { 0xff669933 } else { 0 }
        })
        .collect();
    let (dark, light) = shade(&circle, 129, 0., 2, false).unwrap();
    assert_eq!((dark[0], light[0]), (0, 0));
    for x in 10..52 {
        assert_ne!(dark[64 * 129 + x], 0);
        assert_eq!(dark[64 * 129 + x], light[64 * 129 + 128 - x] & 0xff000000);
        assert_eq!(light[64 * 129 + x], 0);
    }
    // On a circular flat the normal near the top should not alternate
    // between horizontal and vertical at every step of the contour.
    let scan = &light[24 * 129 + 64..24 * 129 + 105];
    assert!(scan.windows(2).filter(|p| p[0] != p[1]).count() <= 3);
}
