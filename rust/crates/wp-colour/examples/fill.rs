use wp_colour::{Fill, region};
fn main() {
    let (w, h) = (3840, 2160);
    let mut p = vec![0xffffffffu32; w * h];
    for y in 0..h {
        p[y * w + 100] = 0xff000000;
    }
    for _ in 0..4 {
        let now = std::time::Instant::now();
        let mask =
            region(&p, w, w * 5 + 1920, Fill { tolerance: 24, ..Default::default() }).unwrap();
        println!("{:?} {}", now.elapsed(), mask[100]);
    }
}
