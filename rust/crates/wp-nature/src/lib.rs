//! Rain, fire, smoke and water as drawn animation: flat shapes in a few tones.
//!
//! Without state: the shapes of any frame are worked out from the parameters,
//! a seed and the time alone, with `libm` functions, so that they are the same
//! on every computer and in any order.

mod blobs;
mod falling;
mod fire;
mod noise;
mod water;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    Drizzle,
    Rain,
    Storm,
    RainGround,
    Snow,
    Blizzard,
    Torch,
    Campfire,
    Blaze,
    Chimney,
    Steam,
    Dust,
    Ripples,
    Sea,
    Waterfall,
    Puddle,
}

pub const KINDS: [Kind; 16] = [
    Kind::Drizzle,
    Kind::Rain,
    Kind::Storm,
    Kind::RainGround,
    Kind::Snow,
    Kind::Blizzard,
    Kind::Torch,
    Kind::Campfire,
    Kind::Blaze,
    Kind::Chimney,
    Kind::Steam,
    Kind::Dust,
    Kind::Ripples,
    Kind::Sea,
    Kind::Waterfall,
    Kind::Puddle,
];

#[derive(Clone, Copy, Debug)]
pub struct Params {
    /// The picture, in pixels.
    pub width: f64,
    pub height: f64,
    /// 1: as it comes.
    pub amount: f64,
    pub size: f64,
    pub speed: f64,
    /// -1 (to the left) to 1.
    pub wind: f64,
    /// 0..1 of the picture: where the ground, the base or the water lies, as far
    /// from the top.
    pub ground: f64,
    /// 2 to 4.
    pub tones: u32,
    pub seed: u32,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Shape {
    /// 0: the outer or far tone, then nearer and lighter.
    pub tone: u8,
    /// Filled shapes that may have an outline drawn round them.
    pub outline: bool,
    /// 0: filled; else a line of this width.
    pub width: f32,
    /// Of 0..1.
    pub alpha: f32,
    pub points: Vec<[f32; 2]>,
}

impl Shape {
    pub(crate) fn fill(tone: u8, alpha: f32, points: Vec<[f32; 2]>) -> Shape {
        Shape { tone, outline: false, width: 0.0, alpha, points }
    }
    pub(crate) fn line(tone: u8, alpha: f32, width: f32, points: Vec<[f32; 2]>) -> Shape {
        Shape { tone, outline: false, width, alpha, points }
    }
}

pub fn shapes(kind: Kind, p: &Params, time: f64) -> Vec<Shape> {
    let p = Params {
        width: p.width.clamp(1.0, 16384.0),
        height: p.height.clamp(1.0, 16384.0),
        amount: p.amount.clamp(0.0, 8.0),
        size: p.size.clamp(0.05, 8.0),
        speed: p.speed.clamp(0.0, 8.0),
        wind: p.wind.clamp(-2.0, 2.0),
        ground: p.ground.clamp(0.0, 1.0),
        tones: p.tones.clamp(2, 4),
        seed: p.seed,
    };
    let t = time.clamp(-1e6, 1e6);
    let mut out = Vec::new();
    match kind {
        Kind::Drizzle | Kind::Rain | Kind::Storm | Kind::RainGround => {
            falling::rain(kind, &p, t, &mut out)
        }
        Kind::Snow | Kind::Blizzard => falling::snow(kind, &p, t, &mut out),
        Kind::Torch | Kind::Campfire | Kind::Blaze => fire::fire(kind, &p, t, &mut out),
        Kind::Chimney | Kind::Steam | Kind::Dust => blobs::clouds(kind, &p, t, &mut out),
        Kind::Ripples | Kind::Sea | Kind::Waterfall | Kind::Puddle => {
            water::water(kind, &p, t, &mut out)
        }
    }
    out
}
