//! The brush loops of wp-brush for the application. Rows of a mask lie one
//! after another; see `include/widerpro_rs.h`.

use wp_brush::{Gray, Ink, Round, Tip};

/// # Safety
/// `mask` points to `width * height` values that nobody else uses.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_brush_round_mask(
    mask: *mut f32,
    width: i32,
    height: i32,
    stamp: *const Round,
) {
    if mask.is_null() || stamp.is_null() || width <= 0 || height <= 0 {
        return;
    }
    // SAFETY: promised by the caller.
    let (mask, stamp) = unsafe {
        (
            std::slice::from_raw_parts_mut(mask, width as usize * height as usize),
            &*stamp,
        )
    };
    wp_brush::round_mask(mask, width as usize, stamp);
}

/// # Safety
/// As above; `pixels` holds `rows` rows of `stride` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_brush_tip_mask(
    mask: *mut f32,
    width: i32,
    height: i32,
    stamp: *const Tip,
    pixels: *const u8,
    columns: i32,
    rows: i32,
    stride: i32,
) {
    if mask.is_null() || stamp.is_null() || pixels.is_null() {
        return;
    }
    if width <= 0 || height <= 0 || columns <= 0 || rows <= 0 || stride < columns {
        return;
    }
    // SAFETY: promised by the caller.
    let (mask, stamp, pixels) = unsafe {
        (
            std::slice::from_raw_parts_mut(mask, width as usize * height as usize),
            &*stamp,
            std::slice::from_raw_parts(pixels, stride as usize * rows as usize),
        )
    };
    let img = Gray {
        pixels,
        width: columns,
        height: rows,
        stride: stride as usize,
    };
    wp_brush::tip_mask(mask, width as usize, stamp, &img);
}

/// # Safety
/// `out`, `mask`, `cov`, `orig` and `rgb` (which may be null) each point to
/// `count` values of their own.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_brush_compose(
    out: *mut u32,
    mask: *const f32,
    cov: *mut f32,
    orig: *const u32,
    rgb: *mut u32,
    count: i32,
    ink: *const Ink,
) {
    if out.is_null() || mask.is_null() || cov.is_null() || orig.is_null() || ink.is_null() {
        return;
    }
    let Ok(n) = usize::try_from(count) else {
        return;
    };
    // SAFETY: promised by the caller.
    unsafe {
        wp_brush::compose(
            std::slice::from_raw_parts_mut(out, n),
            std::slice::from_raw_parts(mask, n),
            std::slice::from_raw_parts_mut(cov, n),
            std::slice::from_raw_parts(orig, n),
            (!rgb.is_null()).then(|| std::slice::from_raw_parts_mut(rgb, n)),
            &*ink,
        );
    }
}

/// # Safety
/// `mask` and `grain` each point to `count` values.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_brush_grain(
    mask: *mut f32,
    grain: *const f32,
    count: i32,
    strength: f32,
    mode: i32,
) {
    if mask.is_null() || grain.is_null() {
        return;
    }
    let Ok(n) = usize::try_from(count) else {
        return;
    };
    // SAFETY: promised by the caller.
    unsafe {
        wp_brush::grain_run(
            std::slice::from_raw_parts_mut(mask, n),
            std::slice::from_raw_parts(grain, n),
            strength,
            mode,
        );
    }
}

/// # Safety
/// `mask` and `pixels` each point to `count` values, `sums` to five.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_brush_colour_sums(
    mask: *const f32,
    pixels: *const u32,
    count: i32,
    sums: *mut f64,
) {
    if mask.is_null() || pixels.is_null() || sums.is_null() {
        return;
    }
    let Ok(n) = usize::try_from(count) else {
        return;
    };
    // SAFETY: promised by the caller.
    unsafe {
        wp_brush::colour_sums(
            std::slice::from_raw_parts(mask, n),
            std::slice::from_raw_parts(pixels, n),
            &mut *(sums as *mut [f64; 5]),
        );
    }
}
