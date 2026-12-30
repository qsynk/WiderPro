//! What the Qt application calls. See `include/widerpro_rs.h`.
//!
//! Nothing here may panic across the border: every call catches a panic and
//! reports an error instead.

use serde_json::{Value, json};
use std::ffi::{CString, c_char};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::sync::LazyLock;
use wp_fx::{Fx, ParamKind, ParamSpec, Picture, Reach, Values, View, find};

#[repr(C)]
pub struct WpFxView {
    pub ppu: f64,
    pub to_pixel: [f64; 6],
    pub frame: f64,
    pub fps: f64,
    pub keep_alpha: i32,
}

impl WpFxView {
    fn view(&self) -> Option<View> {
        let good = |v: f64| v.is_finite();
        (good(self.ppu) && self.ppu > 0.0 && self.to_pixel.iter().all(|&v| good(v))).then(|| View {
            ppu: self.ppu,
            to_pixel: self.to_pixel,
            frame: if good(self.frame) { self.frame } else { 0.0 },
            fps: if good(self.fps) && self.fps > 0.0 { self.fps } else { 24.0 },
            keep_alpha: self.keep_alpha != 0,
        })
    }
}

fn param(p: &ParamSpec) -> Value {
    let mut o = json!({ "key": p.key, "label": p.label });
    let more = match p.kind {
        ParamKind::Number { min, max, decimals, default } => json!({
            "kind": "number", "min": min, "max": max, "decimals": decimals, "default": default }),
        ParamKind::Color(c) => json!({ "kind": "color", "default": c }),
        ParamKind::Flag(b) => json!({ "kind": "flag", "default": b }),
        ParamKind::Choice(names, d) => {
            json!({ "kind": "choice", "choices": names, "default": d })
        }
        ParamKind::Curve => json!({ "kind": "curve" }),
        ParamKind::Layer => json!({ "kind": "layer" }),
        ParamKind::ColorPairs => json!({ "kind": "colorPairs" }),
    };
    if let (Value::Object(o), Value::Object(more)) = (&mut o, more) {
        o.extend(more);
    }
    o
}

fn catalog() -> Value {
    let one = |fx: &&Fx| {
        json!({
            "kind": fx.kind,
            "id": fx.id,
            "name": fx.name,
            "group": fx.group.name(),
            "tip": fx.tip,
            "words": fx.words,
            "here": fx.apply.is_some(),
            "params": fx.params.iter().map(param).collect::<Vec<_>>(),
        })
    };
    json!({
        "groups": wp_fx::Group::ALL.map(|g| g.name()),
        "effects": wp_fx::all().iter().map(one).collect::<Vec<_>>(),
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn wp_fx_catalog() -> *const c_char {
    static TEXT: LazyLock<CString> =
        LazyLock::new(|| CString::new(catalog().to_string()).unwrap_or_default());
    catch_unwind(|| TEXT.as_ptr()).unwrap_or(c"{}".as_ptr())
}

/// # Safety
/// `values` points to `count` numbers, or is null.
unsafe fn slice<'a>(values: *const f64, count: i32) -> &'a [f64] {
    match usize::try_from(count) {
        // SAFETY: promised by the caller.
        Ok(n) if n > 0 && !values.is_null() => unsafe { std::slice::from_raw_parts(values, n) },
        _ => &[],
    }
}

/// # Safety
/// `pixels` points to `width * height` pixels that nobody else uses during the
/// call, `values` to `count` numbers and `view` to one view.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_fx_apply(
    kind: i32,
    pixels: *mut u32,
    width: i32,
    height: i32,
    values: *const f64,
    count: i32,
    view: *const WpFxView,
) -> i32 {
    let run = || {
        // SAFETY: promised by the caller.
        let view = unsafe { view.as_ref() }.and_then(WpFxView::view)?;
        let (w, h) = (usize::try_from(width).ok()?, usize::try_from(height).ok()?);
        let fx = find(i64::from(kind))?;
        if fx.apply.is_none() {
            return Some(0);
        }
        if pixels.is_null() || w == 0 || h == 0 {
            return None;
        }
        // SAFETY: promised by the caller.
        let (px, values) =
            unsafe { (std::slice::from_raw_parts_mut(pixels, w * h), slice(values, count)) };
        // The effects read a copy and write each row once, so this copy is only
        // for the case that one fails halfway.
        let before = px.to_vec();
        let work = AssertUnwindSafe(|| {
            let mut picture = Picture { px: &mut *px, w, h };
            wp_fx::apply(fx, &mut picture, &Values::new(fx, values), &view)
        });
        if catch_unwind(work).is_err() {
            px.copy_from_slice(&before);
            return None;
        }
        Some(1)
    };
    catch_unwind(AssertUnwindSafe(run)).ok().flatten().unwrap_or(-1)
}

/// # Safety
/// `values` points to `count` numbers and `view` to one view.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_fx_reach(
    kind: i32,
    values: *const f64,
    count: i32,
    view: *const WpFxView,
) -> f64 {
    let run = || {
        // SAFETY: promised by the caller.
        let (view, values) = unsafe { (view.as_ref()?.view()?, slice(values, count)) };
        let fx = find(i64::from(kind))?;
        match (fx.reach)(&Values::new(fx, values), &view) {
            Reach::Pixels(r) if r.is_finite() => Some(f64::from(r.max(0.0))),
            _ => None,
        }
    };
    catch_unwind(AssertUnwindSafe(run)).ok().flatten().unwrap_or(-1.0)
}

/// # Safety
/// `values` points to `count` numbers.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_fx_moves(kind: i32, values: *const f64, count: i32) -> i32 {
    let run = || {
        // SAFETY: promised by the caller.
        let values = unsafe { slice(values, count) };
        let fx = find(i64::from(kind))?;
        Some(i32::from((fx.moves)(&Values::new(fx, values))))
    };
    catch_unwind(AssertUnwindSafe(run)).ok().flatten().unwrap_or(1)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CStr;
    use std::ptr::null;

    const VIEW: WpFxView = WpFxView {
        ppu: 1.0,
        to_pixel: [1.0, 0.0, 0.0, 1.0, 8.0, 8.0],
        frame: 0.0,
        fps: 24.0,
        keep_alpha: 0,
    };

    #[test]
    fn the_catalogue_is_readable() {
        // SAFETY: the library returns text that ends with 0.
        let text = unsafe { CStr::from_ptr(wp_fx_catalog()) }.to_str().unwrap();
        let v: Value = serde_json::from_str(text).unwrap();
        assert_eq!(v["effects"].as_array().unwrap().len(), wp_fx::all().len());
        assert_eq!(v["effects"][0]["params"][0]["key"], "radius");
    }

    #[test]
    fn wrong_calls_are_refused() {
        let mut px = vec![0u32; 256];
        // SAFETY: the pointers fit the sizes or are null.
        unsafe {
            let p = px.as_mut_ptr();
            assert_eq!(wp_fx_apply(0, p, 16, 16, null(), 0, &VIEW), 0);
            assert_eq!(wp_fx_apply(27, p, 16, 16, null(), 0, &VIEW), 1);
            assert_eq!(wp_fx_apply(27, p, 16, 16, null(), 0, null()), -1);
            assert_eq!(wp_fx_apply(27, std::ptr::null_mut(), 16, 16, null(), 0, &VIEW), -1);
            assert_eq!(wp_fx_apply(27, p, -16, 16, null(), 0, &VIEW), -1);
            assert_eq!(wp_fx_apply(9999, p, 16, 16, null(), 0, &VIEW), -1);
            let flat = WpFxView { ppu: 0.0, ..VIEW };
            assert_eq!(wp_fx_apply(27, p, 16, 16, null(), 0, &flat), -1);
            assert_eq!(wp_fx_reach(0, null(), 0, &VIEW), 9.0);
            assert_eq!(wp_fx_reach(10, null(), 0, &VIEW), -1.0);
            assert_eq!(wp_fx_moves(0, null(), 0), 0);
        }
    }
}
