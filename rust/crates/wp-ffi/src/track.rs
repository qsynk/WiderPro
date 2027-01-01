//! Finds a small grey picture inside a larger one, for the camera that follows
//! something drawn (zero-mean normalised cross-correlation).

use std::panic::{AssertUnwindSafe, catch_unwind};

/// The best place of `what` in `area`: its top left corner (sub-pixel) and how
/// alike the two are there, -1..1. `pull` takes something off places far from
/// `expect`, so that of two look-alikes the one nearby wins.
#[allow(clippy::too_many_arguments)]
fn find(
    area: &[u8],
    (w, h): (usize, usize),
    what: &[u8],
    (tw, th): (usize, usize),
    expect: (f32, f32),
    pull: f32,
) -> Option<(f32, f32, f32)> {
    let n = (tw * th) as f64;
    let mean = what.iter().map(|&v| f64::from(v)).sum::<f64>() / n;
    let t: Vec<f32> = what.iter().map(|&v| (f64::from(v) - mean) as f32).collect();
    let t_energy: f64 = t.iter().map(|&v| f64::from(v) * f64::from(v)).sum();
    if t_energy < 1.0 {
        return None; // A flat picture looks like every flat place
    }

    // Sums and sums of squares of everything above and left of each pixel.
    let stride = w + 1;
    let mut sum = vec![0u64; stride * (h + 1)];
    let mut sq = vec![0u64; stride * (h + 1)];
    for y in 0..h {
        let (mut row, mut row_sq) = (0u64, 0u64);
        for x in 0..w {
            let v = u64::from(area[y * w + x]);
            row += v;
            row_sq += v * v;
            sum[(y + 1) * stride + x + 1] = sum[y * stride + x + 1] + row;
            sq[(y + 1) * stride + x + 1] = sq[y * stride + x + 1] + row_sq;
        }
    }
    let boxed = |table: &[u64], x: usize, y: usize| {
        (table[(y + th) * stride + x + tw] + table[y * stride + x]
            - table[y * stride + x + tw]
            - table[(y + th) * stride + x]) as f64
    };

    let (nx, ny) = (w - tw + 1, h - th + 1);
    let reach = (nx.max(ny) as f32).max(1.0);
    let mut scores = vec![-1.0f32; nx * ny];
    let (mut best, mut at) = (f32::MIN, 0);
    for y in 0..ny {
        for x in 0..nx {
            let s = boxed(&sum, x, y);
            let energy = boxed(&sq, x, y) - s * s / n;
            if energy < 1.0 {
                continue;
            }
            let mut cross = 0.0f32;
            for (row, line) in t.chunks_exact(tw).enumerate() {
                let from = (y + row) * w + x;
                cross += line
                    .iter()
                    .zip(&area[from..from + tw])
                    .map(|(&a, &b)| a * f32::from(b))
                    .sum::<f32>();
            }
            let score = (f64::from(cross) / (t_energy * energy).sqrt()) as f32;
            scores[y * nx + x] = score;
            let (dx, dy) = (x as f32 - expect.0, y as f32 - expect.1);
            let weighed = score - pull * (dx * dx + dy * dy) / (reach * reach);
            if weighed > best {
                (best, at) = (weighed, y * nx + x);
            }
        }
    }
    let (x, y) = (at % nx, at / nx);
    let score = scores[at];
    // Between pixels: the top of a parabola through the neighbours.
    let refine = |before: f32, after: f32| {
        let curve = before - 2.0 * score + after;
        if curve < -1e-6 {
            (0.5 * (before - after) / curve).clamp(-0.5, 0.5)
        } else {
            0.0
        }
    };
    let dx = if x > 0 && x + 1 < nx { refine(scores[at - 1], scores[at + 1]) } else { 0.0 };
    let dy = if y > 0 && y + 1 < ny { refine(scores[at - nx], scores[at + nx]) } else { 0.0 };
    Some((x as f32 + dx, y as f32 + dy, score))
}

/// See the header.
///
/// # Safety
/// `area` has to hold `w * h` bytes, `what` `tw * th`, both without gaps, and
/// `out` three floats.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_track_find(
    area: *const u8,
    w: i32,
    h: i32,
    what: *const u8,
    tw: i32,
    th: i32,
    expect_x: f32,
    expect_y: f32,
    pull: f32,
    out: *mut f32,
) -> i32 {
    let fits = tw >= 2 && th >= 2 && tw <= w && th <= h && w <= 4096 && h <= 4096;
    if area.is_null() || what.is_null() || out.is_null() || !fits {
        return 0;
    }
    let (w, h, tw, th) = (w as usize, h as usize, tw as usize, th as usize);
    // SAFETY: the sizes are what the caller promises.
    let (area, what) = unsafe {
        (std::slice::from_raw_parts(area, w * h), std::slice::from_raw_parts(what, tw * th))
    };
    let found = catch_unwind(AssertUnwindSafe(|| {
        find(area, (w, h), what, (tw, th), (expect_x, expect_y), pull)
    }));
    match found {
        Ok(Some((x, y, score))) => {
            // SAFETY: `out` holds three floats.
            unsafe {
                *out = x;
                *out.add(1) = y;
                *out.add(2) = score;
            }
            1
        }
        _ => 0,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn finds_a_piece_where_it_was_cut_out() {
        let (w, h) = (60usize, 40usize);
        let area: Vec<u8> = (0..w * h).map(|i| ((i * i * 7 + i * 13) % 251) as u8).collect();
        let what: Vec<u8> =
            (0..12).flat_map(|y| area[(y + 9) * w + 23..(y + 9) * w + 39].to_vec()).collect();
        let (x, y, score) = find(&area, (w, h), &what, (16, 12), (20.0, 10.0), 0.05).unwrap();
        assert!((x - 23.0).abs() < 0.6 && (y - 9.0).abs() < 0.6 && score > 0.99);
    }
}
