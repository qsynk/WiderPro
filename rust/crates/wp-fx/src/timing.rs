//! How long the slowest effects take on a 1080p picture full of art, on one
//! thread, which is their processor time. Run with
//! `cargo test --release -p wp-fx -- --ignored --nocapture timing`.

use crate::{Picture, Values, View, all, apply};

/// Forty outlined discs on a clear ground.
pub(crate) fn art(w: usize, h: usize) -> Vec<u32> {
    let mut px = vec![0u32; w * h];
    for i in 0..40usize {
        let (cx, cy) = ((90 + (i * 373) % 1740) * w / 1920, (90 + (i * 211) % 900) * h / 1080);
        let (rx, ry) = (((80 + i) * w / 1920).max(2), ((60 + i % 30) * h / 1080).max(2));
        let colour = 0xff00_0000 | ((6 * i) << 16 | (255 - 5 * i) << 8 | (100 + 3 * i)) as u32;
        for y in cy.saturating_sub(ry)..(cy + ry).min(h) {
            for x in cx.saturating_sub(rx)..(cx + rx).min(w) {
                let dx = (x as f32 - cx as f32) / rx as f32;
                let dy = (y as f32 - cy as f32) / ry as f32;
                let d = dx * dx + dy * dy;
                if d < 1.0 {
                    px[y * w + x] = if d > 0.9 { 0xff00_0000 } else { colour };
                }
            }
        }
    }
    px
}

#[test]
#[ignore = "a measurement, not a check"]
fn timing() {
    let (w, h) = (1920, 1080);
    let src = art(w, h);
    let view = View::centred(w, h);
    let pool = rayon::ThreadPoolBuilder::new().num_threads(1).build().unwrap();
    for id in ["painting", "pencil", "roughEdges"] {
        let fx = all().iter().find(|f| f.id == id).unwrap();
        let values: Vec<f64> = Vec::new();
        let mut best = f64::MAX;
        for _ in 0..5 {
            let mut px = src.clone();
            let t = std::time::Instant::now();
            pool.install(|| {
                let mut picture = Picture { px: &mut px, w, h };
                apply(fx, &mut picture, &Values::new(fx, &values), &view);
            });
            best = best.min(t.elapsed().as_secs_f64() * 1e3);
        }
        println!("{id}: {best:.0} ms on one thread");
    }
    for (name, spin, extent) in [("spinBlur", true, 0.349), ("radialBlur", false, 0.2)] {
        let mut best = f64::MAX;
        for _ in 0..5 {
            let mut px = src.clone();
            let t = std::time::Instant::now();
            pool.install(|| {
                crate::centre_blur(&mut px, w, h, 960.0, 540.0, spin, extent, 20);
            });
            best = best.min(t.elapsed().as_secs_f64() * 1e3);
        }
        println!("{name}: {best:.0} ms on one thread");
    }
}
