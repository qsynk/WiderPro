//! Renders a script to a PNG: `cargo run --release --example shot -- out.png
//! script.txt [width height]`. With `time` instead of a file name, measures.

use std::time::Instant;
use wp_3d::render::{self, View};

fn save(path: &str, px: &[u32], w: usize, h: usize) -> Result<(), Box<dyn std::error::Error>> {
    // Over white, so that the picture can be looked at anywhere.
    let bytes: Vec<u8> = px
        .iter()
        .flat_map(|&p| {
            let a = p >> 24;
            [16, 8, 0].map(|s| (((p >> s) & 255) + 255 - a).min(255) as u8)
        })
        .collect();
    let mut enc = png::Encoder::new(std::fs::File::create(path)?, w as u32, h as u32);
    enc.set_color(png::ColorType::Rgb);
    enc.write_header()?.write_image_data(&bytes)?;
    Ok(())
}

/// Milliseconds all threads have worked, which other programs do not disturb as
/// they do a clock.
fn processor() -> f64 {
    let of = |path: std::path::PathBuf| -> Option<f64> {
        let text = std::fs::read_to_string(path.join("schedstat")).ok()?;
        text.split_whitespace().next()?.parse().ok()
    };
    std::fs::read_dir("/proc/self/task")
        .map_or(0.0, |tasks| tasks.flatten().filter_map(|t| of(t.path())).sum::<f64>() / 1e6)
}

fn time() -> Result<(), Box<dyn std::error::Error>> {
    for triangles in [20_000u32, 200_000, 1_000_000] {
        // A field of spheres of about that many triangles together.
        let each = triangles / 20;
        let rings = ((f64::from(each) / 4.0).sqrt()) as u32;
        let mut script = String::from("obj + plane size=12 color=#b8c8a0\n");
        for i in 0..20 {
            script += &format!(
                "obj + sph r=0.55 seg={} rings={rings} at={},0.6,{} color=#e0b090\n",
                rings * 2,
                f64::from(i % 5) * 1.3 - 2.6,
                f64::from(i / 5) * 1.3 - 2.0,
            );
        }
        script += "cam eye=0,4,7 target=0,0,0 lens=40\n";
        let mut space = wp_3d::Space::new();
        let t = Instant::now();
        wp_3d::apply(&mut space, &script)?;
        let built = t.elapsed();
        let view = View::new(1920, 1080);
        let t = Instant::now();
        let first = render::render(&space, &view, render::COLOR)?;
        let cold = t.elapsed();
        let count: usize = render::collect(&space)?.iter().map(|i| i.geo.tris.len()).sum();
        let median = |view: &View| -> Result<f64, String> {
            let mut times = Vec::new();
            for _ in 0..9 {
                let t = processor();
                render::render(&space, view, render::COLOR)?;
                times.push(processor() - t);
            }
            times.sort_by(f64::total_cmp);
            Ok(times[4])
        };
        let mut plain = view.clone();
        plain.flags = render::NO_LINES | render::NO_SHADOW;
        let mut draft = View::new(960, 540);
        draft.flags = render::DRAFT;
        let saved = wp_3d::save::save(&space);
        println!(
            "{count} triangles: build {:.0} ms, first picture {:.0} ms, again {:.1} ms \
             (without lines and shadow {:.1} ms, half size draft {:.1} ms), {} lines, saved {} KB, \
             memory {} MB",
            built.as_secs_f64() * 1000.0,
            cold.as_secs_f64() * 1000.0,
            median(&view)?,
            median(&plain)?,
            median(&draft)?,
            first.paths.len(),
            saved.len() / 1024,
            resident_mb(),
        );
    }
    Ok(())
}

fn resident_mb() -> u64 {
    std::fs::read_to_string("/proc/self/status")
        .ok()
        .and_then(|s| {
            s.lines()
                .find(|l| l.starts_with("VmRSS"))?
                .split_whitespace()
                .nth(1)?
                .parse::<u64>()
                .ok()
        })
        .map_or(0, |kb| kb / 1024)
}

/// The median time of a picture of a script, with and without extras.
fn bench(script: &str) -> Result<(), Box<dyn std::error::Error>> {
    let mut space = wp_3d::Space::new();
    wp_3d::apply(&mut space, &std::fs::read_to_string(script)?)?;
    for (name, flags) in [("all", 0), ("plain", render::NO_LINES | render::NO_SHADOW)] {
        let mut view = View::new(1920, 1080);
        view.flags = flags;
        let mut times = Vec::new();
        for _ in 0..7 {
            let t = Instant::now();
            render::render(&space, &view, render::COLOR)?;
            times.push(t.elapsed().as_secs_f64() * 1000.0);
        }
        times.sort_by(f64::total_cmp);
        println!("{name}: {:.1} ms (best {:.1})", times[3], times[0]);
    }
    Ok(())
}

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.first().is_some_and(|a| a == "time") {
        return time();
    }
    if let [word, script] = args.as_slice()
        && word == "bench"
    {
        return bench(script);
    }
    let [out, script, rest @ ..] = args.as_slice() else {
        return Err("shot out.png script.txt [width height]".into());
    };
    let (w, h) = match rest {
        [w, h] => (w.parse()?, h.parse()?),
        _ => (960, 540),
    };
    let mut space = wp_3d::Space::new();
    // Beside operations, `import <file>` and `export <file>` lines work here.
    for line in std::fs::read_to_string(script)?.lines() {
        if let Some(file) = line.strip_prefix("import ") {
            let report = wp_3d::io::import(&mut space, file.as_ref(), "", &mut |_| true)?;
            println!("{report:?}");
        } else if let Some(file) = line.strip_prefix("export ") {
            wp_3d::io::export(&space, file.as_ref(), "")?;
        } else {
            wp_3d::apply(&mut space, line)?;
        }
    }
    let frame = render::render(&space, &View::new(w, h), render::COLOR)?;
    save(out, &frame.color, w, h)
}
