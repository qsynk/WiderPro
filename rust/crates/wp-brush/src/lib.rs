//! The inner loops of the brush engine: the mask of one stamp, paper grain,
//! and laying the stroke on the picture.
//!
//! Each loop is written pixel by pixel without branches that stop the compiler
//! from using wide vectors. The version for AVX2 is chosen while the program
//! runs; older processors take the plain one and get the same pixels (there is
//! no fused multiply-add in either).

use rayon::prelude::*;

/// Stamps with more pixels than this are made by several threads.
const SHARED: usize = 96 * 1024;
/// Rows that one thread takes at a time.
const BAND: usize = 48;

/// Builds `$name` twice, plain and for AVX2, and picks one when it is called.
macro_rules! wide {
    ($(#[$doc:meta])* pub fn $name:ident / $body:ident ($($arg:ident : $ty:ty),* $(,)?)) => {
        $(#[$doc])*
        #[allow(clippy::too_many_arguments)]
        pub fn $name($($arg: $ty),*) {
            #[cfg(target_arch = "x86_64")]
            {
                #[target_feature(enable = "avx2")]
                #[allow(clippy::too_many_arguments)]
                unsafe fn avx2($($arg: $ty),*) {
                    $body($($arg),*);
                }
                if std::arch::is_x86_feature_detected!("avx2") {
                    // SAFETY: the processor has it.
                    return unsafe { avx2($($arg),*) };
                }
            }
            $body($($arg),*);
        }
    };
}

/// A round stamp. Pixel (x, y) of the mask lies at (x + left, y + top) from
/// the centre of the canvas grid.
#[derive(Clone, Copy)]
#[repr(C)]
pub struct Round {
    pub left: i32,
    pub top: i32,
    pub cx: f32,
    pub cy: f32,
    pub cos: f32,
    pub sin: f32,
    pub inv_rx: f32,
    pub inv_ry: f32,
    /// Outer radius in tip radii, a little beyond 1 for the soft pixel rim.
    pub top_r: f32,
    pub inv_ramp: f32,
    pub hardness: f32,
    pub soft_edge: i32,
    pub antialias: i32,
}

#[inline(always)]
fn round_body(mask: &mut [f32], width: usize, s: &Round) {
    if width == 0 {
        return;
    }
    let limit = s.top_r * s.top_r;
    let cut = s.hardness + (1.0 - s.hardness) * 0.5;
    let cut2 = cut * cut;
    let (soft, aa) = (s.soft_edge != 0, s.antialias != 0);
    for (y, row) in mask.chunks_exact_mut(width).enumerate() {
        let dy = (s.top + y as i32) as f32 + 0.5 - s.cy;
        let (ys, yc) = (dy * s.sin, dy * s.cos);
        for (x, out) in row.iter_mut().enumerate() {
            let dx = (s.left + x as i32) as f32 + 0.5 - s.cx;
            let u = (dx * s.cos - ys) * s.inv_rx;
            let v = (dx * s.sin + yc) * s.inv_ry;
            let r2 = u * u + v * v;
            let value = if aa {
                let t = ((s.top_r - r2.sqrt()) * s.inv_ramp).max(0.0).min(1.0);
                if soft { t * t * (3.0 - 2.0 * t) } else { t }
            } else if r2 <= cut2 {
                1.0
            } else {
                0.0
            };
            *out = if r2 >= limit { 0.0 } else { value };
        }
    }
}

wide! {
    /// Writes the mask of a round stamp, `width` values to a row.
    pub fn round_rows / round_body(mask: &mut [f32], width: usize, s: &Round)
}

/// As `round_rows`, with large stamps shared out between threads.
pub fn round_mask(mask: &mut [f32], width: usize, s: &Round) {
    if width == 0 || mask.len() <= SHARED {
        return round_rows(mask, width, s);
    }
    mask.par_chunks_mut(width * BAND).enumerate().for_each(|(band, rows)| {
        let mut part = *s;
        part.top += (band * BAND) as i32;
        round_rows(rows, width, &part);
    });
}

/// A stamp made from a picture.
#[derive(Clone, Copy)]
#[repr(C)]
pub struct Tip {
    pub left: i32,
    pub top: i32,
    pub cx: f32,
    pub cy: f32,
    pub cos: f32,
    pub sin: f32,
    pub roundness: f32,
    /// Half of the stamp in canvas pixels, before it is turned.
    pub half_w: f32,
    pub half_h: f32,
    /// Picture pixels for one canvas pixel.
    pub to_x: f32,
    pub to_y: f32,
    pub antialias: i32,
    pub flip_x: i32,
    pub flip_y: i32,
}

/// The picture of a tip: `stride` bytes from row to row.
pub struct Gray<'a> {
    pub pixels: &'a [u8],
    pub width: i32,
    pub height: i32,
    pub stride: usize,
}

#[inline(always)]
fn tip_body(mask: &mut [f32], width: usize, s: &Tip, img: &Gray<'_>) {
    if width == 0 || img.width <= 0 || img.height <= 0 {
        return;
    }
    let (w, h) = (img.width, img.height);
    let (hw, hh) = (w as f32 * 0.5, h as f32 * 0.5);
    let aa = s.antialias != 0;
    let fx_sign = if s.flip_x != 0 { -1.0f32 } else { 1.0 };
    let fy_sign = if s.flip_y != 0 { -1.0f32 } else { 1.0 };
    let at = |x: i32, y: i32| -> f32 {
        if x < 0 || y < 0 || x >= w || y >= h {
            0.0
        } else {
            img.pixels[y as usize * img.stride + x as usize] as f32
        }
    };
    for (y, row) in mask.chunks_exact_mut(width).enumerate() {
        let dy = (s.top + y as i32) as f32 + 0.5 - s.cy;
        for (x, out) in row.iter_mut().enumerate() {
            let dx = (s.left + x as i32) as f32 + 0.5 - s.cx;
            let qx = dx * s.cos - dy * s.sin;
            let qy = (dx * s.sin + dy * s.cos) / s.roundness;
            if qx.abs() > s.half_w + 1.0 || qy.abs() > s.half_h + 1.0 {
                *out = 0.0;
                continue;
            }
            let px = qx * fx_sign * s.to_x + hw - 0.5;
            let py = qy * fy_sign * s.to_y + hh - 0.5;
            let (x0, y0) = (px.floor(), py.floor());
            let (ax, ay) = (px - x0, py - y0);
            let (x0, y0) = (x0 as i32, y0 as i32);
            let a = at(x0, y0) * (1.0 - ax) + at(x0 + 1, y0) * ax;
            let b = at(x0, y0 + 1) * (1.0 - ax) + at(x0 + 1, y0 + 1) * ax;
            let v = (a * (1.0 - ay) + b * ay) * (1.0 / 255.0);
            *out = if aa {
                v
            } else if v >= 0.5 {
                1.0
            } else {
                0.0
            };
        }
    }
}

/// The same as `tip_body`, eight pixels at a time: same operations in the
/// same order, so the same values.
#[cfg(target_arch = "x86_64")]
#[target_feature(enable = "avx2")]
unsafe fn tip_avx2(mask: &mut [f32], width: usize, s: &Tip, img: &Gray<'_>) {
    use std::arch::x86_64::*;
    let (w, h) = (img.width, img.height);
    // A gathered read takes four bytes: the picture has to allow that at its end.
    let safe_end = img.pixels.len() as i64 - 4;
    if width == 0 || w <= 0 || h <= 0 || safe_end < 0 {
        return tip_body(mask, width, s, img);
    }
    let (hw, hh) = (w as f32 * 0.5, h as f32 * 0.5);
    let fx_sign = if s.flip_x != 0 { -1.0f32 } else { 1.0 };
    let fy_sign = if s.flip_y != 0 { -1.0f32 } else { 1.0 };
    let set = _mm256_set1_ps;
    let seti = _mm256_set1_epi32;
    let (left, cx, cos, sin) = (seti(s.left), set(s.cx), set(s.cos), set(s.sin));
    let (round, half, one, none) = (set(s.roundness), set(0.5), set(1.0), _mm256_setzero_ps());
    let (limit_w, limit_h) = (set(s.half_w + 1.0), set(s.half_h + 1.0));
    let (fx_sign, fy_sign) = (set(fx_sign), set(fy_sign));
    let (to_x, to_y, hw, hh) = (set(s.to_x), set(s.to_y), set(hw), set(hh));
    let (cols, rows_n, stride) = (seti(w), seti(h), seti(img.stride as i32));
    let minus = seti(-1);
    let end = seti(safe_end.min(i32::MAX as i64) as i32);
    let byte = seti(255);
    let unit = set(1.0 / 255.0);
    let sign = set(-0.0);
    let steps = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    let base = img.pixels.as_ptr() as *const i32;

    // The picture at (x, y), 0 outside it.
    let at = |x: __m256i, y: __m256i| -> __m256 {
        let inside = _mm256_and_si256(
            _mm256_and_si256(_mm256_cmpgt_epi32(x, minus), _mm256_cmpgt_epi32(cols, x)),
            _mm256_and_si256(_mm256_cmpgt_epi32(y, minus), _mm256_cmpgt_epi32(rows_n, y)),
        );
        let offset = _mm256_and_si256(
            _mm256_add_epi32(_mm256_mullo_epi32(y, stride), x),
            inside,
        );
        // The last bytes of the picture are read from further back and shifted down.
        let from = _mm256_min_epi32(offset, end);
        let shift = _mm256_slli_epi32(_mm256_sub_epi32(offset, from), 3);
        // SAFETY: `from` lies between 0 and the length less four.
        let four = unsafe { _mm256_i32gather_epi32::<1>(base, from) };
        let value = _mm256_and_si256(_mm256_srlv_epi32(four, shift), byte);
        _mm256_cvtepi32_ps(_mm256_and_si256(value, inside))
    };

    for (y, row) in mask.chunks_exact_mut(width).enumerate() {
        let dy = (s.top + y as i32) as f32 + 0.5 - s.cy;
        let (dys, dyc) = (set(dy * s.sin), set(dy * s.cos));
        let mut x = 0;
        while x + 8 <= width {
            let column = _mm256_add_epi32(left, _mm256_add_epi32(seti(x as i32), steps));
            let dx = _mm256_sub_ps(_mm256_add_ps(_mm256_cvtepi32_ps(column), half), cx);
            let qx = _mm256_sub_ps(_mm256_mul_ps(dx, cos), dys);
            let qy = _mm256_div_ps(_mm256_add_ps(_mm256_mul_ps(dx, sin), dyc), round);
            let out = _mm256_or_ps(
                _mm256_cmp_ps::<_CMP_GT_OQ>(_mm256_andnot_ps(sign, qx), limit_w),
                _mm256_cmp_ps::<_CMP_GT_OQ>(_mm256_andnot_ps(sign, qy), limit_h),
            );
            let px = _mm256_sub_ps(
                _mm256_add_ps(_mm256_mul_ps(_mm256_mul_ps(qx, fx_sign), to_x), hw),
                half,
            );
            let py = _mm256_sub_ps(
                _mm256_add_ps(_mm256_mul_ps(_mm256_mul_ps(qy, fy_sign), to_y), hh),
                half,
            );
            let (x0f, y0f) = (_mm256_floor_ps(px), _mm256_floor_ps(py));
            let (ax, ay) = (_mm256_sub_ps(px, x0f), _mm256_sub_ps(py, y0f));
            let (x0, y0) = (_mm256_cvttps_epi32(x0f), _mm256_cvttps_epi32(y0f));
            let (x1, y1) = (
                _mm256_add_epi32(x0, seti(1)),
                _mm256_add_epi32(y0, seti(1)),
            );
            let ix = _mm256_sub_ps(one, ax);
            let a = _mm256_add_ps(_mm256_mul_ps(at(x0, y0), ix), _mm256_mul_ps(at(x1, y0), ax));
            let b = _mm256_add_ps(_mm256_mul_ps(at(x0, y1), ix), _mm256_mul_ps(at(x1, y1), ax));
            let mut v = _mm256_mul_ps(
                _mm256_add_ps(
                    _mm256_mul_ps(a, _mm256_sub_ps(one, ay)),
                    _mm256_mul_ps(b, ay),
                ),
                unit,
            );
            if s.antialias == 0 {
                v = _mm256_and_ps(_mm256_cmp_ps::<_CMP_GE_OQ>(v, half), one);
            }
            v = _mm256_blendv_ps(v, none, out);
            // SAFETY: x + 8 <= width.
            unsafe { _mm256_storeu_ps(row.as_mut_ptr().add(x), v) };
            x += 8;
        }
        if x < width {
            let mut rest = *s;
            rest.left += x as i32;
            rest.top += y as i32;
            tip_body(&mut row[x..], width - x, &rest, img);
        }
    }
}

/// Writes the mask of a picture stamp on this thread.
pub fn tip_rows(mask: &mut [f32], width: usize, s: &Tip, img: &Gray<'_>) {
    #[cfg(target_arch = "x86_64")]
    if std::arch::is_x86_feature_detected!("avx2") {
        // SAFETY: the processor has it.
        return unsafe { tip_avx2(mask, width, s, img) };
    }
    tip_body(mask, width, s, img);
}

/// Writes the mask of a picture stamp, `width` values to a row; large stamps
/// are shared out between threads.
pub fn tip_mask(mask: &mut [f32], width: usize, s: &Tip, img: &Gray<'_>) {
    if width == 0 || mask.len() <= SHARED {
        return tip_rows(mask, width, s, img);
    }
    mask.par_chunks_mut(width * BAND).enumerate().for_each(|(band, rows)| {
        let mut part = *s;
        part.top += (band * BAND) as i32;
        tip_rows(rows, width, &part, img);
    });
}

/// Paper grain on a run of the mask. `grain` are the greys of the grain under
/// the same pixels, 0 to 1. Mode 0 multiplies, 1 subtracts, 2 is hard.
#[inline(always)]
fn grain_body(mask: &mut [f32], grain: &[f32], strength: f32, mode: i32) {
    let s = strength;
    match mode {
        0 => {
            for (m, &t) in mask.iter_mut().zip(grain) {
                let v = *m * (1.0 + s * (t - 1.0));
                *m = if *m > 0.0 { v } else { *m };
            }
        }
        1 => {
            for (m, &t) in mask.iter_mut().zip(grain) {
                let v = (*m - s * (1.0 - t)).max(0.0);
                *m = if *m > 0.0 { v } else { *m };
            }
        }
        _ => {
            for (m, &t) in mask.iter_mut().zip(grain) {
                let k = ((*m - s * (1.0 - t)) * 8.0 + 0.5).max(0.0).min(1.0);
                let v = m.min(1.0) * (1.0 - s) + k * s;
                *m = if *m > 0.0 && s > 0.0 { v } else { *m };
            }
        }
    }
}

wide! {
    /// See `grain_body`.
    pub fn grain_run / grain_body(mask: &mut [f32], grain: &[f32], strength: f32, mode: i32)
}

/// Adds the colour under a run of the mask, weighted by it, to `sums`: red,
/// green, blue, alpha and the weight itself.
#[inline(always)]
fn sum_body(mask: &[f32], pixels: &[u32], sums: &mut [f64; 5]) {
    const LANES: usize = 8;
    let n = mask.len().min(pixels.len());
    let mut lanes = [[0f64; LANES]; 5];
    let whole_lanes = n - n % LANES;
    for (m, p) in mask[..whole_lanes]
        .chunks_exact(LANES)
        .zip(pixels[..whole_lanes].chunks_exact(LANES))
    {
        for i in 0..LANES {
            let w = m[i].max(0.0);
            let (r, g, b, a) = channels(p[i]);
            lanes[0][i] += f64::from(r * w);
            lanes[1][i] += f64::from(g * w);
            lanes[2][i] += f64::from(b * w);
            lanes[3][i] += f64::from(a * w);
            lanes[4][i] += f64::from(w);
        }
    }
    for i in whole_lanes..n {
        let w = mask[i].max(0.0);
        let (r, g, b, a) = channels(pixels[i]);
        for (k, v) in [r * w, g * w, b * w, a * w, w].into_iter().enumerate() {
            lanes[k][0] += f64::from(v);
        }
    }
    for (sum, lane) in sums.iter_mut().zip(lanes) {
        *sum += lane.iter().sum::<f64>();
    }
}

wide! {
    /// See `sum_body`.
    pub fn colour_sums / sum_body(mask: &[f32], pixels: &[u32], sums: &mut [f64; 5])
}

/// How the coverage of a stroke is laid on the picture.
pub const NORMAL: i32 = 0;
pub const BEHIND: i32 = 1;
pub const ERASE: i32 = 2;

/// One stamp laid on a block of the stroke.
#[derive(Clone, Copy)]
#[repr(C)]
pub struct Ink {
    /// Premultiplied colour of the stamp, 0..255, and its own alpha.
    pub r: f32,
    pub g: f32,
    pub b: f32,
    pub a: f32,
    pub alpha: f32,
    pub cap: f32,
    pub flow: f32,
    pub mode: i32,
    /// The colour of the stamp as 0xffRRGGBB, for strokes of many colours.
    pub rgb: u32,
}

#[inline(always)]
fn channels(p: u32) -> (f32, f32, f32, f32) {
    (
        ((p >> 16) & 255) as f32,
        ((p >> 8) & 255) as f32,
        (p & 255) as f32,
        (p >> 24) as f32,
    )
}

#[inline(always)]
fn whole(v: f32) -> i32 {
    // SAFETY: the callers pass values between -1 and 1024.
    unsafe { (v + 0.5).to_int_unchecked() }
}

#[inline(always)]
fn pack(r: f32, g: f32, b: f32, a: f32) -> u32 {
    let a = whole(a.max(0.0).min(255.0)).max(0).min(255);
    let c = |v: f32| whole(v.max(0.0).min(255.0)).max(0).min(a);
    ((a as u32) << 24) | ((c(r) as u32) << 16) | ((c(g) as u32) << 8) | c(b) as u32
}

#[inline(always)]
fn compose_row<const MODE: i32>(
    out: &mut [u32],
    mask: &[f32],
    cov: &mut [f32],
    orig: &[u32],
    ink: &Ink,
) {
    let n = out.len();
    let (mask, cov, orig) = (&mask[..n], &mut cov[..n], &orig[..n]);
    for i in 0..n {
        let a = mask[i] * ink.flow;
        let old = cov[i];
        let paints = a > 0.0 && old < ink.cap;
        let c = old + (ink.cap - old) * a.min(1.0);
        cov[i] = if paints { c } else { old };
        let (or, og, ob, oa) = channels(orig[i]);
        let new = match MODE {
            ERASE => {
                let k = 1.0 - c;
                pack(or * k, og * k, ob * k, oa * k)
            }
            BEHIND => {
                let k = 1.0 - oa * (1.0 / 255.0);
                pack(
                    or + ink.r * c * k,
                    og + ink.g * c * k,
                    ob + ink.b * c * k,
                    oa + ink.a * c * k,
                )
            }
            _ => {
                let k = 1.0 - c * ink.alpha;
                pack(
                    ink.r * c + or * k,
                    ink.g * c + og * k,
                    ink.b * c + ob * k,
                    ink.a * c + oa * k,
                )
            }
        };
        out[i] = if paints { new } else { out[i] };
    }
}

/// Strokes whose stamps differ in colour keep a colour for each pixel.
#[inline(always)]
fn compose_colours<const MODE: i32>(
    out: &mut [u32],
    mask: &[f32],
    cov: &mut [f32],
    orig: &[u32],
    rgb: &mut [u32],
    ink: &Ink,
) {
    let n = out.len();
    let (mask, cov, orig, rgb) = (&mask[..n], &mut cov[..n], &orig[..n], &mut rgb[..n]);
    let (ir, ig, ib) = (
        ((ink.rgb >> 16) & 255) as i32,
        ((ink.rgb >> 8) & 255) as i32,
        (ink.rgb & 255) as i32,
    );
    for i in 0..n {
        let a = mask[i] * ink.flow;
        let old = cov[i];
        let paints = a > 0.0 && old < ink.cap;
        let c = old + (ink.cap - old) * a.min(1.0);
        cov[i] = if paints { c } else { old };
        let s = rgb[i];
        let first = old <= 0.0 || s == 0;
        let w = (c - old) / c;
        let mix = |have: i32, new: i32| {
            // SAFETY: a value between two bytes, or not used at all.
            let v: i32 = unsafe { (have as f32 + (new - have) as f32 * w + 0.5).to_int_unchecked() };
            v & 255
        };
        let (hr, hg, hb) = (
            ((s >> 16) & 255) as i32,
            ((s >> 8) & 255) as i32,
            (s & 255) as i32,
        );
        // `w` is not a number where nothing is painted; that pixel keeps its own.
        let (r, g, b) = if first || !paints {
            (ir, ig, ib)
        } else {
            (mix(hr, ir), mix(hg, ig), mix(hb, ib))
        };
        let colour = 0xff00_0000 | ((r as u32) << 16) | ((g as u32) << 8) | b as u32;
        rgb[i] = if paints { colour } else { s };
        let (r, g, b) = (r as f32 * ink.alpha, g as f32 * ink.alpha, b as f32 * ink.alpha);
        let (or, og, ob, oa) = channels(orig[i]);
        let new = match MODE {
            ERASE => {
                let k = 1.0 - c;
                pack(or * k, og * k, ob * k, oa * k)
            }
            BEHIND => {
                let k = 1.0 - oa * (1.0 / 255.0);
                pack(
                    or + r * c * k,
                    og + g * c * k,
                    ob + b * c * k,
                    oa + ink.a * c * k,
                )
            }
            _ => {
                let k = 1.0 - c * ink.alpha;
                pack(
                    r * c + or * k,
                    g * c + og * k,
                    b * c + ob * k,
                    ink.a * c + oa * k,
                )
            }
        };
        out[i] = if paints { new } else { out[i] };
    }
}

#[inline(always)]
fn compose_body(
    out: &mut [u32],
    mask: &[f32],
    cov: &mut [f32],
    orig: &[u32],
    rgb: Option<&mut [u32]>,
    ink: &Ink,
) {
    match (rgb, ink.mode) {
        (Some(rgb), ERASE) => compose_colours::<ERASE>(out, mask, cov, orig, rgb, ink),
        (Some(rgb), BEHIND) => compose_colours::<BEHIND>(out, mask, cov, orig, rgb, ink),
        (Some(rgb), _) => compose_colours::<NORMAL>(out, mask, cov, orig, rgb, ink),
        (None, ERASE) => compose_row::<ERASE>(out, mask, cov, orig, ink),
        (None, BEHIND) => compose_row::<BEHIND>(out, mask, cov, orig, ink),
        (None, _) => compose_row::<NORMAL>(out, mask, cov, orig, ink),
    }
}

wide! {
    /// Raises the coverage of a run of pixels by the mask of a stamp, towards
    /// the ceiling of the ink, and lays the stroke over what was there before.
    pub fn compose / compose_body(
        out: &mut [u32],
        mask: &[f32],
        cov: &mut [f32],
        orig: &[u32],
        rgb: Option<&mut [u32]>,
        ink: &Ink,
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn wide_and_plain_tips_agree() {
        let pixels: Vec<u8> = (0..37 * 23).map(|i| (i * 31 % 251) as u8).collect();
        let img = Gray {
            pixels: &pixels,
            width: 37,
            height: 23,
            stride: 37,
        };
        for (flip, aa) in [(0, 1), (1, 1), (0, 0)] {
            let s = Tip {
                left: -31,
                top: -29,
                cx: 0.3,
                cy: -0.2,
                cos: 0.8,
                sin: 0.6,
                roundness: 0.7,
                half_w: 27.0,
                half_h: 17.0,
                to_x: 37.0 / 54.0,
                to_y: 23.0 / 34.0,
                antialias: aa,
                flip_x: flip,
                flip_y: flip,
            };
            let (mut plain, mut fast) = (vec![0f32; 61 * 59], vec![1f32; 61 * 59]);
            tip_body(&mut plain, 61, &s, &img);
            tip_rows(&mut fast, 61, &s, &img);
            assert_eq!(plain, fast);
        }
    }

    #[test]
    fn coverage_never_passes_the_ceiling() {
        let ink = Ink {
            r: 0.0,
            g: 0.0,
            b: 0.0,
            a: 255.0,
            alpha: 1.0,
            cap: 0.5,
            flow: 1.0,
            mode: NORMAL,
            rgb: 0xff00_0000,
        };
        let (mut out, mut cov) = ([0u32; 11], [0f32; 11]);
        for _ in 0..4 {
            compose(&mut out, &[1.0; 11], &mut cov, &[0; 11], None, &ink);
        }
        assert!(cov.iter().all(|&c| c == 0.5));
        assert!(out.iter().all(|&p| p >> 24 == 128));
    }
}
