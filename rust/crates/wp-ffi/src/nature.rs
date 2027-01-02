//! Rain, fire, smoke and water as shapes (wp-nature).

use wp_nature::{KINDS, Params, shapes};

#[repr(C)]
pub struct WpNature {
    pub kind: u32,
    pub tones: u32,
    pub seed: u32,
    pub width: f64,
    pub height: f64,
    pub amount: f64,
    pub size: f64,
    pub speed: f64,
    pub wind: f64,
    pub ground: f64,
    pub time: f64,
}

/// The shapes as numbers: for each one its tone, 1 when it takes an outline,
/// the line width (0: filled), its alpha, the number of points and the points.
/// `len` gets the count; free with `wp_nature_free`. Null when there is none.
///
/// # Safety
/// `p` and `len` are valid.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_nature_shapes(p: *const WpNature, len: *mut usize) -> *mut f32 {
    if p.is_null() || len.is_null() {
        return std::ptr::null_mut();
    }
    let p = unsafe { &*p };
    unsafe { *len = 0 };
    let out = std::panic::catch_unwind(|| {
        let Some(&kind) = KINDS.get(p.kind as usize) else { return Vec::new() };
        let params = Params {
            width: p.width,
            height: p.height,
            amount: p.amount,
            size: p.size,
            speed: p.speed,
            wind: p.wind,
            ground: p.ground,
            tones: p.tones,
            seed: p.seed,
        };
        let mut out = Vec::new();
        for s in shapes(kind, &params, p.time) {
            out.extend([
                f32::from(s.tone),
                f32::from(u8::from(s.outline)),
                s.width,
                s.alpha,
                s.points.len() as f32,
            ]);
            out.extend(s.points.iter().flatten());
        }
        out
    })
    .unwrap_or_default();
    if out.is_empty() {
        return std::ptr::null_mut();
    }
    let data = Box::into_raw(out.into_boxed_slice());
    unsafe { *len = (&(*data)).len() };
    data.cast()
}

/// # Safety
/// `data` and `len` are as `wp_nature_shapes` gave them.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_nature_free(data: *mut f32, len: usize) {
    if !data.is_null() {
        drop(unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(data, len)) });
    }
}
