//! Looks at an effect and measures it.
//!
//! ```text
//! cargo run --release --example show -- OUT.png ID [key=value ...] [; ID ...]
//! cargo run --release --example show -- time [ID ...]
//! ```
//!
//! The picture shows each effect in one row: on a complete picture, and on a
//! character layer (checkerboard = clear). Without an effect it shows the
//! sources. Colours are written as `ffRRGGBB`. `frame=12` and `zoom=2` set the
//! frame and the view.

use std::time::Instant;
use wp_fx::{Fx, ParamKind, Picture, Values, View, all, apply};

const W: usize = 480;
const H: usize = 270;

fn over(base: &mut [f32; 4], colour: u32, cover: f32) {
    let c = [colour >> 16, colour >> 8, colour].map(|v| (v & 255) as f32);
    let k = cover.clamp(0.0, 1.0);
    for i in 0..3 {
        base[i] = base[i] * (1.0 - k) + c[i] * k;
    }
    base[3] = base[3] * (1.0 - k) + 255.0 * k;
}

/// A small anime-like cel, drawn from distances so it is sharp at any size.
fn draw(w: usize, h: usize, scene: bool) -> Vec<u32> {
    let s = h as f32 / H as f32;
    let line = |d: f32, wide: f32| (wide - d.abs()) * s + 0.5;
    let fill = |d: f32| -d * s + 0.5;
    (0..w * h)
        .map(|i| {
            let x = ((i % w) as f32 + 0.5) / s - W as f32 / 2.0;
            let y = ((i / w) as f32 + 0.5) / s - H as f32 / 2.0;
            let circle = |cx: f32, cy: f32, r: f32| (x - cx).hypot(y - cy) - r;
            let oval = |cx: f32, cy: f32, a: f32, b: f32| {
                (((x - cx) / a).hypot((y - cy) / b) - 1.0) * a.min(b)
            };
            let mut c = [0.0f32; 4];
            if scene {
                let t = (y + 135.0) / 270.0;
                c = [60.0 + 170.0 * t, 110.0 + 100.0 * t, 200.0 + 30.0 * t, 255.0];
                over(&mut c, 0xfff6d8, fill(circle(-170.0, -80.0, 26.0)));
                let hill = 70.0 + 14.0 * (x * 0.03).sin() - y;
                over(&mut c, 0x3f7a4a, fill(hill));
                over(&mut c, 0x1d3b28, line(hill, 1.0));
                for k in 0..6 {
                    let (bx, tall) = (110.0 + 22.0 * k as f32, 60.0 + 17.0 * ((k * 5) % 4) as f32);
                    let d =
                        (x - bx).abs().max((y - 80.0 + tall / 2.0).abs() - tall / 2.0 + 9.0) - 9.0;
                    over(&mut c, 0x59607c, fill(d));
                    over(&mut c, 0x20222e, line(d, 0.8));
                    let lit = (x.rem_euclid(6.0) - 3.0).abs().max((y.rem_euclid(9.0) - 4.0).abs());
                    over(&mut c, 0xffe9a0, fill(lit - 1.6).min(fill(d + 3.0)));
                }
            }
            let hair = oval(0.0, -22.0, 66.0, 70.0).min(oval(-52.0, 20.0, 20.0, 62.0));
            let hair = hair.min(oval(52.0, 20.0, 20.0, 62.0));
            over(&mut c, 0x3a55a8, fill(hair));
            over(&mut c, 0x9db8ff, fill(oval(-18.0, -60.0, 26.0, 7.0)));
            over(&mut c, 0x101018, line(hair, 1.1));
            let face = oval(0.0, 4.0, 46.0, 52.0);
            over(&mut c, 0xffe2cf, fill(face));
            over(&mut c, 0xe8b7a8, fill(face.max(-oval(-8.0, -4.0, 46.0, 52.0))));
            over(&mut c, 0x101018, line(face, 1.0));
            let fringe =
                oval(0.0, -44.0, 50.0, 26.0).max(y + 24.0 + 9.0 * ((x * 0.22).sin()).abs());
            over(&mut c, 0x3a55a8, fill(fringe));
            over(&mut c, 0x101018, line(fringe, 1.0));
            for side in [-1.0f32, 1.0] {
                let ex = side * 19.0;
                over(&mut c, 0xffffff, fill(oval(ex, 4.0, 11.0, 13.0)));
                over(&mut c, 0x8a2f4d, fill(oval(ex, 6.0, 7.5, 10.5)));
                over(&mut c, 0x1a0a14, fill(oval(ex, 6.0, 3.6, 5.6)));
                over(&mut c, 0xffffff, fill(circle(ex - 3.0, 1.0, 2.6)));
                over(&mut c, 0x101018, line(oval(ex, 4.0, 11.0, 13.0), 1.0));
                over(&mut c, 0xf49a9a, 0.6 * fill(oval(side * 31.0, 22.0, 7.0, 4.0)));
            }
            over(&mut c, 0x101018, line(oval(0.0, 30.0, 10.0, 5.0), 0.8).min(fill(30.0 - y)));
            wp_fx::picture::pack(c)
        })
        .collect()
}

fn values(fx: &Fx, set: &[(String, String)]) -> Vec<f64> {
    fx.params
        .iter()
        .map(|p| {
            let given = set.iter().find(|(k, _)| k == p.key).map(|(_, v)| v.as_str());
            match p.kind {
                ParamKind::Number { default, .. } => given.map_or(default, |v| v.parse().unwrap()),
                ParamKind::Color(d) => {
                    f64::from(given.map_or(d, |v| u32::from_str_radix(v, 16).unwrap()))
                }
                ParamKind::Flag(d) => f64::from(u8::from(given.map_or(d, |v| v == "1"))),
                ParamKind::Choice(_, d) => given.map_or(f64::from(d), |v| v.parse().unwrap()),
                _ => 0.0,
            }
        })
        .collect()
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.first().is_some_and(|a| a == "time") {
        return time(&args[1..]);
    }
    let out = args.first().expect("the name of the picture to write");
    let mut rows: Vec<Vec<u32>> = Vec::new();
    let jobs: Vec<&[String]> = args[1..].split(|a| a == ";").collect();
    for job in jobs {
        let set: Vec<(String, String)> = job
            .iter()
            .skip(1)
            .map(|a| a.split_once('=').expect("key=value"))
            .map(|(k, v)| (k.into(), v.into()))
            .collect();
        let other = |key: &str, d: f64| {
            set.iter().find(|(k, _)| k == key).map_or(d, |(_, v)| v.parse().unwrap())
        };
        let zoom = other("zoom", 1.0);
        let mut sheet = vec![0u32; 2 * W * H];
        for (side, scene) in [true, false].into_iter().enumerate() {
            let mut px = draw(W, H, scene);
            if let Some(id) = job.first() {
                let fx = all().iter().find(|f| f.id == id).unwrap_or_else(|| panic!("no {id}"));
                for (k, _) in &set {
                    let known = fx.params.iter().any(|p| p.key == k);
                    assert!(known || k == "frame" || k == "zoom", "{id} has no {k}");
                }
                let view = View {
                    ppu: zoom,
                    to_pixel: [zoom, 0.0, 0.0, zoom, W as f64 / 2.0, H as f64 / 2.0],
                    frame: other("frame", 0.0),
                    keep_alpha: !scene,
                    ..View::centred(W, H)
                };
                let v = values(fx, &set);
                apply(fx, &mut Picture { px: &mut px, w: W, h: H }, &Values::new(fx, &v), &view);
            }
            for (i, c) in px.into_iter().enumerate() {
                let (x, y) = (i % W, i / W);
                let paper = if (x / 8 + y / 8) % 2 == 0 { 205.0 } else { 235.0 };
                let [r, g, b, a] = wp_fx::picture::unpack(c);
                let [r, g, b] = [r, g, b].map(|v| (v + paper * (1.0 - a / 255.0)) as u32);
                sheet[y * 2 * W + side * W + x] = r << 16 | g << 8 | b;
            }
        }
        rows.push(sheet);
    }
    let file = std::io::BufWriter::new(std::fs::File::create(out).unwrap());
    let mut e = png::Encoder::new(file, 2 * W as u32, (rows.len() * H) as u32);
    e.set_color(png::ColorType::Rgb);
    let bytes: Vec<u8> =
        rows.concat().iter().flat_map(|c| [(c >> 16) as u8, (c >> 8) as u8, *c as u8]).collect();
    e.write_header().unwrap().write_image_data(&bytes).unwrap();
}

/// Milliseconds on a complete full-HD picture: with the default values and with
/// every number at its upper end.
fn time(ids: &[String]) {
    let (w, h) = (1920, 1080);
    let src = draw(w, h, true);
    println!("{:<20} {:>9} {:>9}", "effect", "default", "largest");
    for fx in all().iter().filter(|f| f.apply.is_some()) {
        if !ids.is_empty() && !ids.iter().any(|i| i == fx.id) {
            continue;
        }
        let ends: Vec<f64> = fx
            .params
            .iter()
            .zip(values(fx, &[]))
            .map(|(p, d)| if let ParamKind::Number { max, .. } = p.kind { max } else { d })
            .collect();
        let ms = |v: &[f64]| {
            let mut best = f64::MAX;
            for _ in 0..3 {
                let mut px = src.clone();
                let t = Instant::now();
                let view = View { ppu: 1.0, frame: 9.0, ..View::centred(w, h) };
                apply(fx, &mut Picture { px: &mut px, w, h }, &Values::new(fx, v), &view);
                best = best.min(t.elapsed().as_secs_f64() * 1e3);
            }
            best
        };
        println!("{:<20} {:>9.1} {:>9.1}", fx.id, ms(&values(fx, &[])), ms(&ends));
    }
}
