//! Layer effects.
//!
//! [`catalog`] lists every effect with its parameters. An effect is one entry
//! in a table plus one function that changes a [`Picture`]. The panels, the
//! menus, the MCP server and the project files read the same table, so adding
//! an effect means adding it in one file here.

pub mod blurs;
pub mod boxblur;
pub mod catalog;
pub mod centre;
pub mod colour;
pub mod detail;
pub mod distort;
pub mod light;
pub mod noise;
pub mod picture;
pub mod stylize;
#[cfg(test)]
mod timing;

pub use catalog::{Fx, Group, ParamKind, ParamSpec, Reach, Values, all, find};
pub use centre::centre_blur;
pub use picture::{Edge, Field, Picture, Plane, View};

/// Applies one effect to a premultiplied picture. False when this library does
/// not draw the effect.
pub fn apply(fx: &Fx, picture: &mut Picture, values: &Values, view: &View) -> bool {
    let Some(run) = fx.apply else { return false };
    if picture.w > 0 && picture.h > 0 {
        run(picture, values, view);
    }
    true
}
