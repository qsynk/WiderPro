//! The running mean that soft edges, glows, shadows and blurs are made of.
//!
//! Lanes are worked on side by side (64 columns, or 16 rows turned on their
//! side), so that the compiler can use the widest vectors there are. The
//! version for AVX2 is chosen while the program runs; older processors take
//! the plain one and get the same pixels.

use rayon::prelude::*;

const COLUMNS: usize = 64;
const ROWS: usize = 16;

/// Each row of `dst` becomes the mean of the 2 * radius + 1 rows around it.
/// The first and the last row repeat beyond the ends.
#[inline(always)]
fn slide<const N: usize>(src: &[[u32; N]], dst: &mut [[u32; N]], radius: usize) {
    let last = src.len() - 1;
    let inv = 1.0 / (2 * radius + 1) as f32;
    let mut sum = [[0u32; N]; 4];
    let shift = [0u32, 8, 16, 24];
    for i in 0..=2 * radius {
        let row = &src[i.saturating_sub(radius).min(last)];
        for (s, k) in sum.iter_mut().zip(shift) {
            for (s, c) in s.iter_mut().zip(row) {
                *s += (c >> k) & 255;
            }
        }
    }
    for (y, out) in dst.iter_mut().enumerate() {
        let mut pixels = [0u32; N];
        for (s, k) in sum.iter().zip(shift) {
            for (p, &s) in pixels.iter_mut().zip(s) {
                // Half a step keeps the quotient away from whole numbers by
                // more than the rounding of f32 for every radius up to 1000,
                // so cutting it off gives the exact floor(s / window).
                let mean = (s as i32 as f32 + 0.5) * inv;
                // SAFETY: a mean of bytes lies between 0 and 256.
                let mean: i32 = unsafe { mean.to_int_unchecked() };
                *p |= (mean as u32) << k;
            }
        }
        *out = pixels;
        let gone = &src[y.saturating_sub(radius)];
        let new = &src[(y + radius + 1).min(last)];
        for (s, k) in sum.iter_mut().zip(shift) {
            for ((s, a), b) in s.iter_mut().zip(new).zip(gone) {
                *s = s.wrapping_add((a >> k) & 255).wrapping_sub((b >> k) & 255);
            }
        }
    }
}

type Slide<const N: usize> = fn(&[[u32; N]], &mut [[u32; N]], usize);

fn plain<const N: usize>(src: &[[u32; N]], dst: &mut [[u32; N]], radius: usize) {
    slide(src, dst, radius);
}

#[cfg(target_arch = "x86_64")]
fn wide<const N: usize>(src: &[[u32; N]], dst: &mut [[u32; N]], radius: usize) {
    #[target_feature(enable = "avx2,fma")]
    unsafe fn run<const N: usize>(src: &[[u32; N]], dst: &mut [[u32; N]], radius: usize) {
        slide(src, dst, radius);
    }
    // SAFETY: only chosen by `best` when the processor has both.
    unsafe { run(src, dst, radius) }
}

fn best<const N: usize>() -> Slide<N> {
    #[cfg(target_arch = "x86_64")]
    if is_x86_feature_detected!("avx2") && is_x86_feature_detected!("fma") {
        return wide::<N>;
    }
    plain::<N>
}

/// A picture that several threads write to, each its own part of it.
struct Shared(*mut u32);
unsafe impl Sync for Shared {}
impl Shared {
    fn at(&self, i: usize) -> *mut u32 {
        // SAFETY: callers stay inside the picture (see `box_blur`).
        unsafe { self.0.add(i) }
    }
}

fn down(
    pixels: &mut [u32],
    stride: usize,
    w: usize,
    h: usize,
    radius: usize,
    slide: Slide<COLUMNS>,
) {
    let all = Shared(pixels.as_mut_ptr());
    (0..w.div_ceil(COLUMNS)).into_par_iter().for_each_init(
        || (vec![[0u32; COLUMNS]; h], vec![[0u32; COLUMNS]; h]),
        |(src, dst), band| {
            let x = band * COLUMNS;
            let n = COLUMNS.min(w - x);
            for (y, row) in src.iter_mut().enumerate() {
                // SAFETY: columns x..x + n of row y, which only this band uses.
                unsafe {
                    std::ptr::copy_nonoverlapping(all.at(y * stride + x), row.as_mut_ptr(), n)
                };
            }
            slide(src, dst, radius);
            for (y, row) in dst.iter().enumerate() {
                // SAFETY: as above.
                unsafe { std::ptr::copy_nonoverlapping(row.as_ptr(), all.at(y * stride + x), n) };
            }
        },
    );
}

fn across(pixels: &mut [u32], stride: usize, w: usize, radius: usize, slide: Slide<ROWS>) {
    pixels.par_chunks_mut(stride * ROWS).for_each_init(
        || (vec![[0u32; ROWS]; w], vec![[0u32; ROWS]; w]),
        |(src, dst), rows| {
            for (k, row) in rows.chunks(stride).enumerate() {
                for (s, &p) in src.iter_mut().zip(&row[..w]) {
                    s[k] = p;
                }
            }
            slide(src, dst, radius);
            for (k, row) in rows.chunks_mut(stride).enumerate() {
                for (p, d) in row[..w].iter_mut().zip(dst.iter()) {
                    *p = d[k];
                }
            }
        },
    );
}

/// Blurs `w` x `h` pixels of four bytes each in place, `passes` times across
/// and down. Three passes look like a Gaussian blur. Rows are `stride` pixels
/// apart. False when the numbers do not fit the slice.
pub fn box_blur(
    pixels: &mut [u32],
    stride: usize,
    w: usize,
    h: usize,
    rx: usize,
    ry: usize,
    passes: usize,
) -> bool {
    if w == 0 || h == 0 || stride < w || rx > 1000 || ry > 1000 {
        return false;
    }
    let Some(len) = stride.checked_mul(h - 1).and_then(|n| n.checked_add(w)) else { return false };
    if pixels.len() < len {
        return false;
    }
    let pixels = &mut pixels[..len];
    for _ in 0..passes {
        if rx > 0 {
            across(pixels, stride, w, rx, best());
        }
        if ry > 0 {
            down(pixels, stride, w, h, ry, best());
        }
    }
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    fn picture(w: usize, h: usize, stride: usize) -> Vec<u32> {
        let mut state = 7u32;
        (0..stride * h)
            .map(|i| {
                state = state.wrapping_mul(1664525).wrapping_add(1013904223);
                if i % stride < w { state } else { 0xdead_beef }
            })
            .collect()
    }

    /// The definition, slow and plain.
    fn slow(p: &[u32], stride: usize, w: usize, h: usize, rx: i64, ry: i64) -> Vec<u32> {
        let mut out = p.to_vec();
        for (r, horizontal) in [(rx, true), (ry, false)] {
            let from = out.clone();
            for y in 0..h {
                for x in 0..w {
                    let mut v = 0;
                    for k in [0, 8, 16, 24] {
                        let sum: u32 = (-r..=r)
                            .map(|d| {
                                let (mut a, mut b) = (x as i64, y as i64);
                                if horizontal {
                                    a += d
                                } else {
                                    b += d
                                }
                                let at = b.clamp(0, h as i64 - 1) as usize * stride
                                    + a.clamp(0, w as i64 - 1) as usize;
                                (from[at] >> k) & 255
                            })
                            .sum();
                        v |= (sum / (2 * r as u32 + 1)) << k;
                    }
                    out[y * stride + x] = v;
                }
            }
        }
        out
    }

    #[test]
    fn is_the_exact_mean_for_every_size() {
        for (w, h, stride) in [(1, 1, 1), (3, 70, 5), (70, 3, 70), (129, 37, 140), (64, 16, 64)] {
            for (rx, ry) in [(1, 1), (2, 0), (0, 5), (9, 40), (200, 133)] {
                let p = picture(w, h, stride);
                let mut q = p.clone();
                assert!(box_blur(&mut q, stride, w, h, rx, ry, 1));
                assert_eq!(q, slow(&p, stride, w, h, rx as i64, ry as i64), "{w}x{h} {rx} {ry}");
            }
        }
    }

    #[test]
    fn every_processor_gets_the_same_pixels() {
        let src: Vec<[u32; 16]> = (0..300u32)
            .map(|y| std::array::from_fn(|x| (y * 977 + x as u32 * 31).wrapping_mul(2654435761)))
            .collect();
        for radius in [1, 7, 127, 400, 1000] {
            let (mut a, mut b) = (vec![[0; 16]; 300], vec![[0; 16]; 300]);
            plain(&src, &mut a, radius);
            best::<16>()(&src, &mut b, radius);
            assert_eq!(a, b);
        }
    }

    #[test]
    fn refuses_what_does_not_fit() {
        let mut p = vec![0; 100];
        assert!(!box_blur(&mut p, 10, 10, 11, 1, 1, 1));
        assert!(!box_blur(&mut p, 5, 10, 2, 1, 1, 1));
        assert!(!box_blur(&mut p, 10, 10, 10, 2000, 1, 1));
        assert!(!box_blur(&mut p, usize::MAX, 10, 10, 1, 1, 1));
        assert!(box_blur(&mut p, 10, 10, 10, 1, 1, 1));
    }

    #[test]
    #[ignore = "prints times"]
    fn speed() {
        let (w, h) = (800, 3200);
        let p = picture(w, h, w);
        for (name, threads) in [("one thread", 1), ("two threads", 2)] {
            let pool = rayon::ThreadPoolBuilder::new().num_threads(threads).build().unwrap();
            let mut times: Vec<f64> = (0..15)
                .map(|_| {
                    let mut q = p.clone();
                    let t = std::time::Instant::now();
                    pool.install(|| box_blur(&mut q, w, w, h, 8, 8, 3));
                    t.elapsed().as_secs_f64() * 1e3
                })
                .collect();
            times.sort_by(f64::total_cmp);
            println!("{name}: {:.1} ms for three passes, 800 x 3200, radius 8", times[7]);
        }
    }
}
