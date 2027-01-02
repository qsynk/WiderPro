//! Calls borrow the buffers just for one operation.
use crate::project::guard;
use std::{ffi::c_void, io, ptr, slice};
use wp_rig::{mesh::*, *};

fn run(f: impl FnOnce() -> Option<()>) -> i32 {
    guard(ptr::null_mut(), 0, || f().map(|()| 1).ok_or_else(|| io::Error::other("Invalid rig")))
}
unsafe fn read<'a, T>(p: *const T, n: usize) -> Option<&'a [T]> {
    if p.is_null() {
        return None;
    }
    Some(unsafe { slice::from_raw_parts(p, n) })
}
unsafe fn write<'a, T>(p: *mut T, n: usize) -> Option<&'a mut [T]> {
    if p.is_null() {
        return None;
    }
    Some(unsafe { slice::from_raw_parts_mut(p, n) })
}
fn count(n: i32) -> Option<usize> {
    (1..=512).contains(&n).then_some(n as usize)
}

/// # Safety
/// Bones and poses have n disjoint elements. Optional pin is readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_rig_pose(
    b: *mut Bone,
    n: i32,
    p: *const Pin,
    frame: i32,
    dst: *mut Pose,
) -> i32 {
    run(|| unsafe {
        let b = write(b, count(n)?)?;
        let result = if let Some(pin) = p.as_ref() { reach(b, *pin, frame)? } else { pose(b)? };
        write(dst, b.len())?.copy_from_slice(&result);
        Some(())
    })
}
/// # Safety
/// Bone and output point to separate live values.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_rig_step(
    b: *const Bone,
    goal: Pose,
    previous: Point,
    current: Point,
    s: Spring,
    dt: f64,
    turn: *mut f64,
) -> i32 {
    run(|| unsafe {
        *turn.as_mut()? = step(b.as_ref()?, goal, previous, current, s, dt)?;
        Some(())
    })
}
/// # Safety
/// n bones, one byte and one writable weight per vertex, no aliasing.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_rig_bind(
    b: *const Bone,
    n: i32,
    g: Grid,
    mask: *const u8,
    out: *mut Weights,
) -> i32 {
    run(|| unsafe {
        let size = g.count()?;
        let weights = bind(read(b, count(n)?)?, g, read(mask, size)?)?;
        write(out, size)?.copy_from_slice(&weights);
        Some(())
    })
}
/// # Safety
/// n bones and poses and grid-sized weights and output. Output must not overlap inputs.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_rig_grid(
    b: *const Bone,
    poses: *const Pose,
    n: i32,
    g: Grid,
    w: *const Weights,
    out: *mut Point,
) -> i32 {
    run(|| unsafe {
        let bones = read(b, count(n)?)?;
        if !valid(bones) {
            return None;
        }
        let poses = read(poses, bones.len())?;
        let size = g.count()?;
        let weights = read(w, size)?;
        for (i, p) in write(out, size)?.iter_mut().enumerate() {
            *p = deform(bones, poses, g.point(i), weights[i])?;
            if !p.valid() {
                return None;
            }
        }
        Some(())
    })
}
/// # Safety
/// Buffers contain tightly packed RGBA with the specified dimensions and depth.
/// Nodes has one point per grid vertex. Output is exclusive and suitably aligned.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_rig_warp(
    src: *const c_void,
    input: Raster,
    dst: *mut c_void,
    output: Raster,
    bits: i32,
    g: Grid,
    nodes: *const Point,
) -> i32 {
    run(|| unsafe {
        let nodes = read(nodes, g.count()?)?;
        let a = input.size()?;
        let b = output.size()?;
        match bits {
            32 => warp_pixels::<u8, true>(
                read(src.cast(), a)?,
                input,
                write(dst.cast(), b)?,
                output,
                g,
                nodes,
            ),
            64 => warp_pixels::<u16, true>(
                read(src.cast(), a)?,
                input,
                write(dst.cast(), b)?,
                output,
                g,
                nodes,
            ),
            8 => warp::<u8>(read(src.cast(), a)?, input, write(dst.cast(), b)?, output, g, nodes),
            16 => warp::<u16>(read(src.cast(), a)?, input, write(dst.cast(), b)?, output, g, nodes),
            _ => None,
        }
    })
}
#[test]
fn bad_rig() {
    unsafe {
        assert_eq!(wp_rig_pose(ptr::null_mut(), -1, ptr::null(), 0, ptr::null_mut()), 0);
        assert_eq!(wp_rig_pose(ptr::null_mut(), 1, ptr::null(), 0, ptr::null_mut()), 0);
    }
}
