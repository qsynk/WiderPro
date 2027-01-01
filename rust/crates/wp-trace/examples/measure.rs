use std::time::Instant;
fn main() {
    let (w, h) = if std::env::args().len() > 1 { (4961, 7016) } else { (1920, 1080) };
    let mut data = vec![255; 4 * w * h];
    for y in 0..h {
        for x in 0..w {
            if (y + ((x % 200) as i32 - 100).unsigned_abs() as usize / 4) % 64 < 5 {
                let i = (y * w + x) * 4;
                data[i..i + 3].fill(0)
            }
        }
    }
    let start = Instant::now();
    let a = wp_trace::trace(&data, w, h, Default::default()).unwrap();
    println!("{w}x{h}: {} lines in {:?}", a.strokes.len(), start.elapsed());
}
