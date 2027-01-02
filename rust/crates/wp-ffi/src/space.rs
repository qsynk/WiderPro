//! The 3D engine (wp-3d), as C calls.

use crate::project::WpError;
use std::ffi::{CStr, c_char};
use std::panic::{AssertUnwindSafe, catch_unwind};
use wp_3d::Space;
use wp_3d::math::V3;
use wp_3d::model::{Camera, Picture};
use wp_3d::render::{self, Line, View};

/// Bytes owned by the library.
pub struct WpBuf(Vec<u8>);

pub struct WpLines(Vec<Line>);

#[repr(C)]
pub struct WpLine {
    /// x, y pairs.
    pub points: *const f32,
    pub widths: *const f32,
    pub count: u32,
    pub kind: i32,
    pub object: u32,
}

#[repr(C)]
pub struct WpSpaceView {
    pub width: i32,
    pub height: i32,
    pub flags: u32,
    pub own_camera: i32,
    pub eye: [f64; 3],
    pub target: [f64; 3],
    pub lens: f64,
    pub ortho: f64,
    pub shift_x: f64,
    pub shift_y: f64,
    pub roll: f64,
    pub line_scale: f64,
}

#[repr(C)]
pub struct WpSpaceImages {
    pub color: *mut u32,
    pub flat: *mut u32,
    pub shade: *mut u32,
    pub shadow: *mut u32,
    pub lines: *mut u32,
    pub normals: *mut u32,
    pub ids: *mut u32,
    pub ao: *mut u32,
    pub depth: *mut f32,
}

#[repr(C)]
pub struct WpHit {
    pub object: u32,
    pub face: u32,
    pub vertex: u32,
    pub edge_a: u32,
    pub edge_b: u32,
    pub bone: i32,
    pub bone_object: u32,
    pub point: [f64; 3],
    pub normal: [f64; 3],
    pub uv: [f64; 2],
    pub distance: f64,
}

fn report(error: *mut WpError, text: &str) {
    // SAFETY: null or a WpError of the caller.
    let Some(error) = (unsafe { error.as_mut() }) else { return };
    error.code = 6;
    let mut n = text.len().min(error.text.len() - 1);
    while !text.is_char_boundary(n) {
        n -= 1;
    }
    error.text[..n].copy_from_slice(&text.as_bytes()[..n]);
    error.text[n] = 0;
}

/// Runs `work`; a failure or a panic gives `failed` and a text.
fn guard<T>(error: *mut WpError, failed: T, work: impl FnOnce() -> Result<T, String>) -> T {
    catch_unwind(AssertUnwindSafe(work))
        .unwrap_or_else(|_| Err("the 3D engine failed inside".into()))
        .unwrap_or_else(|e| {
            report(error, &e);
            failed
        })
}

/// # Safety
/// `text` is null or a UTF-8 string that ends with 0.
unsafe fn text<'a>(text: *const c_char) -> Result<&'a str, String> {
    if text.is_null() {
        return Ok("");
    }
    // SAFETY: promised by the caller.
    unsafe { CStr::from_ptr(text) }.to_str().map_err(|_| "the text is not UTF-8".into())
}

/// # Safety
/// `data` holds `len` bytes, or is null with `len` 0.
unsafe fn bytes<'a>(data: *const u8, len: u64) -> Result<&'a [u8], String> {
    let n = usize::try_from(len).map_err(|_| "wrong length")?;
    match n {
        0 => Ok(&[]),
        _ if data.is_null() => Err("no data".into()),
        // SAFETY: promised by the caller.
        _ => Ok(unsafe { std::slice::from_raw_parts(data, n) }),
    }
}

/// # Safety
/// `space` is null or one from this library that is still alive.
unsafe fn get<'a>(space: *const Space) -> Result<&'a Space, String> {
    // SAFETY: promised by the caller.
    unsafe { space.as_ref() }.ok_or("there is no space".into())
}

/// # Safety
/// As `get`, and nobody else uses it during the call.
unsafe fn get_mut<'a>(space: *mut Space) -> Result<&'a mut Space, String> {
    // SAFETY: promised by the caller.
    unsafe { space.as_mut() }.ok_or("there is no space".into())
}

fn view(v: &WpSpaceView) -> Result<View, String> {
    let size = |n: i32| usize::try_from(n).map_err(|_| "the picture size is out of range");
    let mut out = View::new(size(v.width)?, size(v.height)?);
    out.flags = v.flags;
    out.line_scale =
        if v.line_scale.is_finite() && v.line_scale > 0.0 { v.line_scale } else { 1.0 };
    if v.own_camera != 0 {
        let all = [v.lens, v.ortho, v.shift_x, v.shift_y, v.roll];
        if all.iter().chain(&v.eye).chain(&v.target).any(|x| !x.is_finite()) {
            return Err("the camera has no numbers".into());
        }
        out.camera = Some(Camera {
            eye: v.eye,
            target: v.target,
            roll: v.roll,
            lens: v.lens.clamp(1.0, 2000.0),
            ortho: v.ortho.max(0.0),
            shift: [v.shift_x, v.shift_y],
            upright: false,
        });
    }
    out.check()?;
    Ok(out)
}

/// The space and view a call works on, with animated values set.
///
/// # Safety
/// The pointers are as the header says.
unsafe fn scene<'a>(
    space: *const Space,
    v: *const WpSpaceView,
    values: *const c_char,
) -> Result<(std::borrow::Cow<'a, Space>, View), String> {
    // SAFETY: promised by the caller.
    let (space, v, values) =
        unsafe { (get(space)?, v.as_ref().ok_or("there is no view")?, text(values)?) };
    let space = if values.is_empty() {
        std::borrow::Cow::Borrowed(space)
    } else {
        std::borrow::Cow::Owned(wp_3d::ops::with_values(space, values))
    };
    Ok((space, view(v)?))
}

#[unsafe(no_mangle)]
pub extern "C" fn wp_space_new() -> *mut Space {
    catch_unwind(|| Box::into_raw(Box::new(Space::new()))).unwrap_or(std::ptr::null_mut())
}

/// # Safety
/// `space` is a live space or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_clone(space: *const Space) -> *mut Space {
    // SAFETY: promised by the caller.
    guard(std::ptr::null_mut(), std::ptr::null_mut(), || unsafe {
        Ok(Box::into_raw(Box::new(get(space)?.clone())))
    })
}

/// # Safety
/// `space` came from this library and is not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_free(space: *mut Space) {
    if !space.is_null() {
        // SAFETY: promised by the caller.
        drop(unsafe { Box::from_raw(space) });
    }
}

/// # Safety
/// See the header.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_apply(
    space: *mut Space,
    script: *const c_char,
    error: *mut WpError,
) -> i32 {
    guard(error, 0, || {
        // SAFETY: promised by the caller.
        let (space, script) = unsafe { (get_mut(space)?, text(script)?) };
        wp_3d::apply(space, script)?;
        Ok(1)
    })
}

/// # Safety
/// `space` is a live space or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_revision(space: *const Space) -> u64 {
    // SAFETY: promised by the caller.
    unsafe { get(space) }.map_or(0, |s| s.revision)
}

/// Whether any clip runs with the timeline: its pictures then need the line
/// `frame N` among their values.
///
/// # Safety
/// `space` is a live space or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_runs(space: *const Space) -> i32 {
    // SAFETY: promised by the caller.
    let space = unsafe { get(space) };
    i32::from(space.is_ok_and(|s| {
        s.state.objects.values().any(|o| o.playing.as_ref().is_some_and(|p| p.run.is_some()))
    }))
}

/// # Safety
/// `space` is a live space or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_hash(space: *const Space) -> u64 {
    // SAFETY: promised by the caller.
    guard(std::ptr::null_mut(), 0, || Ok(unsafe { get(space) }?.hash()))
}

fn buf(data: Vec<u8>) -> *mut WpBuf {
    Box::into_raw(Box::new(WpBuf(data)))
}

/// # Safety
/// `b` is a live buffer or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_buf_data(b: *const WpBuf) -> *const u8 {
    // SAFETY: promised by the caller.
    unsafe { b.as_ref() }.map_or(std::ptr::null(), |b| b.0.as_ptr())
}

/// # Safety
/// `b` is a live buffer or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_buf_len(b: *const WpBuf) -> u64 {
    // SAFETY: promised by the caller.
    unsafe { b.as_ref() }.map_or(0, |b| b.0.len() as u64)
}

/// # Safety
/// `b` came from this library and is not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_buf_free(b: *mut WpBuf) {
    if !b.is_null() {
        // SAFETY: promised by the caller.
        drop(unsafe { Box::from_raw(b) });
    }
}

/// # Safety
/// See the header.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_query(
    space: *const Space,
    what: *const c_char,
    error: *mut WpError,
) -> *mut WpBuf {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let (space, what) = unsafe { (get(space)?, text(what)?) };
        Ok(buf(wp_3d::query::query(space, what)?.into_bytes()))
    })
}

/// # Safety
/// Every picture that is not null holds width times height entries.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_render(
    space: *const Space,
    v: *const WpSpaceView,
    values: *const c_char,
    out: *const WpSpaceImages,
    error: *mut WpError,
) -> i32 {
    guard(error, 0, || {
        // SAFETY: promised by the caller.
        let (space, view) = unsafe { scene(space, v, values)? };
        // SAFETY: promised by the caller.
        let out = unsafe { out.as_ref() }.ok_or("there is nowhere to draw")?;
        let mut want = 0;
        for (p, flag) in [
            (out.color, render::COLOR),
            (out.flat, render::FLAT),
            (out.shade, render::SHADE),
            (out.shadow, render::SHADOW),
            (out.lines, render::LINES),
            (out.normals, render::NORMAL),
            (out.ids, render::ID),
            (out.ao, render::AO),
        ] {
            if !p.is_null() {
                want |= flag;
            }
        }
        if !out.depth.is_null() {
            want |= render::DEPTH;
        }
        let frame = render::render(&space, &view, want)?;
        let n = view.width * view.height;
        for (p, data) in [
            (out.color, &frame.color),
            (out.flat, &frame.flat),
            (out.shade, &frame.shade),
            (out.shadow, &frame.shadow),
            (out.lines, &frame.lines),
            (out.normals, &frame.normal),
            (out.ids, &frame.id),
            (out.ao, &frame.ao),
        ] {
            if !p.is_null() && data.len() == n {
                // SAFETY: promised by the caller.
                unsafe { std::slice::from_raw_parts_mut(p, n) }.copy_from_slice(data);
            }
        }
        if !out.depth.is_null() && frame.depth.len() == n {
            // SAFETY: promised by the caller.
            unsafe { std::slice::from_raw_parts_mut(out.depth, n) }.copy_from_slice(&frame.depth);
        }
        Ok(1)
    })
}

/// # Safety
/// See the header.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_lines(
    space: *const Space,
    v: *const WpSpaceView,
    values: *const c_char,
    error: *mut WpError,
) -> *mut WpLines {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let (space, view) = unsafe { scene(space, v, values)? };
        let frame = render::render(&space, &view, render::LINES)?;
        Ok(Box::into_raw(Box::new(WpLines(frame.paths))))
    })
}

/// # Safety
/// See the header.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_overlay(
    space: *const Space,
    v: *const WpSpaceView,
    values: *const c_char,
    object: u32,
    error: *mut WpError,
) -> *mut WpLines {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let (space, view) = unsafe { scene(space, v, values)? };
        Ok(Box::into_raw(Box::new(WpLines(wp_3d::pick::overlay(&space, &view, object)?))))
    })
}

/// # Safety
/// `lines` is live or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_lines_count(lines: *const WpLines) -> u32 {
    // SAFETY: promised by the caller.
    unsafe { lines.as_ref() }.map_or(0, |l| l.0.len() as u32)
}

/// # Safety
/// `lines` is live, `out` points to one WpLine.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_lines_get(lines: *const WpLines, index: u32, out: *mut WpLine) -> i32 {
    // SAFETY: promised by the caller.
    let (Some(lines), Some(out)) = (unsafe { (lines.as_ref(), out.as_mut()) }) else { return 0 };
    let Some(line) = lines.0.get(index as usize) else { return 0 };
    *out = WpLine {
        points: line.points.as_flattened().as_ptr(),
        widths: line.widths.as_ptr(),
        count: line.points.len() as u32,
        kind: i32::from(line.kind),
        object: line.object,
    };
    1
}

/// # Safety
/// `lines` came from this library and is not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_lines_free(lines: *mut WpLines) {
    if !lines.is_null() {
        // SAFETY: promised by the caller.
        drop(unsafe { Box::from_raw(lines) });
    }
}

/// # Safety
/// See the header.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_pick(
    space: *const Space,
    v: *const WpSpaceView,
    values: *const c_char,
    x: f64,
    y: f64,
    out: *mut WpHit,
    error: *mut WpError,
) -> i32 {
    guard(error, 0, || {
        // SAFETY: promised by the caller.
        let (space, view) = unsafe { scene(space, v, values)? };
        // SAFETY: promised by the caller.
        let out = unsafe { out.as_mut() }.ok_or("there is nowhere to answer")?;
        let h = wp_3d::pick::pick(&space, &view, x, y)?;
        *out = WpHit {
            object: h.object,
            face: h.face,
            vertex: h.vertex,
            edge_a: h.edge[0],
            edge_b: h.edge[1],
            bone: h.bone,
            bone_object: h.bone_object,
            point: h.point,
            normal: h.normal,
            uv: h.uv,
            distance: h.distance,
        };
        Ok(1)
    })
}

/// # Safety
/// `from` and `dir` hold room for 3 numbers each.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_ray(
    space: *const Space,
    v: *const WpSpaceView,
    values: *const c_char,
    x: f64,
    y: f64,
    from: *mut f64,
    dir: *mut f64,
) -> i32 {
    guard(std::ptr::null_mut(), 0, || {
        // SAFETY: promised by the caller.
        let (space, view) = unsafe { scene(space, v, values)? };
        if from.is_null() || dir.is_null() {
            return Ok(0);
        }
        let (a, d) = view.lens(&space).ray(x, y);
        // SAFETY: promised by the caller.
        unsafe {
            *from.cast::<V3>() = a;
            *dir.cast::<V3>() = d;
        }
        Ok(1)
    })
}

/// # Safety
/// `point` holds 3 numbers, `out` room for 3.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_project(
    space: *const Space,
    v: *const WpSpaceView,
    values: *const c_char,
    point: *const f64,
    out: *mut f64,
) -> i32 {
    guard(std::ptr::null_mut(), 0, || {
        // SAFETY: promised by the caller.
        let (space, view) = unsafe { scene(space, v, values)? };
        if point.is_null() || out.is_null() {
            return Ok(0);
        }
        // SAFETY: promised by the caller.
        let p: V3 = unsafe { *point.cast::<V3>() };
        let Some((at, depth)) = wp_3d::pick::project(&space, &view, p) else { return Ok(0) };
        // SAFETY: promised by the caller.
        unsafe { *out.cast::<V3>() = [at[0], at[1], depth] };
        Ok(1)
    })
}

/// # Safety
/// `pixels` holds `width * height` entries.
unsafe fn picture(pixels: *const u32, width: i32, height: i32) -> Result<Picture, String> {
    let side = |n: i32| {
        u32::try_from(n)
            .ok()
            .filter(|&n| n > 0 && n <= wp_3d::model::MAX_PICTURE_SIDE)
            .ok_or("the picture is too large")
    };
    let (w, h) = (side(width)?, side(height)?);
    if pixels.is_null() {
        return Err("there is no picture".into());
    }
    // SAFETY: promised by the caller.
    let px = unsafe { std::slice::from_raw_parts(pixels, w as usize * h as usize) }.to_vec();
    Ok(Picture { w, h, px })
}

/// # Safety
/// See the header.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_picture_set(
    space: *mut Space,
    id: u32,
    pixels: *const u32,
    width: i32,
    height: i32,
    error: *mut WpError,
) -> u32 {
    guard(error, 0, || {
        // SAFETY: promised by the caller.
        let (space, picture) = unsafe { (get_mut(space)?, picture(pixels, width, height)?) };
        let id = if id == 0 {
            if space.pictures.len() >= 1000 {
                return Err("too many pictures".into());
            }
            space.new_id()
        } else if space.pictures.contains_key(&id) {
            id
        } else {
            return Err(format!("there is no picture {id}"));
        };
        space.pictures.insert(id, picture.into());
        space.touch();
        Ok(id)
    })
}

/// Paints a picture laid over the view onto the textures of what shows under
/// it (`side`: size of a new texture). The number of objects painted, or -1.
///
/// # Safety
/// `space` is a live space held by nobody else, `v` a view and `pixels`
/// holds `v.width * v.height` premultiplied colours.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_paint_onto(
    space: *mut Space,
    v: *const WpSpaceView,
    pixels: *const u32,
    side: u32,
    error: *mut WpError,
) -> i32 {
    guard(error, -1, || {
        // SAFETY: promised by the caller.
        let (space, v) = unsafe { (get_mut(space)?, v.as_ref().ok_or("there is no view")?) };
        let view = view(v)?;
        if pixels.is_null() {
            return Err("there is no painting".into());
        }
        // SAFETY: promised by the caller.
        let paint = unsafe { std::slice::from_raw_parts(pixels, view.width * view.height) };
        Ok(wp_3d::project::paint_onto(space, &view, paint, side)? as i32)
    })
}

/// # Safety
/// `width` and `height` point to one number each.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_picture(
    space: *const Space,
    id: u32,
    width: *mut i32,
    height: *mut i32,
) -> *const u32 {
    // SAFETY: promised by the caller.
    let (space, width, height) = unsafe { (get(space), width.as_mut(), height.as_mut()) };
    let (Ok(space), Some(width), Some(height)) = (space, width, height) else {
        return std::ptr::null();
    };
    let Some(p) = space.pictures.get(&id) else { return std::ptr::null() };
    (*width, *height) = (p.w as i32, p.h as i32);
    p.px.as_ptr()
}

/// # Safety
/// `space` is a live space.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_save(space: *const Space, error: *mut WpError) -> *mut WpBuf {
    // SAFETY: promised by the caller.
    guard(error, std::ptr::null_mut(), || Ok(buf(wp_3d::save::save(unsafe { get(space)? }))))
}

/// # Safety
/// `data` holds `len` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_load(
    data: *const u8,
    len: u64,
    error: *mut WpError,
) -> *mut Space {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let space = wp_3d::save::load(unsafe { bytes(data, len)? })?;
        Ok(Box::into_raw(Box::new(space)))
    })
}

/// # Safety
/// `space` is a live space.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_state(space: *const Space, error: *mut WpError) -> *mut WpBuf {
    // SAFETY: promised by the caller.
    guard(error, std::ptr::null_mut(), || Ok(buf(wp_3d::save::state(unsafe { get(space)? }))))
}

/// The names of the parts, as 8 bytes each (little endian).
///
/// # Safety
/// `space` is a live space.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_part_names(
    space: *const Space,
    error: *mut WpError,
) -> *mut WpBuf {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let names = wp_3d::save::part_names(unsafe { get(space)? });
        Ok(buf(names.iter().flat_map(|n| n.to_le_bytes()).collect()))
    })
}

/// # Safety
/// `space` is a live space.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_part(
    space: *const Space,
    index: u32,
    error: *mut WpError,
) -> *mut WpBuf {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let part = wp_3d::save::part(unsafe { get(space)? }, index as usize);
        Ok(buf(part.ok_or("there is no such part")?.data))
    })
}

#[repr(C)]
pub struct WpSlice {
    pub data: *const u8,
    pub len: u64,
}

/// # Safety
/// `state` holds `len` bytes, `parts` `count` slices of live bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_load_parts(
    state: *const u8,
    len: u64,
    parts: *const WpSlice,
    count: u32,
    error: *mut WpError,
) -> *mut Space {
    guard(error, std::ptr::null_mut(), || {
        if count > 100_000 || (count > 0 && parts.is_null()) {
            return Err("wrong parts".into());
        }
        let list: &[WpSlice] = match count {
            0 => &[],
            // SAFETY: promised by the caller.
            _ => unsafe { std::slice::from_raw_parts(parts, count as usize) },
        };
        let parts = list
            .iter()
            // SAFETY: promised by the caller.
            .map(|s| unsafe { bytes(s.data, s.len) })
            .collect::<Result<Vec<_>, _>>()?;
        // SAFETY: promised by the caller.
        let space = wp_3d::save::load_parts(unsafe { bytes(state, len)? }, &parts)?;
        Ok(Box::into_raw(Box::new(space)))
    })
}

pub type WpProgressFn = Option<unsafe extern "C" fn(user: *mut std::ffi::c_void, done: f64) -> i32>;

/// # Safety
/// See the header.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_import(
    space: *mut Space,
    path: *const c_char,
    options: *const c_char,
    progress: WpProgressFn,
    user: *mut std::ffi::c_void,
    error: *mut WpError,
) -> *mut WpBuf {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let (space, path, options) = unsafe { (get_mut(space)?, text(path)?, text(options)?) };
        let mut tell = |done: f64| {
            // SAFETY: the caller's function with the caller's pointer.
            progress.is_none_or(|f| unsafe { f(user, done) } != 0)
        };
        let report = wp_3d::io::import(space, std::path::Path::new(path), options, &mut tell)?;
        Ok(buf(serde_json::to_vec(&report).map_err(|e| e.to_string())?))
    })
}

/// # Safety
/// See the header.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_space_export(
    space: *const Space,
    path: *const c_char,
    options: *const c_char,
    error: *mut WpError,
) -> *mut WpBuf {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let (space, path, options) = unsafe { (get(space)?, text(path)?, text(options)?) };
        let report = wp_3d::io::export(space, std::path::Path::new(path), options)?;
        Ok(buf(serde_json::to_vec(&report).map_err(|e| e.to_string())?))
    })
}
