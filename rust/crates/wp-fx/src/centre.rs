//! Zoom and spin blur: each pixel is the mean of places along a ray through a
//! centre, or an arc around it.
//!
//! Twenty places for each pixel of a large picture is a lot of reading. Two or
//! three passes of a few places each give the same mean: a pass that averages
//! four places far apart, followed by one that averages five close together,
//! covers all twenty evenly. The places are read with whole numbers, eight
//! pixels at once where the processor can, with the same result everywhere.

use rayon::prelude::*;

/// One place to read, as a turn and a stretch about the centre,
/// `(x, y) -> (x * c - y * s, x * s + y * c)`, and what it counts in 256ths.
#[derive(Clone, Copy)]
struct Move {
    c: f32,
    s: f32,
    weight: u32,
}

/// Whole weights in proportion to `share` that add up to 256.
fn weights(share: &[f32]) -> Vec<u32> {
    let total: f32 = share.iter().sum();
    let mut seen = 0.0;
    let mut done = 0;
    share
        .iter()
        .map(|v| {
            seen += v;
            let upto = (seen / total * 256.0).round() as u32;
            let own = upto - done;
            done = upto;
            own
        })
        .collect()
}

/// How many places each pass reads, so that together they make at least `n`.
fn passes(n: u32) -> Vec<u32> {
    let n = n.max(2);
    if n <= 5 {
        return vec![n];
    }
    if n <= 25 {
        let a = (n as f32).sqrt().ceil() as u32;
        return vec![a, n.div_ceil(a).max(2)];
    }
    let a = (n as f32).cbrt().ceil() as u32;
    let rest = n.div_ceil(a);
    let b = (rest as f32).sqrt().ceil() as u32;
    vec![a, b, rest.div_ceil(b).max(2)]
}

/// Blurs `px` (premultiplied, `w` by `h`) around `(cx, cy)` in pixels. With
/// `spin`, `extent` is the angle of the arc in radians; otherwise the share of
/// the distance to the centre that the ray covers. `samples` places at least.
#[allow(clippy::too_many_arguments)]
pub fn centre_blur(
    px: &mut [u32],
    w: usize,
    h: usize,
    cx: f32,
    cy: f32,
    spin: bool,
    extent: f32,
    samples: u32,
) {
    if w == 0 || h == 0 || px.len() != w * h || !(extent > 0.0 && cx.abs() < 1e7 && cy.abs() < 1e7)
    {
        return;
    }
    let plan = passes(samples.min(64));
    let total: u32 = plan.iter().product();
    // The step from one place to the next: an angle, or the logarithm of a
    // stretch, which is what passes after each other add up.
    let (step, middle) = if spin {
        (extent / (total - 1) as f32, 0.0)
    } else {
        let e = extent.min(1.0);
        let (near, far) = ((1.0 - 0.5 * e).ln(), (1.0 + 0.5 * e).ln());
        ((far - near) / (total - 1) as f32, 0.5 * (near + far))
    };
    // The widest pass first, which reads the art itself. What the finer passes
    // after it read lies close by, so a small margin holds all they need.
    let far = [0.0, w as f32]
        .iter()
        .flat_map(|&x| [0.0, h as f32].map(|y| (x - cx).hypot(y - cy)))
        .fold(0.0f32, f32::max);
    let fine = (total / plan.last().copied().unwrap_or(1).max(1)) as f32 * step.abs();
    let pad = (far * fine * 0.5).min(128.0).ceil() as usize + 3;
    let (pw, ph) = (w + 2 * pad, h + 2 * pad);
    let mut work = vec![0u32; pw * ph];
    for (y, row) in px.chunks_exact(w).enumerate() {
        work[(y + pad) * pw + pad..][..w].copy_from_slice(row);
    }
    let mut next = vec![0u32; pw * ph];
    let centre = (cx + pad as f32, cy + pad as f32);
    let mut stride: u32 = total;
    for (k, &m) in plan.iter().rev().enumerate() {
        stride /= m;
        let first = k == 0;
        let offsets: Vec<f32> =
            (0..m).map(|i| (i as f32 - 0.5 * (m - 1) as f32) * stride as f32 * step).collect();
        // A ray is meant to count evenly along its length, and stretches evenly
        // spaced as logarithms lie closer near the centre: each counts by how
        // much it stretches. Over all passes that multiplies out exactly.
        let counts: Vec<f32> = offsets.iter().map(|o| if spin { 1.0 } else { o.exp() }).collect();
        let moves: Vec<Move> = offsets
            .iter()
            .zip(weights(&counts))
            .map(|(&o, weight)| {
                if spin {
                    let (s, c) = o.sin_cos();
                    Move { c, s, weight }
                } else {
                    let o = if first { o + middle } else { o };
                    Move { c: o.exp(), s: 0.0, weight }
                }
            })
            .collect();
        pass(&work, &mut next, pw, ph, centre, &moves, true);
        std::mem::swap(&mut work, &mut next);
    }
    for (y, row) in px.chunks_exact_mut(w).enumerate() {
        row.copy_from_slice(&work[(y + pad) * pw + pad..][..w]);
    }
}

/// One pass over all but the outer two pixels, which stay clear: a place
/// beyond the picture is moved onto them.
fn pass(
    src: &[u32],
    dst: &mut [u32],
    w: usize,
    h: usize,
    centre: (f32, f32),
    moves: &[Move],
    wide: bool,
) {
    assert!(w >= 5 && h >= 5 && src.len() == w * h && dst.len() == w * h);
    #[cfg(target_arch = "x86_64")]
    let wide = wide && is_x86_feature_detected!("avx2");
    dst.par_chunks_exact_mut(w).enumerate().for_each(|(y, row)| {
        if y < 2 || y >= h - 2 {
            row.fill(0);
            return;
        }
        row[..2].fill(0);
        row[w - 2..].fill(0);
        let mut x = 2;
        #[cfg(target_arch = "x86_64")]
        if wide {
            // SAFETY: the processor has AVX2; the sizes are checked above.
            x = unsafe { row_avx2(src, row, w, h, y, centre, moves) };
        }
        let _ = wide;
        for (x, out) in row.iter_mut().enumerate().take(w - 2).skip(x) {
            *out = pixel(src, w, h, x, y, centre, moves);
        }
    });
}

#[inline]
fn pixel(
    src: &[u32],
    w: usize,
    h: usize,
    x: usize,
    y: usize,
    (cx, cy): (f32, f32),
    moves: &[Move],
) -> u32 {
    let (vx, vy) = (x as f32 + 0.5 - cx, y as f32 + 0.5 - cy);
    let mut sum = [0u32; 4];
    for &Move { c, s, weight } in moves {
        let sx = ((cx - 0.5) + vx * c - vy * s).clamp(0.0, (w - 2) as f32);
        let sy = ((cy - 0.5) + vx * s + vy * c).clamp(0.0, (h - 2) as f32);
        let (ix, iy) = (sx as usize, sy as usize);
        let (wx, wy) = (((sx - ix as f32) * 256.0) as u32, ((sy - iy as f32) * 256.0) as u32);
        let i = iy * w + ix;
        for (k, sum) in sum.iter_mut().enumerate() {
            let at = |p: u32| (p >> (8 * k)) & 255;
            let lerp = |a: u32, b: u32, t: u32| (a * (256 - t) + b * t + 128) >> 8;
            let top = lerp(at(src[i]), at(src[i + 1]), wx);
            let below = lerp(at(src[i + w]), at(src[i + w + 1]), wx);
            *sum += lerp(top, below, wy) * weight;
        }
    }
    (0..4).fold(0, |p, k| p | ((sum[k] + 128) >> 8) << (8 * k))
}

/// [`pixel`] for eight pixels side by side. Returns the first column not done.
#[cfg(target_arch = "x86_64")]
#[target_feature(enable = "avx2")]
unsafe fn row_avx2(
    src: &[u32],
    row: &mut [u32],
    w: usize,
    h: usize,
    y: usize,
    (cx, cy): (f32, f32),
    moves: &[Move],
) -> usize {
    use std::arch::x86_64::*;
    // Two channels of eight pixels, each in 16 bits.
    #[target_feature(enable = "avx2")]
    #[inline]
    fn lerp(a: __m256i, b: __m256i, t: __m256i) -> __m256i {
        let keep = _mm256_sub_epi16(_mm256_set1_epi16(256), t);
        let sum = _mm256_add_epi16(_mm256_mullo_epi16(a, keep), _mm256_mullo_epi16(b, t));
        _mm256_srli_epi16(_mm256_add_epi16(sum, _mm256_set1_epi16(128)), 8)
    }
    let vy = y as f32 + 0.5 - cy;
    let mask = _mm256_set1_epi32(0x00ff_00ff);
    let (zero, right, bottom) =
        (_mm256_setzero_ps(), _mm256_set1_ps((w - 2) as f32), _mm256_set1_ps((h - 2) as f32));
    let (ox, oy) = (_mm256_set1_ps(cx - 0.5), _mm256_set1_ps(cy - 0.5));
    let full = _mm256_set1_ps(256.0);
    let width = _mm256_set1_epi32(w as i32);
    let mut x = 2;
    while x + 8 <= w - 2 {
        let column = _mm256_add_epi32(
            _mm256_set1_epi32(x as i32),
            _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7),
        );
        let vx = _mm256_sub_ps(
            _mm256_add_ps(_mm256_cvtepi32_ps(column), _mm256_set1_ps(0.5)),
            _mm256_set1_ps(cx),
        );
        let (mut low, mut high) = (_mm256_setzero_si256(), _mm256_setzero_si256());
        for &Move { c, s, weight } in moves {
            let sx = _mm256_sub_ps(
                _mm256_add_ps(ox, _mm256_mul_ps(vx, _mm256_set1_ps(c))),
                _mm256_set1_ps(vy * s),
            );
            let sy = _mm256_add_ps(
                _mm256_add_ps(oy, _mm256_mul_ps(vx, _mm256_set1_ps(s))),
                _mm256_set1_ps(vy * c),
            );
            let sx = _mm256_min_ps(_mm256_max_ps(sx, zero), right);
            let sy = _mm256_min_ps(_mm256_max_ps(sy, zero), bottom);
            let (ix, iy) = (_mm256_cvttps_epi32(sx), _mm256_cvttps_epi32(sy));
            let part = |v: __m256, i: __m256i| {
                let t = _mm256_cvttps_epi32(_mm256_mul_ps(
                    _mm256_sub_ps(v, _mm256_cvtepi32_ps(i)),
                    full,
                ));
                _mm256_or_si256(t, _mm256_slli_epi32(t, 16))
            };
            let (wx, wy) = (part(sx, ix), part(sy, iy));
            let i = _mm256_add_epi32(_mm256_mullo_epi32(iy, width), ix);
            let read = |by: usize| {
                // SAFETY: ix <= w - 2 and iy <= h - 2, so i + by is inside.
                unsafe { _mm256_i32gather_epi32::<4>(src.as_ptr().add(by).cast(), i) }
            };
            let four = [read(0), read(1), read(w), read(w + 1)];
            let mix = |of: [__m256i; 4]| lerp(lerp(of[0], of[1], wx), lerp(of[2], of[3], wx), wy);
            let weight = _mm256_set1_epi16(weight as i16);
            low = _mm256_add_epi16(
                low,
                _mm256_mullo_epi16(mix(four.map(|p| _mm256_and_si256(p, mask))), weight),
            );
            let upper = four.map(|p| _mm256_and_si256(_mm256_srli_epi32(p, 8), mask));
            high = _mm256_add_epi16(high, _mm256_mullo_epi16(mix(upper), weight));
        }
        let mean =
            |sum: __m256i| _mm256_srli_epi16(_mm256_add_epi16(sum, _mm256_set1_epi16(128)), 8);
        let out = _mm256_or_si256(mean(low), _mm256_slli_epi32(mean(high), 8));
        // SAFETY: x + 8 <= w - 2.
        unsafe { _mm256_storeu_si256(row.as_mut_ptr().add(x).cast(), out) };
        x += 8;
    }
    x
}

#[cfg(test)]
mod tests {
    use super::*;

    fn art(w: usize, h: usize) -> Vec<u32> {
        crate::timing::art(w, h)
    }

    #[test]
    fn the_passes_make_enough_places_of_few_each() {
        for n in 2..=64 {
            let plan = passes(n);
            assert!(plan.iter().product::<u32>() >= n, "{n}: {plan:?}");
            assert!(plan.iter().all(|&m| (2..=5).contains(&m)), "{n}: {plan:?}");
        }
    }

    #[test]
    fn wide_instructions_give_the_same_pixels() {
        let (w, h) = (157, 93);
        let src = art(w, h);
        let places = [(0.9, 0.3), (1.0, -0.2), (0.4, 0.0), (1.7, 0.1), (1.0, 0.0f32)];
        for n in [2, 3, 5] {
            let moves: Vec<Move> = places
                .iter()
                .zip(weights(&[1.0, 0.7, 1.3, 1.0, 0.9][..n]))
                .map(|(&(c, s), weight)| Move { c, s, weight })
                .collect();
            assert_eq!(moves.iter().map(|m| m.weight).sum::<u32>(), 256);
            let (mut wide, mut plain) = (vec![1; w * h], vec![2; w * h]);
            pass(&src, &mut wide, w, h, (60.3, 41.7), &moves, true);
            pass(&src, &mut plain, w, h, (60.3, 41.7), &moves, false);
            assert!(wide == plain);
        }
    }

    /// Every place read one by one in floating point, `n` evenly spaced.
    #[allow(clippy::too_many_arguments)]
    fn plainly(
        src: &[u32],
        w: usize,
        h: usize,
        (cx, cy): (f32, f32),
        spin: bool,
        extent: f32,
        n: u32,
    ) -> Vec<[f32; 4]> {
        (0..w * h)
            .into_par_iter()
            .map(|at| {
                let (vx, vy) = ((at % w) as f32 + 0.5 - cx, (at / w) as f32 + 0.5 - cy);
                let mut acc = [0.0f32; 4];
                for i in 0..n {
                    let t = i as f32 / (n - 1) as f32 - 0.5;
                    let (c, s, k) = if spin {
                        ((extent * t).cos(), (extent * t).sin(), 1.0)
                    } else {
                        (1.0, 0.0, 1.0 + extent * t)
                    };
                    let (qx, qy) =
                        (cx + (vx * c - vy * s) * k - 0.5, cy + (vx * s + vy * c) * k - 0.5);
                    let (ix, iy) = (qx.floor(), qy.floor());
                    for j in 0..4 {
                        let (px, py) = (ix + (j & 1) as f32, iy + (j >> 1) as f32);
                        if px < 0.0 || py < 0.0 || px >= w as f32 || py >= h as f32 {
                            continue;
                        }
                        let weight = (1.0 - (qx - px).abs()) * (1.0 - (qy - py).abs());
                        let p = src[py as usize * w + px as usize];
                        for (k, a) in acc.iter_mut().enumerate() {
                            *a += weight * ((p >> (8 * k)) & 255) as f32 / n as f32;
                        }
                    }
                }
                acc
            })
            .collect()
    }

    /// The passes are as close to the smooth blur (very many places) as twenty
    /// places read one by one were, or closer.
    #[test]
    fn stepwise_passes_are_as_good_as_reading_every_place() {
        let (w, h) = (480, 270);
        let src = art(w, h);
        let centre = (260.0f32, 110.0f32);
        for (spin, extent) in [(false, 0.2f32), (true, 0.35), (false, 0.6), (true, 1.0)] {
            let mut fast = src.clone();
            centre_blur(&mut fast, w, h, centre.0, centre.1, spin, extent, 20);
            let truth = plainly(&src, w, h, centre, spin, extent, 200);
            let old = plainly(&src, w, h, centre, spin, extent, 20);
            let (mut new_off, mut old_off, mut count) = (0.0f64, 0.0f64, 0.0f64);
            for y in 8..h - 8 {
                for x in 8..w - 8 {
                    let i = y * w + x;
                    for k in 0..4 {
                        let new = ((fast[i] >> (8 * k)) & 255) as f32;
                        new_off += f64::from((new - truth[i][k]).abs());
                        old_off += f64::from((old[i][k].round() - truth[i][k]).abs());
                        count += 1.0;
                    }
                }
            }
            let (new_off, old_off) = (new_off / count, old_off / count);
            println!(
                "spin {spin} {extent}: {new_off:.2} levels from smooth, one by one {old_off:.2}"
            );
            assert!(new_off < old_off * 1.2 + 0.5, "{spin} {extent}: {new_off} {old_off}");
        }
    }
}
