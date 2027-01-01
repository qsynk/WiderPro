//! Synchronous borrowed path delivery. No allocations cross the ABI.
use std::ffi::c_void;
use wp_trace::{Options, Point};

type Sink = unsafe extern "C" fn(*mut c_void, u32, u32, *const Point, usize) -> i32;

/// # Safety
/// The caller keeps the option record and pixel buffer valid and immutable
/// until return. The sink must not unwind or keep pointers to the points.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_trace_rgba(
    pixels: *const u8,
    len: usize,
    width: i32,
    height: i32,
    options: *const Options,
    context: *mut c_void,
    sink: Option<Sink>,
) -> i32 {
    let Some(send) = sink else { return -1 };
    if pixels.is_null()
        || options.is_null()
        || width <= 0
        || height <= 0
        || len > 160_000_000
        || i64::from(width) * i64::from(height) != (len / 4) as i64
        || len % 4 != 0
    {
        return -1;
    }
    std::panic::catch_unwind(|| {
        // SAFETY: caller supplies the verified extent and a live options record.
        let (bytes, opt) = unsafe { (std::slice::from_raw_parts(pixels, len), *options) };
        let Some(art) = wp_trace::trace(bytes, width as usize, height as usize, opt) else {
            return -1;
        };
        let emit = |kind, colour, points: &[Point]| {
            // SAFETY: points remain alive for the callback.
            unsafe { send(context, kind, colour, points.as_ptr(), points.len()) != 0 }
        };
        for f in art.fills {
            for (i, ring) in f.rings.iter().enumerate() {
                if !emit(if i == 0 { 2 } else { 3 }, f.colour, ring) {
                    return 0;
                }
            }
        }
        for s in art.strokes {
            if !emit(u32::from(s.closed) + 4 * u32::from(s.corners), s.colour, &s.points) {
                return 0;
            }
        }
        1
    })
    .unwrap_or(-1)
}

#[test]
fn invalid_input_and_cancel() {
    unsafe extern "C" fn stop(_: *mut c_void, _: u32, _: u32, _: *const Point, _: usize) -> i32 {
        0
    }
    let bytes = [0, 0, 0, 255].repeat(12);
    let run = |n| unsafe {
        wp_trace_rgba(
            bytes.as_ptr(),
            n,
            4,
            3,
            &Options::default(),
            std::ptr::null_mut(),
            Some(stop),
        )
    };
    assert_eq!(run(47), -1);
    assert_eq!(run(48), 0);
}
