//! Synchronous calls on caller-owned, tightly packed premultiplied ARGB.
use std::panic::{AssertUnwindSafe, catch_unwind};
use wp_colour::{self as c, Fill};

fn run(f: impl FnOnce() -> Option<()>) -> i32 {
    i32::from(catch_unwind(AssertUnwindSafe(f)).ok().flatten().is_some())
}
unsafe fn read<'a>(p: *const u32, n: usize) -> Option<&'a [u32]> {
    if p.is_null() || n == 0 || n > c::LIMIT {
        return None;
    }
    // SAFETY: each exported function requires n live pixels.
    Some(unsafe { std::slice::from_raw_parts(p, n) })
}

/// # Safety
/// v points at four writable doubles.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_colour_convert(src: u32, dst: u32, v: *mut [f64; 4]) -> i32 {
    run(|| {
        let value = unsafe { v.as_mut() }?;
        *value = c::convert(src, dst, *value)?;
        Some(())
    })
}
#[unsafe(no_mangle)]
pub extern "C" fn wp_colour_distance(a: u32, b: u32) -> f64 {
    catch_unwind(|| c::distance(c::unpack(a), c::unpack(b))).unwrap_or(0.)
}
#[unsafe(no_mangle)]
pub extern "C" fn wp_colour_mix(a: u32, b: u32, t: f64) -> u32 {
    catch_unwind(|| c::pack(c::mix(c::unpack(a), c::unpack(b), t), 255)).unwrap_or(a)
}
/// # Safety
/// src holds n readable pixels.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_colour_average(src: *const u32, n: usize) -> u32 {
    catch_unwind(|| unsafe { read(src, n) }.map(c::average).unwrap_or(0)).unwrap_or(0)
}
/// # Safety
/// src holds n pixels, out holds capacity separate writable pixels.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_colour_palette(
    src: *const u32,
    n: usize,
    out: *mut u32,
    capacity: usize,
) -> usize {
    catch_unwind(|| {
        if out.is_null() {
            return 0;
        }
        let Some(src) = (unsafe { read(src, n) }) else { return 0 };
        let p = c::palette(src, capacity);
        unsafe { std::ptr::copy_nonoverlapping(p.as_ptr(), out, p.len()) };
        p.len()
    })
    .unwrap_or(0)
}
/// # Safety
/// dst is exclusive for n pixels, reference is readable for count pixels.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_colour_transfer(
    dst: *mut u32,
    n: usize,
    reference: *const u32,
    count: usize,
    strength: f64,
    flags: u32,
) -> i32 {
    run(|| {
        if dst.is_null() || n == 0 || n > c::LIMIT || !(0.0..=1.).contains(&strength) {
            return None;
        }
        let dst = unsafe { std::slice::from_raw_parts_mut(dst, n) };
        c::transfer(dst, unsafe { read(reference, count) }?, strength, flags);
        Some(())
    })
}
/// # Safety
/// src, dark and light each span n pixels and do not overlap.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_colour_shade(
    src: *const u32,
    n: usize,
    width: usize,
    angle: f64,
    steps: usize,
    soft: i32,
    dark: *mut u32,
    light: *mut u32,
) -> i32 {
    run(|| {
        if dark.is_null() || light.is_null() {
            return None;
        }
        let (d, l) = c::shade(unsafe { read(src, n) }?, width, angle, steps, soft != 0)?;
        unsafe {
            std::ptr::copy_nonoverlapping(d.as_ptr(), dark, n);
            std::ptr::copy_nonoverlapping(l.as_ptr(), light, n)
        }
        Some(())
    })
}
/// # Safety
/// src spans n pixels and out spans n separate writable bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_colour_fill(
    src: *const u32,
    n: usize,
    width: usize,
    seed: usize,
    tolerance: u8,
    gap: usize,
    flags: u32,
    out: *mut u8,
) -> i32 {
    run(|| {
        if out.is_null() {
            return None;
        }
        let mask = c::region(
            unsafe { read(src, n) }?,
            width,
            seed,
            Fill {
                tolerance,
                gap,
                darkest: flags & 1 != 0,
                similar: flags & 2 != 0,
                outside: flags & 4 != 0,
            },
        )?;
        unsafe { std::ptr::copy_nonoverlapping(mask.as_ptr(), out, n) }
        Some(())
    })
}

#[test]
fn rejects_bad_dimensions() {
    let mut out = [0; 4];
    let p = [0u32; 4];
    unsafe {
        assert_eq!(wp_colour_fill(p.as_ptr(), 4, 3, 0, 0, 0, 0, out.as_mut_ptr()), 0);
        assert_eq!(wp_colour_fill(p.as_ptr(), 4, 2, 4, 0, 0, 0, out.as_mut_ptr()), 0);
        assert_eq!(wp_colour_fill(p.as_ptr(), 4, 2, 0, 0, 0, 0, out.as_mut_ptr()), 1);
    }
    assert_eq!(out, [255; 4])
}
