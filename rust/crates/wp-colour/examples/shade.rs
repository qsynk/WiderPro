//! Shades a picture given as raw RGBA: shade IN WIDTH ANGLE STEPS soft|hard OUT
fn main() {
    let a: Vec<String> = std::env::args().collect();
    if a.len() != 7 {
        eprintln!("shade IN.rgba WIDTH ANGLE STEPS soft|hard OUT.rgba");
        std::process::exit(2);
    }
    let bytes = std::fs::read(&a[1]).expect("the picture");
    let pixels: Vec<u32> =
        bytes.chunks_exact(4).map(|p| u32::from_be_bytes([p[3], p[0], p[1], p[2]])).collect();
    let (width, angle, steps) =
        (a[2].parse().expect("width"), a[3].parse().expect("angle"), a[4].parse().expect("steps"));
    let t = std::time::Instant::now();
    let (dark, light) =
        wp_colour::shade(&pixels, width, angle, steps, a[5] == "soft").expect("a shade");
    eprintln!("{:.1} ms", t.elapsed().as_secs_f64() * 1000.);
    let out: Vec<u8> = pixels
        .iter()
        .zip(dark.iter().zip(&light))
        .flat_map(|(&p, (&d, &l))| {
            let (d, l) = (1. - (d >> 24) as f32 / 255., (l >> 24) as f32 / 255.);
            let c = |s: u32| {
                let v = ((p >> s) & 255) as f32 * d;
                (255. - (255. - v) * (1. - l)) as u8
            };
            [c(16), c(8), c(0), (p >> 24) as u8]
        })
        .collect();
    std::fs::write(&a[6], out).expect("the result");
}
