//! Colour components are unbounded floats until encoded. Images use
//! premultiplied 0xAARRGGBB, tightly packed in row order.
mod fill;
mod image;
mod shade;
pub use fill::{Fill, region};
pub use image::{palette, remove_colour, transfer};
pub use shade::shade;

pub type Triple = [f64; 3];
pub const LIMIT: usize = 64 * 1024 * 1024;

fn decode(x: f64) -> f64 {
    if x <= 0.04045 { x / 12.92 } else { libm::pow((x + 0.055) / 1.055, 2.4) }
}
fn encode(x: f64) -> f64 {
    if x <= 0.0031308 { x * 12.92 } else { 1.055 * libm::pow(x, 1. / 2.4) - 0.055 }
}
fn project(m: [Triple; 3], [r, g, b]: Triple) -> Triple {
    m.map(|v| v[0] * r + v[1] * g + v[2] * b)
}
fn lab_f(t: f64) -> f64 {
    if t > 216. / 24389. { libm::cbrt(t) } else { (24389. / 27. * t + 16.) / 116. }
}
fn inverse(t: f64) -> f64 {
    if t > 6. / 29. { t * t * t } else { (116. * t - 16.) * 27. / 24389. }
}

/// D65 reference white, CIE 1931 2° standard observer.
pub fn lab(rgb: Triple) -> Triple {
    let [x, y, z] = project(
        [
            [0.4124564, 0.3575761, 0.1804375],
            [0.2126729, 0.7151522, 0.0721750],
            [0.0193339, 0.1191920, 0.9503041],
        ],
        rgb.map(decode),
    );
    let [x, y, z] = [x / 0.95047, y, z / 1.08883].map(lab_f);
    [116. * y - 16., 500. * (x - y), 200. * (y - z)]
}
pub fn from_lab([l, a, b]: Triple) -> Triple {
    let y = (l + 16.) / 116.;
    project(
        [
            [3.2404542, -1.5371385, -0.4985314],
            [-0.9692660, 1.8760108, 0.0415560],
            [0.0556434, -0.2040259, 1.0572252],
        ],
        [0.95047 * inverse(y + a / 500.), inverse(y), 1.08883 * inverse(y - b / 200.)],
    )
    .map(encode)
}
pub fn oklab(rgb: Triple) -> Triple {
    let lms = project(
        [
            [0.4122214708, 0.5363325363, 0.0514459929],
            [0.2119034982, 0.6806995451, 0.1073969566],
            [0.0883024619, 0.2817188376, 0.6299787005],
        ],
        rgb.map(decode),
    );
    project(
        [
            [0.2104542553, 0.7936177850, -0.0040720468],
            [1.9779984951, -2.4285922050, 0.4505937099],
            [0.0259040371, 0.7827717662, -0.8086757660],
        ],
        lms.map(libm::cbrt),
    )
}
pub fn from_oklab(v: Triple) -> Triple {
    let lms = project(
        [
            [1., 0.3963377774, 0.2158037573],
            [1., -0.1055613458, -0.0638541728],
            [1., -0.0894841775, -1.2914855480],
        ],
        v,
    );
    project(
        [
            [4.0767416621, -3.3077115913, 0.2309699292],
            [-1.2684380046, 2.6097574011, -0.3413193965],
            [-0.0041960863, -0.7034186147, 1.7076147010],
        ],
        lms.map(|x| x * x * x),
    )
    .map(encode)
}
pub fn distance(a: Triple, b: Triple) -> f64 {
    let [l, x, y] = lab(a);
    let [m, u, v] = lab(b);
    libm::sqrt((l - m) * (l - m) + (x - u) * (x - u) + (y - v) * (y - v))
}
fn hsv([r, g, b]: Triple) -> Triple {
    let v = r.max(g).max(b);
    let d = v - r.min(g).min(b);
    if d == 0. {
        return [0., 0., v];
    }
    let h = if r == v {
        (g - b) / d
    } else if g == v {
        (b - r) / d + 2.
    } else {
        (r - g) / d + 4.
    };
    [60. * h.rem_euclid(6.), d / v, v]
}
fn from_hsv([h, s, v]: Triple) -> Triple {
    [5., 3., 1.].map(|i| {
        let k = (i + h / 60.).rem_euclid(6.);
        v * (1. - s * k.min(4. - k).clamp(0., 1.))
    })
}
/// Spaces 0 through 6 are sRGB, linear RGB, Lab, LCh, OKLab, HSV and CMYK.
/// RGB, HSV saturation/value and process inks are fractions. Hue is in degrees.
pub fn convert(src: u32, dst: u32, input: [f64; 4]) -> Option<[f64; 4]> {
    if !input.iter().all(|x| x.is_finite() && x.abs() <= 1e6) || src > 6 || dst > 6 {
        return None;
    }
    if src == dst {
        return Some(input);
    }
    let [x, y, z, k] = input;
    let v = [x, y, z];
    let rgb = match src {
        0 => v,
        1 => v.map(encode),
        2 => from_lab(v),
        3 => from_lab([x, y * libm::cos(z.to_radians()), y * libm::sin(z.to_radians())]),
        4 => from_oklab(v),
        5 => from_hsv(v),
        _ => v.map(|c| (1. - c) * (1. - k)),
    };
    let [r, g, b] = rgb;
    let [a, b, c] = match dst {
        0 => rgb,
        1 => rgb.map(decode),
        2 => lab(rgb),
        3 => {
            let [l, a, b] = lab(rgb);
            [l, libm::sqrt(a * a + b * b), libm::atan2(b, a).to_degrees().rem_euclid(360.)]
        }
        4 => oklab(rgb),
        5 => hsv(rgb),
        _ => {
            let v = r.max(g).max(b);
            return Some(if v <= 0. {
                [0., 0., 0., 1.]
            } else {
                [1. - r / v, 1. - g / v, 1. - b / v, 1. - v]
            });
        }
    };
    Some([a, b, c, 0.])
}
pub fn unpack(p: u32) -> Triple {
    let a = (p >> 24).max(1) as f64;
    [16, 8, 0].map(|k| ((p >> k) & 255u32) as f64 / a)
}
pub fn pack(rgb: Triple, alpha: u32) -> u32 {
    let [r, g, b] = rgb.map(|v| (v.clamp(0., 1.) * alpha as f64 + 0.5) as u32);
    alpha << 24 | r << 16 | g << 8 | b
}
pub fn average(pixels: &[u32]) -> u32 {
    if pixels.is_empty() {
        return 0;
    }
    let mut alpha = 0u64;
    let mut sums = [0.; 3];
    for &p in pixels {
        let a = p >> 24;
        alpha += u64::from(a);
        for (s, c) in sums.iter_mut().zip(unpack(p)) {
            *s += decode(c) * a as f64
        }
    }
    if alpha == 0 {
        return 0;
    }
    pack(
        sums.map(|s| encode(s / alpha as f64)),
        ((alpha + pixels.len() as u64 / 2) / pixels.len() as u64) as u32,
    )
}
/// Blend optical densities with a green overlap band shared by blue and
/// yellow pigments. Keep the endpoint reflectances and the neutral axis.
pub fn mix(a: Triple, b: Triple, t: f64) -> Triple {
    let t = t.clamp(0., 1.);
    if t == 0. {
        return a;
    }
    if t == 1. {
        return b;
    }
    let mut out = [0.; 3];
    for i in 0..3 {
        out[i] = libm::pow(a[i] + 0.04, 1. - t) * libm::pow(b[i] + 0.04, t) - 0.04
    }
    let blue = |c: Triple| (c[2] - c[0].max(c[1])).max(0.);
    let yellow = |c: Triple| (c[0].min(c[1]) - c[2]).max(0.);
    out[1] += 1.6 * t * (1. - t) * (blue(a) * yellow(b) + blue(b) * yellow(a));
    out
}
