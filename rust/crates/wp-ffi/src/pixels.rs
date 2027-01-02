//! Painted pictures kept small in memory. See the header.

use std::panic::{AssertUnwindSafe, catch_unwind};
use wp_project::pixels::Picture;

/// The sizes travel with the packed picture, so that restoring needs no trust
/// in what the caller says about them.
pub struct WpPixels {
    picture: Picture,
    width: usize,
    height: usize,
}

/// # Safety
/// `px` points to `stride * (h - 1) + w` pixels that nobody changes during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_pixels_new(
    px: *const u32,
    stride: i32,
    w: i32,
    h: i32,
) -> *mut WpPixels {
    let run = || -> Option<WpPixels> {
        let size = |v: i32| usize::try_from(v).ok().filter(|&v| v > 0);
        let (stride, width, height) = (size(stride)?, size(w)?, size(h)?);
        if px.is_null() || stride < width {
            return None;
        }
        let len = stride.checked_mul(height - 1)?.checked_add(width)?;
        let px = unsafe { std::slice::from_raw_parts(px, len) };
        let picture = Picture::pack(px, stride, width, height)?;
        Some(WpPixels { picture, width, height })
    };
    let packed = catch_unwind(AssertUnwindSafe(run)).ok().flatten();
    packed.map_or(std::ptr::null_mut(), |p| Box::into_raw(Box::new(p)))
}

/// # Safety
/// `pixels` comes from `wp_pixels_new`; `px` points to `stride * (h - 1) + w`
/// pixels that nobody else uses during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_pixels_restore(
    pixels: *const WpPixels,
    px: *mut u32,
    stride: i32,
) -> i32 {
    let run = || -> Option<bool> {
        let pixels = unsafe { pixels.as_ref() }?;
        let stride = usize::try_from(stride).ok()?;
        if px.is_null() || stride < pixels.width {
            return None;
        }
        let len = stride.checked_mul(pixels.height - 1)?.checked_add(pixels.width)?;
        let px = unsafe { std::slice::from_raw_parts_mut(px, len) };
        Some(pixels.picture.unpack(px, stride))
    };
    i32::from(catch_unwind(AssertUnwindSafe(run)).ok().flatten() == Some(true))
}

/// # Safety
/// `pixels` is null or comes from `wp_pixels_new`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_pixels_bytes(pixels: *const WpPixels) -> u64 {
    unsafe { pixels.as_ref() }.map_or(0, |p| p.picture.bytes() as u64)
}

/// # Safety
/// `pixels` is null or comes from `wp_pixels_new` and is not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_pixels_free(pixels: *mut WpPixels) {
    if !pixels.is_null() {
        drop(unsafe { Box::from_raw(pixels) });
    }
}
