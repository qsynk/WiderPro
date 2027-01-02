//! The 3D engine of the program: meshes, operations on them given as text,
//! figures with bones, a renderer on the processor, and model files.
//! See docs/3D.md.

// Meshes are arrays that point into each other: counting loops say so best.
#![allow(clippy::needless_range_loop)]

pub mod args;
pub mod csg;
pub mod decimate;
pub mod edit;
pub mod eval;
pub mod hash;
pub mod io;
pub mod mannequin;
pub mod math;
pub mod mesh;
pub mod model;
pub mod modify;
pub mod ops;
pub mod pick;
pub mod poly;
pub mod prim;
pub mod project;
pub mod query;
pub mod render;
pub mod retarget;
pub mod rig;
pub mod save;
pub mod sculpt;
pub mod subdiv;
pub mod uv;

pub use model::Space;
pub use ops::apply;
