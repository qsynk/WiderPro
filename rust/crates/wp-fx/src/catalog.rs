//! The list of all layer effects.

use crate::picture::{Picture, View};
use crate::{blurs, colour, detail, distort, light, stylize};

/// What a parameter holds, with its default.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum ParamKind {
    Number {
        min: f64,
        max: f64,
        decimals: u8,
        default: f64,
    },
    /// `0xAARRGGBB`, not premultiplied.
    Color(u32),
    Flag(bool),
    /// One of several names, saved as its index.
    Choice(&'static [&'static str], i32),
    /// `[x, y]` points in 0..1.
    Curve,
    /// The uid of another layer, or nothing.
    Layer,
    /// Pairs of colours: from, to.
    ColorPairs,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct ParamSpec {
    pub key: &'static str,
    pub label: &'static str,
    pub kind: ParamKind,
}

pub const fn num(
    key: &'static str,
    label: &'static str,
    min: f64,
    max: f64,
    decimals: u8,
    default: f64,
) -> ParamSpec {
    ParamSpec { key, label, kind: ParamKind::Number { min, max, decimals, default } }
}
pub const fn col(key: &'static str, label: &'static str, argb: u32) -> ParamSpec {
    ParamSpec { key, label, kind: ParamKind::Color(argb) }
}
pub const fn flag(key: &'static str, label: &'static str, on: bool) -> ParamSpec {
    ParamSpec { key, label, kind: ParamKind::Flag(on) }
}
pub const fn choice(
    key: &'static str,
    label: &'static str,
    names: &'static [&'static str],
    default: i32,
) -> ParamSpec {
    ParamSpec { key, label, kind: ParamKind::Choice(names, default) }
}
const fn other(key: &'static str, label: &'static str, kind: ParamKind) -> ParamSpec {
    ParamSpec { key, label, kind }
}

pub const WHITE: u32 = 0xffff_ffff;
pub const BLACK: u32 = 0xff00_0000;
/// Stage positions. The application shows handles on the canvas for
/// `centerX`/`centerY`.
pub const CX: ParamSpec = num("centerX", "Centre X", -4000., 4000., 0, 0.);
pub const CY: ParamSpec = num("centerY", "Centre Y", -4000., 4000., 0, 0.);
pub const SEED: ParamSpec = num("seed", "Seed", 0., 9999., 0, 1.);

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Group {
    Blur,
    Detail,
    Distort,
    Stylize,
    Light,
    Colour,
    Film,
}

impl Group {
    pub const ALL: [Group; 7] = [
        Group::Blur,
        Group::Detail,
        Group::Distort,
        Group::Stylize,
        Group::Light,
        Group::Colour,
        Group::Film,
    ];
    pub fn name(self) -> &'static str {
        match self {
            Group::Blur => "Blur",
            Group::Detail => "Sharpen and Noise",
            Group::Distort => "Distort",
            Group::Stylize => "Stylize",
            Group::Light => "Light and Shadow",
            Group::Colour => "Colour",
            Group::Film => "Film and Texture",
        }
    }
}

/// How far an effect carries colour away from the art.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Reach {
    /// At most this many pixels. Clear pixels further away stay clear, and art
    /// further away does not matter. The application then works on that part of
    /// the picture only.
    Pixels(f32),
    /// Anywhere, or the result depends on the size of the complete picture.
    Everywhere,
}

pub struct Fx {
    /// The number in project files. Never reuse or change one.
    pub kind: u16,
    /// The name for commands and scripts.
    pub id: &'static str,
    pub name: &'static str,
    pub group: Group,
    /// One sentence for the user.
    pub tip: &'static str,
    /// More words that find it in a search.
    pub words: &'static str,
    pub params: &'static [ParamSpec],
    pub reach: fn(&Values, &View) -> Reach,
    /// True when the result changes from frame to frame without keyframes.
    pub moves: fn(&Values) -> bool,
    /// None: drawn by the application.
    pub apply: Option<fn(&mut Picture, &Values, &View)>,
}

/// The parameters of one use of an effect, limited to their ranges.
pub struct Values<'a> {
    specs: &'static [ParamSpec],
    values: &'a [f64],
}

impl<'a> Values<'a> {
    /// `values` in the order of the parameters. Colours are their `0xAARRGGBB`
    /// number. A missing value has its default.
    pub fn new(fx: &'static Fx, values: &'a [f64]) -> Values<'a> {
        Values { specs: fx.params, values }
    }

    fn get(&self, key: &str) -> (&'static ParamSpec, Option<f64>) {
        let i = self.specs.iter().position(|s| s.key == key);
        let i = i.unwrap_or_else(|| panic!("no parameter {key}"));
        (&self.specs[i], self.values.get(i).copied().filter(|v| v.is_finite()))
    }

    pub fn num(&self, key: &str) -> f64 {
        let (spec, v) = self.get(key);
        match spec.kind {
            ParamKind::Number { min, max, default, .. } => v.unwrap_or(default).clamp(min, max),
            _ => panic!("{key} is not a number"),
        }
    }
    pub fn f(&self, key: &str) -> f32 {
        self.num(key) as f32
    }
    pub fn flag(&self, key: &str) -> bool {
        let (spec, v) = self.get(key);
        match spec.kind {
            ParamKind::Flag(d) => v.map_or(d, |v| v != 0.0),
            _ => panic!("{key} is not a flag"),
        }
    }
    pub fn choice(&self, key: &str) -> usize {
        let (spec, v) = self.get(key);
        match spec.kind {
            ParamKind::Choice(names, d) => {
                v.unwrap_or(f64::from(d)).clamp(0.0, (names.len() - 1) as f64) as usize
            }
            _ => panic!("{key} is not a choice"),
        }
    }
    /// Straight red, green, blue, alpha in 0..1.
    pub fn color(&self, key: &str) -> [f32; 4] {
        let (spec, v) = self.get(key);
        let ParamKind::Color(d) = spec.kind else { panic!("{key} is not a colour") };
        let c = v.map_or(d, |v| v.clamp(0.0, f64::from(u32::MAX)) as u32);
        [c >> 16, c >> 8, c, c >> 24].map(|v| (v & 255) as f32 / 255.0)
    }
    pub fn seed(&self) -> u32 {
        self.num("seed") as u32
    }
}

// ---- Effects -------------------------------------------------------------------

/// Every effect, in the order of its number.
pub fn all() -> &'static [&'static Fx] {
    static ALL: std::sync::LazyLock<Vec<&'static Fx>> = std::sync::LazyLock::new(|| {
        let tables: [&'static [Fx]; 7] = [
            APPLICATION,
            blurs::EFFECTS,
            detail::EFFECTS,
            distort::EFFECTS,
            stylize::EFFECTS,
            light::EFFECTS,
            colour::EFFECTS,
        ];
        let mut v: Vec<&'static Fx> = tables.into_iter().flatten().collect();
        v.sort_by_key(|f| f.kind);
        v
    });
    &ALL
}

pub fn find(kind: i64) -> Option<&'static Fx> {
    let kind = u16::try_from(kind).ok()?;
    let i = all().binary_search_by_key(&kind, |f| f.kind).ok()?;
    Some(all()[i])
}

pub fn never(_: &Values) -> bool {
    false
}
pub fn on_the_spot(_: &Values, _: &View) -> Reach {
    Reach::Pixels(0.0)
}
pub fn everywhere(_: &Values, _: &View) -> Reach {
    Reach::Everywhere
}

macro_rules! app {
    ($kind:literal $id:literal $name:literal $group:ident $tip:literal $words:literal
     $reach:expr, [$($param:expr),* $(,)?]) => {
        Fx {
            kind: $kind,
            id: $id,
            name: $name,
            group: Group::$group,
            tip: $tip,
            words: $words,
            params: &[$($param),*],
            reach: $reach,
            moves: never,
            apply: None,
        }
    };
}

const QUALITY: &[&str] = &["Draft", "Good", "Best"];

/// Drawn by the application (`render/Effects.cpp`) until their turn comes.
const APPLICATION: &[Fx] = &[
    app!(0 "blur" "Blur" Blur "Softens the complete layer evenly." "gaussian soft"
        |v, s| Reach::Pixels(s.px(v.num("radius")) + 3.0),
        [num("radius", "Radius", 0., 200., 1, 6.)]),
    app!(1 "glow" "Glow" Light "A coloured light around the art." "shine aura"
        |v, s| Reach::Pixels(s.px(v.num("radius")) + 3.0), [
        num("radius", "Radius", 0., 200., 1, 12.),
        num("intensity", "Intensity", 0., 3., 2, 1.),
        col("color", "Colour", 0xffff_f0b4),
    ]),
    app!(2 "shadow" "Drop Shadow" Light "A soft shadow behind the art." "cast"
        |v, s| Reach::Pixels(s.px(v.num("radius")
            + v.num("offsetX").abs().max(v.num("offsetY").abs())) + 4.0), [
        num("offsetX", "Offset X", -200., 200., 1, 8.),
        num("offsetY", "Offset Y", -200., 200., 1, 8.),
        num("radius", "Softness", 0., 200., 1, 6.),
        col("color", "Colour", 0x7800_0000),
    ]),
    app!(3 "color" "Colour Adjust" Colour "Brightness, contrast, saturation and hue."
        "color hsl hsv adjustment" on_the_spot, [
        num("brightness", "Brightness", -100., 100., 0, 0.),
        num("contrast", "Contrast", -100., 100., 0, 0.),
        num("saturation", "Saturation", -100., 100., 0, 0.),
        num("hue", "Hue", -180., 180., 0, 0.),
    ]),
    app!(4 "tint" "Tint" Colour "Mixes one colour into the art." "color wash" on_the_spot, [
        col("color", "Colour", 0xffff_8c3c),
        num("amount", "Amount", 0., 1., 2, 0.35),
    ]),
    app!(5 "diffusion" "Diffusion" Light "The soft light of a diffusion lens filter."
        "satsuei soft focus" |v, s| Reach::Pixels(s.px(v.num("radius")) + 3.0), [
        num("radius", "Radius", 0., 200., 1, 18.),
        num("intensity", "Intensity", 0., 2., 2, 0.5),
        choice("mode", "Mode", &["Screen", "Lighten"], 0),
        num("threshold", "Threshold", 0., 1., 2, 0.),
    ]),
    app!(6 "bloom" "Bloom" Light "Bright areas shine over their surroundings." "highlight glare"
        everywhere, [
        num("threshold", "Threshold", 0., 1., 2, 0.75),
        num("radius", "Radius", 0., 300., 1, 24.),
        num("intensity", "Intensity", 0., 4., 2, 1.),
        col("color", "Colour", WHITE),
    ]),
    app!(7 "chromaticAberration" "Chromatic Aberration" Film
        "Red and blue drift apart as in a simple lens." "color fringe rgb split"
        |v, s| Reach::Pixels(s.px(v.num("amount")) + 2.0), [
        num("amount", "Amount (px)", 0., 40., 1, 3.),
        num("angle", "Angle", -180., 180., 0, 0.),
    ]),
    app!(8 "filmGrain" "Film Grain" Film "Fine moving grain." "noise" everywhere, [
        num("amount", "Amount", 0., 1., 2, 0.08),
        num("size", "Size", 0.5, 8., 1, 1.),
        flag("monochrome", "Monochrome", true),
        flag("animated", "Animated", true),
    ]),
    app!(9 "paperTexture" "Paper Texture" Film "Paper or canvas structure on flat colour."
        "canvas grain charcoal" everywhere, [
        num("amount", "Amount", 0., 1., 2, 0.15),
        num("scale", "Scale", 0.2, 8., 1, 1.),
        num("seed", "Seed", 0., 9999., 0, 11.),
        flag("followZone", "Follow colour zone", false),
        col("zoneColor", "Zone colour", BLACK),
        num("tolerance", "RGB tolerance", 0., 255., 0, 12.),
        choice("grain", "Zone texture", &["Paper", "Charcoal", "Canvas"], 0),
    ]),
    app!(10 "vignette" "Vignette" Film "Darkens the corners." "edge" everywhere, [
        num("amount", "Amount", 0., 1., 2, 0.4),
        num("softness", "Softness", 0., 1., 2, 0.6),
        col("color", "Colour", BLACK),
    ]),
    app!(11 "motionBlur" "Motion Blur" Blur "Blurs along one direction." "speed directional"
        |v, s| Reach::Pixels(s.px(v.num("distance")) + 2.0), [
        num("angle", "Angle", -180., 180., 0, 0.),
        num("distance", "Distance", 0., 400., 1, 24.),
    ]),
    app!(12 "colorGrade" "Colour Grade" Colour "Lift, gamma and gain with temperature."
        "color correction lut" on_the_spot, [
        col("lift", "Lift (shadows)", BLACK),
        col("gamma", "Gamma (midtones)", 0xff80_8080),
        col("gain", "Gain (highlights)", WHITE),
        num("saturation", "Saturation", 0., 3., 2, 1.),
        num("temperature", "Temperature", -100., 100., 0, 0.),
        num("tint", "Tint", -100., 100., 0, 0.),
    ]),
    app!(13 "outline" "Outline" Stylize "A line around the art." "stroke border edge"
        |v, s| Reach::Pixels(s.px(v.num("width")) + 3.0), [
        num("width", "Width", 0., 60., 1, 3.),
        col("color", "Colour", WHITE),
    ]),
    app!(14 "posterize" "Posterize" Stylize "Fewer steps of brightness." "levels flat"
        on_the_spot, [num("levels", "Levels", 2., 32., 0, 6.)]),
    app!(15 "toneCurve" "Tone Curve" Colour "Free curves for brightness and each colour."
        "curves rgb" on_the_spot, [
        other("master", "Master", ParamKind::Curve),
        other("red", "Red", ParamKind::Curve),
        other("green", "Green", ParamKind::Curve),
        other("blue", "Blue", ParamKind::Curve),
    ]),
    app!(16 "levels" "Levels" Colour "Black point, white point and gamma." "contrast"
        on_the_spot, [
        choice("channel", "Channel", &["RGB", "Red", "Green", "Blue"], 0),
        num("inBlack", "Input black", 0., 254., 0, 0.),
        num("inWhite", "Input white", 1., 255., 0, 255.),
        num("gamma", "Gamma", 0.1, 10., 2, 1.),
        num("outBlack", "Output black", 0., 255., 0, 0.),
        num("outWhite", "Output white", 0., 255., 0, 255.),
    ]),
    app!(17 "colorBalance" "Colour Balance" Colour
        "Colour shifts for shadows, midtones and highlights." "color" on_the_spot, [
        num("shadowsCR", "Shadows cyan - red", -100., 100., 0, 0.),
        num("shadowsMG", "Shadows magenta - green", -100., 100., 0, 0.),
        num("shadowsYB", "Shadows yellow - blue", -100., 100., 0, 0.),
        num("midtonesCR", "Midtones cyan - red", -100., 100., 0, 0.),
        num("midtonesMG", "Midtones magenta - green", -100., 100., 0, 0.),
        num("midtonesYB", "Midtones yellow - blue", -100., 100., 0, 0.),
        num("highlightsCR", "Highlights cyan - red", -100., 100., 0, 0.),
        num("highlightsMG", "Highlights magenta - green", -100., 100., 0, 0.),
        num("highlightsYB", "Highlights yellow - blue", -100., 100., 0, 0.),
        flag("preserveLuminosity", "Preserve luminosity", true),
    ]),
    app!(18 "radialBlur" "Radial Blur" Blur "Rushes towards or away from a centre." "zoom speed"
        everywhere, [CX, CY,
        num("amount", "Amount (%)", 0., 100., 1, 20.),
        choice("quality", "Quality", QUALITY, 1),
    ]),
    app!(19 "spinBlur" "Spin Blur" Blur "Turns around a centre." "rotation wheel"
        everywhere, [CX, CY,
        num("angle", "Angle", 0., 180., 1, 20.),
        choice("quality", "Quality", QUALITY, 1),
    ]),
    app!(20 "matteTone" "Matte Tone / Highlight" Light
        "Shadow or light in the shape of another layer." "mask shade" everywhere, [
        other("matte", "Matte layer", ParamKind::Layer),
        choice("mode", "Mode", &["Tone (darken)", "Highlight (lighten)"], 0),
        col("color", "Colour", 0xff5a_64a0),
        num("opacity", "Opacity", 0., 1., 2, 1.),
        num("softness", "Softness", 0., 100., 1, 0.),
    ]),
    app!(21 "colourOverride" "Colour Override" Colour
        "Shows palette colours as other colours." "color replace swap" everywhere, [
        other("pairs", "Colour pairs", ParamKind::ColorPairs),
        num("tolerance", "Bitmap tolerance", 0., 64., 0, 0.),
    ]),
    app!(22 "gradientMap" "Gradient Map" Colour "Two colours by brightness." "color duotone"
        on_the_spot, [
        col("shadow", "Shadows", BLACK),
        col("highlight", "Highlights", WHITE),
    ]),
    app!(23 "binarization" "Binarization" Stylize "Black and white only." "threshold"
        on_the_spot, [num("threshold", "Threshold", 0., 255., 0, 128.)]),
    app!(24 "invertColours" "Invert Colours" Colour "The negative." "color invert" on_the_spot,
        [num("amount", "Amount", 0., 1., 2, 1.)]),
    app!(25 "volumeLight" "Volume Light" Light "A moving light over raised art." "relief bevel 3d"
        everywhere, [
        choice("volume", "Height from", &["Alpha", "Luminance"], 0),
        num("radius", "Roundness (px)", 0., 400., 1, 24.),
        num("depth", "Relief height", 0., 1000., 1, 32.),
        num("strength", "Strength", 0., 1., 2, 0.8),
        col("lightColor", "Light colour", WHITE),
        num("lightZ", "Light height", 1., 10000., 1, 240.),
        num("startFrame", "Start frame", 1., 100000., 0, 1.),
        num("fromX", "Start X (stage)", -50000., 50000., 1, -400.),
        num("fromY", "Start Y (stage)", -50000., 50000., 1, -180.),
        num("endFrame", "End frame", 1., 100000., 0, 48.),
        num("toX", "End X (stage)", -50000., 50000., 1, 400.),
        num("toY", "End Y (stage)", -50000., 50000., 1, -180.),
    ]),
    app!(26 "liquidShapes" "Liquid Shapes" Stylize "Near shapes melt together." "metaball goo"
        everywhere, [
        num("radius", "Blend radius (px)", 0., 400., 1, 16.),
        num("threshold", "Threshold", 0.05, 0.95, 2, 0.38),
        num("softness", "Edge softness", 0., 1., 2, 0.08),
    ]),
];

#[cfg(test)]
mod tests {
    use super::*;
    use crate::apply;
    use std::collections::HashSet;

    fn defaults(fx: &Fx) -> Vec<f64> {
        fx.params
            .iter()
            .map(|p| match p.kind {
                ParamKind::Number { default, .. } => default,
                ParamKind::Color(c) => f64::from(c),
                ParamKind::Flag(b) => f64::from(u8::from(b)),
                ParamKind::Choice(_, i) => f64::from(i),
                _ => 0.0,
            })
            .collect()
    }

    /// A coloured disc with a hole, and a loose dot, on nothing.
    fn art(w: usize, h: usize) -> Vec<u32> {
        let (cx, cy) = (w as f32 * 0.45, h as f32 * 0.5);
        (0..w * h)
            .map(|i| {
                let (x, y) = ((i % w) as f32, (i / w) as f32);
                let d = (x - cx).hypot(y - cy);
                let r = h as f32 * 0.22;
                if (d < r && d > r * 0.3) || (x - cx - r * 1.5).hypot(y - cy) < 3.0 {
                    let v = (x as u32 * 5) & 255;
                    0xff00_0000 | (v << 16) | (((y as u32 * 3) & 255) << 8) | 0x60
                } else {
                    0
                }
            })
            .collect()
    }

    #[test]
    fn the_list_is_complete_and_unique() {
        for (i, fx) in all().iter().enumerate() {
            assert_eq!(fx.kind as usize, i, "{}: numbers have no gaps", fx.id);
            assert_eq!(find(i as i64).unwrap().id, fx.id);
            assert!(!fx.tip.is_empty() && fx.tip.ends_with('.'), "{}", fx.id);
            let keys: HashSet<_> = fx.params.iter().map(|p| p.key).collect();
            assert_eq!(keys.len(), fx.params.len(), "{}", fx.id);
            for p in fx.params {
                assert!(p.key.chars().all(|c| c.is_ascii_alphanumeric()), "{} {}", fx.id, p.key);
                match p.kind {
                    ParamKind::Number { min, max, default, .. } => {
                        assert!(min < max && (min..=max).contains(&default), "{} {}", fx.id, p.key);
                    }
                    ParamKind::Choice(names, d) => assert!((d as usize) < names.len()),
                    _ => {}
                }
            }
        }
        let ids: HashSet<_> = all().iter().map(|f| f.id).collect();
        assert_eq!(ids.len(), all().len());
        assert!(find(-1).is_none() && find(all().len() as i64).is_none());
    }

    /// Any effect at its limits, on any size, gives valid pixels and the same
    /// picture again.
    #[test]
    fn extreme_values_are_safe() {
        for fx in all().iter().filter(|f| f.apply.is_some()) {
            let ends = |hi: bool| -> Vec<f64> {
                fx.params
                    .iter()
                    .map(|p| match p.kind {
                        ParamKind::Number { min, max, .. } => {
                            if hi {
                                max
                            } else {
                                min
                            }
                        }
                        ParamKind::Choice(names, _) => {
                            if hi {
                                names.len() as f64 - 1.0
                            } else {
                                0.0
                            }
                        }
                        ParamKind::Color(_) => {
                            if hi {
                                f64::from(u32::MAX)
                            } else {
                                0.0
                            }
                        }
                        _ => f64::from(u8::from(hi)),
                    })
                    .collect()
            };
            let broken = vec![f64::NAN; fx.params.len()];
            for values in [ends(false), ends(true), broken, vec![], vec![1e300; 40]] {
                for (w, h) in [(1, 1), (2, 7), (61, 43)] {
                    for keep_alpha in [false, true] {
                        let v = Values::new(fx, &values);
                        let view = View { keep_alpha, frame: 7.0, ..View::centred(w, h) };
                        let mut a = art(w, h);
                        let mut b = a.clone();
                        apply(fx, &mut Picture { px: &mut a, w, h }, &v, &view);
                        apply(fx, &mut Picture { px: &mut b, w, h }, &v, &view);
                        assert!(a == b, "{} is not repeatable", fx.id);
                        for c in a {
                            let [r, g, b, alpha] = crate::picture::unpack(c);
                            assert!(r <= alpha && g <= alpha && b <= alpha, "{} {c:08x}", fx.id);
                        }
                        (fx.reach)(&v, &view);
                    }
                }
            }
        }
    }

    /// The application only hands over the art and its surroundings when the
    /// reach allows it. That must not change the result.
    #[test]
    fn the_reach_is_true() {
        let (w, h) = (240, 200);
        for fx in all().iter().filter(|f| f.apply.is_some()) {
            let values = defaults(fx);
            let v = Values::new(fx, &values);
            for keep_alpha in [true, false] {
                let view = View { keep_alpha, frame: 5.0, ..View::centred(w, h) };
                let Reach::Pixels(reach) = (fx.reach)(&v, &view) else { continue };
                let src = art(w, h);
                let mut full = src.clone();
                apply(fx, &mut Picture { px: &mut full, w, h }, &v, &view);
                let on = |i: &usize| src[*i] != 0;
                let xs = (0..w * h).filter(on).map(|i| i % w);
                let ys = (0..w * h).filter(on).map(|i| i / w);
                let pad = reach.ceil() as usize + 1;
                let x0 = xs.clone().min().unwrap().saturating_sub(pad);
                let y0 = ys.clone().min().unwrap().saturating_sub(pad);
                let x1 = (xs.max().unwrap() + 1 + pad).min(w);
                let y1 = (ys.max().unwrap() + 1 + pad).min(h);
                let (cw, ch) = (x1 - x0, y1 - y0);
                let mut part: Vec<u32> =
                    (y0..y1).flat_map(|y| src[y * w + x0..y * w + x1].to_vec()).collect();
                let mut moved = view;
                moved.to_pixel[4] -= x0 as f64;
                moved.to_pixel[5] -= y0 as f64;
                apply(fx, &mut Picture { px: &mut part, w: cw, h: ch }, &v, &moved);
                for y in 0..h {
                    for x in 0..w {
                        let inside = (x0..x1).contains(&x) && (y0..y1).contains(&y);
                        let got = if inside { part[(y - y0) * cw + x - x0] } else { 0 };
                        let want = full[y * w + x];
                        let far = (0..4)
                            .map(|k| (got >> (8 * k) & 255).abs_diff(want >> (8 * k) & 255))
                            .max();
                        assert!(far <= Some(2), "{} at {x},{y}: {got:08x} {want:08x}", fx.id);
                    }
                }
            }
        }
    }

    /// With default values every effect does something.
    #[test]
    fn defaults_are_visible() {
        for fx in all().iter().filter(|f| f.apply.is_some()) {
            let (w, h) = (240, 200);
            let values = defaults(fx);
            let mut a = art(w, h);
            let view = View { keep_alpha: true, frame: 5.0, ..View::centred(w, h) };
            apply(fx, &mut Picture { px: &mut a, w, h }, &Values::new(fx, &values), &view);
            let changed = a.iter().zip(art(w, h)).filter(|(a, b)| **a != *b).count();
            // Little for those that only touch specks or thin edges.
            assert!(changed > 20, "{}: {changed} pixels changed", fx.id);
        }
    }

    /// Nothing drawn: nothing appears inside a layer.
    #[test]
    fn a_clear_layer_stays_clear() {
        for fx in all().iter().filter(|f| f.apply.is_some()) {
            let values = defaults(fx);
            let mut a = vec![0u32; 90 * 70];
            let view = View { keep_alpha: true, frame: 5.0, ..View::centred(90, 70) };
            let v = Values::new(fx, &values);
            apply(fx, &mut Picture { px: &mut a, w: 90, h: 70 }, &v, &view);
            assert!(a.iter().all(|&c| c == 0), "{}", fx.id);
        }
    }

    /// The same art at twice the size gives the same look at twice the size.
    #[test]
    fn zooming_keeps_the_look() {
        let (w, h) = (200, 160);
        let mean = |px: &[u32], w: usize, n: usize| -> Vec<[f32; 4]> {
            let (cw, ch) = (w / n, px.len() / w / n);
            (0..cw * ch)
                .map(|i| {
                    let mut s = [0.0f32; 4];
                    for k in 0..n * n {
                        let c = px[(i / cw * n + k / n) * w + i % cw * n + k % n];
                        for (s, v) in s.iter_mut().zip(crate::picture::unpack(c)) {
                            *s += v / (n * n) as f32;
                        }
                    }
                    s
                })
                .collect()
        };
        for fx in all().iter().filter(|f| f.apply.is_some()) {
            let values = defaults(fx);
            let v = Values::new(fx, &values);
            let mut small = art(w, h);
            let mut big: Vec<u32> =
                (0..4 * w * h).map(|i| small[i / (2 * w) / 2 * w + i % (2 * w) / 2]).collect();
            let view = View { keep_alpha: true, frame: 5.0, ..View::centred(w, h) };
            let twice =
                View { ppu: 2.0, to_pixel: [2.0, 0.0, 0.0, 2.0, w as f64, h as f64], ..view };
            apply(fx, &mut Picture { px: &mut small, w, h }, &v, &view);
            apply(fx, &mut Picture { px: &mut big, w: 2 * w, h: 2 * h }, &v, &twice);
            let (a, b) = (mean(&small, w, 10), mean(&big, 2 * w, 20));
            let off: f32 = a
                .iter()
                .zip(&b)
                .map(|(a, b)| (0..4).map(|k| (a[k] - b[k]).abs()).sum::<f32>() / 4.0)
                .sum::<f32>()
                / a.len() as f32;
            assert!(off < 6.0, "{}: mean difference {off}", fx.id);
        }
    }
}
