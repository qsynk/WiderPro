//! Drawn and printed looks.

use crate::catalog::{
    BLACK, Fx, Group, Reach, SEED, Values, choice, col, flag, never, num, on_the_spot,
};
use crate::noise::{Square, hash, hash2, unit};
use crate::picture::{
    Affine, CALM, Cell, Edge, Field, Picture, Plane, Rgba, View, luma, mix, pack, premultiply,
    rows, smoothstep, straight, unpack, widest,
};

pub const EFFECTS: &[Fx] = &[
    Fx {
        kind: 51,
        id: "mosaic",
        name: "Mosaic",
        group: Group::Stylize,
        tip: "Large pixels, square or hexagonal.",
        words: "pixelate censor pixel hexagon",
        params: &[
            num("size", "Size", 1., 400., 0, 16.),
            choice("shape", "Shape", &["Square", "Hexagon"], 0),
        ],
        reach: mosaic_reach,
        moves: never,
        apply: Some(mosaic),
    },
    Fx {
        kind: 52,
        id: "crystallize",
        name: "Crystallize",
        group: Group::Stylize,
        tip: "Irregular flat cells, as cut glass.",
        words: "voronoi stained glass cells",
        params: &[
            num("size", "Cell size", 2., 400., 0, 24.),
            num("randomness", "Randomness", 0., 1., 2, 1.),
            num("edges", "Dark edges", 0., 1., 2, 0.),
            SEED,
        ],
        reach: crystallize_reach,
        moves: never,
        apply: Some(crystallize),
    },
    Fx {
        kind: 53,
        id: "screentone",
        name: "Screentone",
        group: Group::Stylize,
        tip: "Manga tone or print dots from brightness.",
        words: "halftone comic manga dots print",
        params: &[
            num("spacing", "Spacing", 2., 200., 1, 8.),
            num("angle", "Angle", -180., 180., 0, 45.),
            choice("shape", "Shape", &["Dots", "Lines", "Crosses", "Squares", "Noise"], 0),
            choice(
                "mode",
                "Colour",
                &["Tone on clear", "Tone on white", "Four-colour print", "Art's own colour"],
                0,
            ),
            col("color", "Tone colour", BLACK),
            num("density", "Density", 0., 2., 2, 1.),
            num("softness", "Softness", 0., 1., 2, 0.1),
        ],
        reach: on_the_spot,
        moves: never,
        apply: Some(screentone),
    },
    Fx {
        kind: 54,
        id: "extractLines",
        name: "Extract Lines",
        group: Group::Stylize,
        tip: "Turns a photo, 3D background or painting into line art.",
        words: "lineart edge detection photo trace background",
        params: &[
            num("thickness", "Thickness", 0.3, 12., 1, 1.2),
            num("detail", "Detail", 0., 1., 2, 0.5),
            num("clean", "Remove texture", 0., 1., 2, 0.3),
            choice(
                "mode",
                "Result",
                &["Lines only", "Lines on white", "Lines over the picture"],
                0,
            ),
            col("color", "Line colour", BLACK),
        ],
        reach: extract_reach,
        moves: never,
        apply: Some(extract_lines),
    },
    Fx {
        kind: 55,
        id: "pencil",
        name: "Pencil Drawing",
        group: Group::Stylize,
        tip: "Pencil lines and hatching over softened colour.",
        words: "sketch artistic hatching crayon",
        params: &[
            choice("mode", "Mode", &["Colour and lines", "Colour only", "Lines only"], 0),
            num("lines", "Line strength", 0., 1., 2, 0.8),
            num("thickness", "Line thickness", 0.3, 8., 1, 1.),
            num("hatching", "Hatching", 0., 1., 2, 0.4),
            num("angle", "Hatching angle", -180., 180., 0, 45.),
            num("grain", "Paper grain", 0., 1., 2, 0.4),
            num("soften", "Colour softness", 0., 30., 1, 4.),
        ],
        reach: pencil_reach,
        moves: never,
        apply: Some(pencil),
    },
    Fx {
        kind: 56,
        id: "painting",
        name: "Painting",
        group: Group::Stylize,
        tip: "Brush-like patches that follow the forms.",
        words: "kuwahara oil watercolour artistic abstraction",
        params: &[
            num("radius", "Brush size", 1., 24., 0, 5.),
            num("sharpness", "Sharpness", 0., 1., 2, 0.6),
            num("colours", "Colour steps (0 = all)", 0., 32., 0, 0.),
        ],
        reach: painting_reach,
        moves: never,
        apply: Some(painting),
    },
    Fx {
        kind: 57,
        id: "watercolourEdge",
        name: "Watercolour Edge",
        group: Group::Stylize,
        tip: "Pigment gathers at the rim, as in wet paint.",
        words: "watercolor wet border bleed",
        params: &[
            num("width", "Width", 0.5, 100., 1, 10.),
            num("darkness", "Darkness", 0., 1., 2, 0.7),
            num("lighten", "Lighter inside", 0., 1., 2, 0.2),
            num("softness", "Softness", 0., 1., 2, 0.5),
            num("unevenness", "Unevenness", 0., 1., 2, 0.4),
            SEED,
        ],
        reach: watercolour_reach,
        moves: never,
        apply: Some(watercolour_edge),
    },
    Fx {
        kind: 58,
        id: "roughEdges",
        name: "Rough Edges and Line Boil",
        group: Group::Stylize,
        tip: "Trembling outlines that can redraw themselves.",
        words: "boil wiggle wobble hand drawn torn",
        params: &[
            num("amount", "Amount", 0., 60., 1, 3.),
            num("scale", "Scale", 2., 400., 0, 18.),
            num("rate", "Redraws per second (0 = still)", 0., 60., 0, 0.),
            SEED,
        ],
        reach: rough_reach,
        moves: rough_moves,
        apply: Some(rough_edges),
    },
    Fx {
        kind: 59,
        id: "lineWidth",
        name: "Line Width",
        group: Group::Stylize,
        tip: "Makes drawn lines thicker or thinner.",
        words: "thickness bold thin erode dilate",
        params: &[
            num("amount", "Change", -20., 20., 1, 1.),
            choice("source", "Lines are", &["The drawn shape", "Dark on light"], 0),
        ],
        reach: line_reach,
        moves: never,
        apply: Some(line_width),
    },
    Fx {
        kind: 60,
        id: "pixelArt",
        name: "Pixel Art",
        group: Group::Stylize,
        tip: "Large pixels with few colours and dithering.",
        words: "dither retro 8bit game bayer",
        params: &[
            num("size", "Pixel size", 1., 64., 0, 4.),
            num("levels", "Steps for each colour", 2., 32., 0, 5.),
            num("dither", "Dithering", 0., 1., 2, 0.6),
            flag("hard", "Hard outline", true),
        ],
        reach: pixel_reach,
        moves: never,
        apply: Some(pixel_art),
    },
];

// ---- Shared ------------------------------------------------------------------

const TILE: usize = 256;

/// Smooth noise that repeats every 32 lattice steps, 8 table entries apart.
/// Reading a table is many times cheaper than computing noise for each pixel.
static NOISE: std::sync::LazyLock<Vec<f32>> = std::sync::LazyLock::new(|| {
    let value = |x: f32, y: f32, period: i32, seed: u32| {
        let (ix, iy) = (x.floor() as i32, y.floor() as i32);
        let ease = |t: f32| t * t * (3.0 - 2.0 * t);
        let (tx, ty) = (ease(x - ix as f32), ease(y - iy as f32));
        let at = |i: i32, j: i32| {
            unit(hash2((ix + i).rem_euclid(period), (iy + j).rem_euclid(period), seed)) * 2.0 - 1.0
        };
        mix(mix(at(0, 0), at(1, 0), tx), mix(at(0, 1), at(1, 1), tx), ty)
    };
    (0..TILE * TILE)
        .map(|i| {
            let (x, y) = ((i % TILE) as f32 / 8.0, (i / TILE) as f32 / 8.0);
            let sum = value(x, y, 32, 1)
                + 0.55 * value(x * 2.0, y * 2.0, 64, 2)
                + 0.3 * value(x * 4.0, y * 4.0, 128, 3);
            sum / 1.25
        })
        .collect()
});

/// Noise in about -1..1 at a place measured in lattice steps.
#[inline]
fn noise_at(table: &[f32], x: f32, y: f32) -> f32 {
    let (x, y) = (x * 8.0, y * 8.0);
    if !(x.abs() < 1e8 && y.abs() < 1e8) {
        return 0.0;
    }
    let (fx, fy) = (x.floor(), y.floor());
    let (tx, ty) = (x - fx, y - fy);
    let (i, j) = (fx as i32 as usize % TILE, fy as i32 as usize % TILE);
    let (i1, j1) = ((i + 1) % TILE, (j + 1) % TILE);
    let at = |i: usize, j: usize| table[j * TILE + i];
    mix(mix(at(i, j), at(i1, j), tx), mix(at(i, j1), at(i1, j1), tx), ty)
}

/// A half-size copy for the wide, soft parts of a filter. The blocks are tied
/// to the stage, so working on a cut-out of the picture gives the same pixels.
struct Half<T> {
    field: Field<T>,
    shift: (i32, i32),
}

impl<T: Cell> Half<T> {
    fn shift(view: &View) -> (i32, i32) {
        let odd = |v: f64| (-v.floor()).rem_euclid(2.0) as i32;
        (odd(view.to_pixel[4]), odd(view.to_pixel[5]))
    }

    fn new(full: &Field<T>, view: &View) -> Half<T> {
        Half::of(full.w, full.h, view, |x, y| full.data[y * full.w + x])
    }

    /// Of a picture `w` by `h` whose value at a place is `value(x, y)`.
    fn of(w: usize, h: usize, view: &View, value: impl Fn(usize, usize) -> T + Sync) -> Half<T> {
        let shift = Half::<T>::shift(view);
        let (full_w, full_h) = (w as i32, h as i32);
        let w = (w + shift.0 as usize).div_ceil(2);
        let h = (h + shift.1 as usize).div_ceil(2);
        let field = Field::from_fn(w, h, |x, y| {
            let (x, y) = (2 * x as i32 - shift.0, 2 * y as i32 - shift.1);
            let at = |i: i32, j: i32| {
                value((x + i).clamp(0, full_w - 1) as usize, (y + j).clamp(0, full_h - 1) as usize)
            };
            at(0, 0).add(at(1, 0)).add(at(0, 1)).add(at(1, 1)).mul(0.25)
        });
        Half { field, shift }
    }

    /// The value under a place of the full picture.
    fn sample(&self, x: f32, y: f32) -> T {
        let (x, y) = (x + self.shift.0 as f32, y + self.shift.1 as f32);
        self.field.sample(x * 0.5, y * 0.5, Edge::Clamp)
    }
}

/// A length in pixels that is safe to divide by, whatever the view holds.
fn length(view: &View, stage: f64) -> f32 {
    let v = view.px(stage);
    if v.is_finite() { v.clamp(0.0, 1e5) } else { 0.0 }
}

/// The stage rectangle under a picture: left, top, right, bottom.
fn stage_bounds(to: &Affine, w: usize, h: usize) -> [f32; 4] {
    let mut b = [f32::MAX, f32::MAX, f32::MIN, f32::MIN];
    for (x, y) in [(0, 0), (w, 0), (0, h), (w, h)] {
        let (sx, sy) = to.map(x as f32, y as f32);
        b = [b[0].min(sx), b[1].min(sy), b[2].max(sx), b[3].max(sy)];
    }
    b
}

/// The cells of a lattice that lie under a picture, numbered row by row.
#[derive(Clone, Copy)]
struct Lattice {
    x0: i32,
    y0: i32,
    w: usize,
    h: usize,
}

impl Lattice {
    /// `dx` and `dy` are the cell steps in stage units. `None` when the view is
    /// so odd that the table would not fit in memory.
    fn new(to: &Affine, pw: usize, ph: usize, dx: f32, dy: f32) -> Option<Lattice> {
        let b = stage_bounds(to, pw, ph);
        if !(b.iter().all(|v| v.abs() < 1e8) && dx > 0.0 && dy > 0.0) {
            return None;
        }
        let (x0, y0) = ((b[0] / dx).floor() as i32 - 3, (b[1] / dy).floor() as i32 - 3);
        let w = ((b[2] / dx).floor() as i32 + 4 - x0).max(1) as usize;
        let h = ((b[3] / dy).floor() as i32 + 4 - y0).max(1) as usize;
        (w.saturating_mul(h) <= 1 << 23).then_some(Lattice { x0, y0, w, h })
    }
    fn index(&self, x: i32, y: i32) -> u32 {
        let x = (x - self.x0).clamp(0, self.w as i32 - 1) as usize;
        let y = (y - self.y0).clamp(0, self.h as i32 - 1) as usize;
        (y * self.w + x) as u32
    }
    fn len(&self) -> usize {
        self.w * self.h
    }
}

/// The cell of a pixel, its nearest neighbour and how far the border is, in
/// pixels. That is all that is needed to draw borders without stair steps.
#[derive(Clone, Copy, Default)]
struct Spot {
    own: u32,
    next: u32,
    border: f32,
}

/// The mean premultiplied colour of each cell.
fn cell_means(pic: &Picture, spots: &[Spot], cells: usize) -> Vec<Rgba> {
    let mut sum = vec![[0u64; 5]; cells];
    for (s, &c) in spots.iter().zip(pic.px.iter()) {
        let t = &mut sum[s.own as usize];
        for (k, v) in t.iter_mut().take(4).enumerate() {
            *v += u64::from(c >> [16, 8, 0, 24][k] & 255);
        }
        t[4] += 1;
    }
    sum.iter()
        .map(|t| {
            let k = 1.0 / t[4].max(1) as f32;
            [t[0] as f32 * k, t[1] as f32 * k, t[2] as f32 * k, t[3] as f32 * k]
        })
        .collect()
}

/// Paints every cell flat. A cell that no pixel centre falls into has no mean
/// of its own, so its neighbour's border is not mixed with it.
fn paint_cells(
    pic: &mut Picture,
    spots: &[Spot],
    means: &[Rgba],
    line: impl Fn(f32) -> f32 + Sync,
) {
    let w = pic.w;
    let mut used = vec![false; means.len()];
    for s in spots {
        used[s.own as usize] = true;
    }
    pic.each(|x, y, _| {
        let s = spots[y * w + x];
        let mut c = means[s.own as usize];
        if s.border < 0.5 && used[s.next as usize] {
            let other = means[s.next as usize];
            let t = 0.5 - s.border.max(0.0);
            c = std::array::from_fn(|k| mix(c[k], other[k], t));
        }
        let dark = line(s.border);
        if dark > 0.0 {
            let k = 1.0 - dark;
            c = [c[0] * k, c[1] * k, c[2] * k, c[3]];
        }
        pack(c)
    });
}

// ---- Mosaic ------------------------------------------------------------------

fn mosaic_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(length(view, v.num("size")) * 1.5 + 3.0)
}

/// Squares or hexagons on a lattice fixed to the stage, each the mean of what
/// it covers.
fn mosaic(pic: &mut Picture, v: &Values, view: &View) {
    let size = v.f("size");
    let cell = length(view, v.num("size"));
    if cell <= 1.001 {
        return;
    }
    let to = view.to_stage();
    let hex = v.choice("shape") == 1;
    // Hexagons are the cells of two offset rectangular lattices.
    let tall = size * 3.0f32.sqrt();
    let (dx, dy) = if hex { (size * 0.5, tall * 0.5) } else { (size, size) };
    let Some(grid) = Lattice::new(&to, pic.w, pic.h, dx, dy) else { return };
    let per = cell / size;
    let (w, h) = (pic.w, pic.h);
    let spots = spots_of(w, h, |x, y| {
        let (sx, sy) = to.map(x as f32 + 0.5, y as f32 + 0.5);
        if hex {
            // Centres at (i*dx, j*dy) with i + j even.
            let (gx, gy) = ((sx / dx).floor() as i32, (sy / dy).floor() as i32);
            let mut best = [(f32::MAX, 0, 0); 2];
            for j in gy - 1..=gy + 2 {
                for i in gx - 1..=gx + 2 {
                    if (i + j) & 1 != 0 {
                        continue;
                    }
                    let d = (sx - i as f32 * dx).powi(2) + (sy - j as f32 * dy).powi(2);
                    if d < best[0].0 {
                        best = [(d, i, j), best[0]];
                    } else if d < best[1].0 {
                        best[1] = (d, i, j);
                    }
                }
            }
            let [a, b] = best;
            Spot {
                own: grid.index(a.1, a.2),
                next: grid.index(b.1, b.2),
                border: (b.0 - a.0) / (2.0 * size) * per,
            }
        } else {
            let (gx, gy) = (sx / size, sy / size);
            let (i, j) = (gx.floor(), gy.floor());
            let (fx, fy) = (gx - i, gy - j);
            let (ex, ey) = (fx.min(1.0 - fx), fy.min(1.0 - fy));
            let (i, j) = (i as i32, j as i32);
            let next = if ex < ey {
                grid.index(if fx < 0.5 { i - 1 } else { i + 1 }, j)
            } else {
                grid.index(i, if fy < 0.5 { j - 1 } else { j + 1 })
            };
            Spot { own: grid.index(i, j), next, border: ex.min(ey) * cell }
        }
    });
    let means = cell_means(pic, &spots, grid.len());
    paint_cells(pic, &spots, &means, |_| 0.0);
}

/// The spot of every pixel, filled on all threads.
fn spots_of(w: usize, h: usize, f: impl Fn(usize, usize) -> Spot + Sync) -> Vec<Spot> {
    let mut spots = vec![Spot::default(); w * h];
    rows(&mut spots, w, |y, row| {
        for (x, s) in row.iter_mut().enumerate() {
            *s = f(x, y);
        }
    });
    spots
}

// ---- Crystallize -------------------------------------------------------------

fn crystallize_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(length(view, v.num("size")) * 3.2 + 3.0)
}

/// Voronoi cells around jittered points, each flat in its mean colour.
fn crystallize(pic: &mut Picture, v: &Values, view: &View) {
    let size = v.f("size");
    let cell = length(view, v.num("size"));
    if cell <= 1.001 {
        return;
    }
    let to = view.to_stage();
    let Some(grid) = Lattice::new(&to, pic.w, pic.h, size, size) else { return };
    let (random, edges, seed) = (v.f("randomness"), v.f("edges"), v.seed());
    let points: Vec<(f32, f32)> = (0..grid.len())
        .map(|k| {
            let (i, j) = (grid.x0 + (k % grid.w) as i32, grid.y0 + (k / grid.w) as i32);
            let h = hash2(i, j, seed);
            let jitter = |h: u32| 0.5 + (unit(h) - 0.5) * random * 0.95;
            (i as f32 + jitter(h), j as f32 + jitter(hash(h ^ 0x5bd1_e995)))
        })
        .collect();
    let spots = spots_of(pic.w, pic.h, |x, y| {
        let (sx, sy) = to.map(x as f32 + 0.5, y as f32 + 0.5);
        let (gx, gy) = (sx / size, sy / size);
        let (cx, cy) = (gx.floor() as i32, gy.floor() as i32);
        let mut best = [(f32::MAX, 0u32); 2];
        let look = |best: &mut [(f32, u32); 2], i: i32, j: i32| {
            let k = grid.index(i, j);
            let p = points[k as usize];
            let d = (gx - p.0).powi(2) + (gy - p.1).powi(2);
            if d < best[0].0 {
                *best = [(d, k), best[0]];
            } else if d < best[1].0 && k != best[0].1 {
                best[1] = (d, k);
            }
        };
        for j in -1..=1 {
            for i in -1..=1 {
                look(&mut best, cx + i, cy + j);
            }
        }
        // A point two cells away is at least one cell away.
        if best[1].0 > 1.0 {
            for j in -2..=2i32 {
                for i in -2..=2i32 {
                    if i.abs() == 2 || j.abs() == 2 {
                        look(&mut best, cx + i, cy + j);
                    }
                }
            }
        }
        let [a, b] = best;
        let (p, q) = (points[a.1 as usize], points[b.1 as usize]);
        let apart = (p.0 - q.0).hypot(p.1 - q.1).max(1e-3);
        Spot { own: a.1, next: b.1, border: (b.0 - a.0) / (2.0 * apart) * cell }
    });
    let means = cell_means(pic, &spots, grid.len());
    // Half the width of the dark line on each side of a border.
    let half = cell * 0.09 * edges.sqrt();
    paint_cells(pic, &spots, &means, |border| {
        if edges <= 0.0 { 0.0 } else { (half - border + 0.5).clamp(0.0, 1.0) * edges.sqrt() }
    });
}

// ---- Screentone --------------------------------------------------------------

/// The round-dot screen of print: dots grow, join into a checkerboard at half
/// tone and leave round holes. The table turns a tone into the threshold that
/// covers exactly that share of a cell.
static DOT_LEVELS: std::sync::LazyLock<[f32; 257]> = std::sync::LazyLock::new(|| {
    const N: usize = 256;
    let cos: Vec<f32> =
        (0..N).map(|i| (std::f32::consts::TAU * ((i as f32 + 0.5) / N as f32)).cos()).collect();
    let mut all: Vec<f32> = (0..N * N).map(|i| (cos[i % N] + cos[i / N]) * 0.25 + 0.5).collect();
    all.sort_by(|a, b| b.total_cmp(a));
    std::array::from_fn(|i| all[(i * (N * N - 1)) / 256])
});

/// One halftone screen, fixed to the stage.
#[derive(Clone, Copy)]
struct Screen {
    cos: f32,
    sin: f32,
    spacing: f32,
    /// Pixels in one cell.
    cell: f32,
    shape: usize,
    softness: f32,
}

impl Screen {
    fn new(v: &Values, view: &View, turn: f64) -> Screen {
        let (sin, cos) = (v.num("angle") + turn).to_radians().sin_cos();
        Screen {
            cos: cos as f32,
            sin: sin as f32,
            spacing: v.f("spacing"),
            cell: length(view, v.num("spacing")),
            shape: v.choice("shape"),
            softness: v.f("softness"),
        }
    }

    /// How much of the pixel at this stage place is inked, for a tone in 0..1.
    fn ink(&self, sx: f32, sy: f32, tone: f32) -> f32 {
        if tone <= 0.004 {
            return 0.0;
        }
        if tone >= 0.996 {
            return 1.0;
        }
        // Screens too fine to see become the flat tone.
        let fine = smoothstep(1.5, 3.0, self.cell);
        if fine <= 0.0 {
            return tone;
        }
        let u = (sx * self.cos + sy * self.sin) / self.spacing;
        let v = (sy * self.cos - sx * self.sin) / self.spacing;
        let soft = 1.0 + self.softness * self.cell * 0.5;
        let edge = |inside: f32| (inside * self.cell / soft + 0.5).clamp(0.0, 1.0);
        let off = |a: f32| (a - a.floor() - 0.5).abs();
        let cover = match self.shape {
            0 => {
                let tau = std::f32::consts::TAU;
                let (su, cu) = (tau * u).sin_cos();
                let (sv, cv) = (tau * v).sin_cos();
                // Dots sit in the middle of the cells.
                let f = 0.5 - (cu + cv) * 0.25;
                let at = tone * 256.0;
                let i = (at as usize).min(255);
                let levels = &*DOT_LEVELS;
                let level = mix(levels[i], levels[i + 1], at - i as f32);
                let slope = tau * 0.25 * su.hypot(sv);
                edge((f - level) / slope.max(1.2))
            }
            1 => edge(tone * 0.5 - off(v)),
            2 => {
                let half = (1.0 - (1.0 - tone).sqrt()) * 0.5;
                let (a, b) = (edge(half - off(u)), edge(half - off(v)));
                a + b - a * b
            }
            3 => {
                let half = tone.sqrt() * 0.5;
                edge(half - off(u)) * edge(half - off(v))
            }
            _ => {
                // Random grains a third of the spacing wide.
                let (gu, gv) = (u * 3.0 - 0.5, v * 3.0 - 0.5);
                let (i, j) = (gu.floor(), gv.floor());
                let grain = self.cell / 3.0 / soft;
                let step = |f: f32| ((f - 0.5) * grain.max(1.0) + 0.5).clamp(0.0, 1.0);
                let (tu, tv) = (step(gu - i), step(gv - j));
                let on = |a: i32, b: i32| {
                    f32::from(u8::from(unit(hash2(i as i32 + a, j as i32 + b, 77)) < tone))
                };
                mix(mix(on(0, 0), on(1, 0), tu), mix(on(0, 1), on(1, 1), tu), tv)
            }
        };
        mix(tone, cover, fine)
    }
}

/// Manga tone from brightness, or a print screen.
fn screentone(pic: &mut Picture, v: &Values, view: &View) {
    let density = v.f("density");
    let mode = v.choice("mode");
    let ink = v.color("color");
    let to = view.to_stage();
    let main = Screen::new(v, view, 0.0);
    // Cyan, magenta and yellow are turned against black so the dots do not beat.
    let print = [-30.0, 30.0, -45.0].map(|turn| Screen::new(v, view, turn));
    let w = pic.w;
    rows(pic.px, w, |y, row| {
        for (x, p) in row.iter_mut().enumerate() {
            if *p >> 24 == 0 {
                continue;
            }
            let [r, g, b, a] = straight(*p);
            let (sx, sy) = to.map(x as f32 + 0.5, y as f32 + 0.5);
            let tone = |t: f32| (t * density).clamp(0.0, 1.0);
            *p = match mode {
                0 | 1 => {
                    let cover = main.ink(sx, sy, tone(1.0 - luma(r, g, b))) * ink[3];
                    if mode == 0 {
                        premultiply([ink[0], ink[1], ink[2], a * cover])
                    } else {
                        let on = |k: usize| mix(1.0, ink[k], cover);
                        premultiply([on(0), on(1), on(2), a])
                    }
                }
                2 => {
                    let k = 1.0 - r.max(g).max(b);
                    let white = (1.0 - k).max(1e-4);
                    let black = main.ink(sx, sy, tone(k));
                    let c: [f32; 3] = std::array::from_fn(|i| {
                        let part = ((1.0 - [r, g, b][i] - k) / white).clamp(0.0, 1.0);
                        (1.0 - print[i].ink(sx, sy, tone(part))) * (1.0 - black)
                    });
                    premultiply([c[0], c[1], c[2], a])
                }
                _ => {
                    // The ink that, over white paper at this share, gives the
                    // art's colour back on average.
                    let t = 1.0 - r.min(g).min(b);
                    let cover = main.ink(sx, sy, tone(t));
                    let on = |c: f32| mix(1.0, 1.0 - (1.0 - c) / t.max(1e-4), cover);
                    premultiply([on(r), on(g), on(b), a])
                }
            };
        }
    });
}

// ---- Line finding ------------------------------------------------------------

/// Brightness over white paper, so the outline of a shape on nothing is found
/// too.
fn on_paper(pic: &Picture) -> Plane {
    pic.map(|c| {
        let [r, g, b, a] = unpack(c);
        (0.3 * r + 0.5 * g + 0.2 * b + (255.0 - a)) / 255.0
    })
}

/// Smooths texture but keeps strong edges (a guided filter with the plane as
/// its own guide). Large sizes work on a half-size copy, which looks the same
/// and costs a quarter.
fn flatten(plane: &mut Plane, view: &View, sigma: f32, contrast: f32) {
    if sigma < 0.3 || contrast <= 0.0 {
        return;
    }
    let half = Half::new(plane, view);
    let (small, k) = (half.field, 0.5);
    let shift = half.shift;
    let mut mean = small.clone();
    let mut square = Plane::from_fn(small.w, small.h, |x, y| small.data[y * small.w + x].powi(2));
    mean.blur(sigma * k, Edge::Clamp);
    square.blur(sigma * k, Edge::Clamp);
    let eps = contrast * contrast;
    let at = |i: usize| {
        let m = mean.data[i];
        let var = (square.data[i] - m * m).max(0.0);
        var / (var + eps)
    };
    let mut slope = Plane::from_fn(small.w, small.h, |x, y| at(y * small.w + x));
    let mut base = Plane::from_fn(small.w, small.h, |x, y| {
        let i = y * small.w + x;
        mean.data[i] * (1.0 - slope.data[i])
    });
    slope.blur(sigma * k, Edge::Clamp);
    base.blur(sigma * k, Edge::Clamp);
    let slope = Half { field: slope, shift };
    let base = Half { field: base, shift };
    let w = plane.w;
    rows(&mut plane.data, w, |y, row| {
        for (x, v) in row.iter_mut().enumerate() {
            let (px, py) = (x as f32 + 0.5, y as f32 + 0.5);
            *v = slope.sample(px, py) * *v + base.sample(px, py);
        }
    });
}

/// How strongly each pixel belongs to a drawn line: a difference of Gaussians,
/// which finds the dark side of edges and draws a dark line once, not twice.
fn find_lines(light: &Plane, sigma: f32, detail: f32) -> Plane {
    let mut near = light.clone();
    let mut far = light.clone();
    near.blur(sigma, Edge::Clamp);
    far.blur(sigma * 1.6, Edge::Clamp);
    let threshold = 0.004 + 0.07 * (1.0 - detail) * (1.0 - detail);
    Plane::from_fn(light.w, light.h, |x, y| {
        let i = y * light.w + x;
        smoothstep(threshold * 0.6, threshold * 1.7, far.data[i] - near.data[i])
    })
}

fn line_sigma(view: &View, thickness: f64) -> f32 {
    (length(view, thickness) * 0.7).max(0.5)
}

// ---- Extract lines -------------------------------------------------------------

fn extract_reach(v: &Values, view: &View) -> Reach {
    let clean = length(view, 1.0 + 4.0 * v.num("clean"));
    Reach::Pixels(line_sigma(view, v.num("thickness")) * 5.0 + clean * 6.0 + 4.0)
}

/// Line art from a photo or painting.
fn extract_lines(pic: &mut Picture, v: &Values, view: &View) {
    let clean = v.f("clean");
    let mut light = on_paper(pic);
    if clean > 0.0 {
        let sigma = length(view, 1.0 + 4.0 * v.num("clean"));
        flatten(&mut light, view, sigma, 0.16 * clean);
    }
    let lines = find_lines(&light, line_sigma(view, v.num("thickness")), v.f("detail"));
    let colour = v.color("color");
    let mode = v.choice("mode");
    let keep = view.keep_alpha;
    let w = pic.w;
    pic.each(|x, y, p| {
        let src = unpack(p);
        let mut line = lines.data[y * w + x] * colour[3];
        if keep {
            line *= src[3] / 255.0;
        }
        let ink: Rgba = [
            colour[0] * 255.0 * line,
            colour[1] * 255.0 * line,
            colour[2] * 255.0 * line,
            255.0 * line,
        ];
        let under: Rgba = match mode {
            0 => [0.0; 4],
            1 => [src[3]; 4],
            _ => src,
        };
        pack(std::array::from_fn(|k| ink[k] + under[k] * (1.0 - line)))
    });
}

// ---- Pencil --------------------------------------------------------------------

fn pencil_reach(v: &Values, view: &View) -> Reach {
    let lines = line_sigma(view, v.num("thickness")) * 5.0;
    Reach::Pixels(lines + length(view, v.num("soften")) * 6.0 + 4.0)
}

/// Straight colour with alpha, smoothed where it varies little (a guided
/// filter). Coloured pencils fill areas evenly but stop at clear borders.
fn soft_colour(pic: &Picture, view: &View, sigma: f32) -> Half<Stats> {
    // Made at half size straight from the pixels: a full-size table of these
    // would be 64 MB at 1080p.
    let half = Half::of(pic.w, pic.h, view, |x, y| {
        let [r, g, b, a] = unpack(pic.px[y * pic.w + x]).map(|v| v / 255.0);
        let k = if a > 0.0 { 1.0 / a } else { 0.0 };
        Stats([r, g, b, a, r * r * k, g * g * k, b * b * k, 0.0])
    });
    let (mut stats, shift, k) = (half.field, half.shift, 0.5);
    stats.blur(sigma * k, Edge::Clamp);
    // Each window says: keep this share of the pixel, and add this much.
    let mut fit: Field<Stats> = Field::from_fn(stats.w, stats.h, |x, y| {
        let s = stats.data[y * stats.w + x].0;
        let a = s[3].max(1e-5);
        let mean = [s[0] / a, s[1] / a, s[2] / a];
        let var: f32 = (0..3).map(|i| (s[4 + i] / a - mean[i] * mean[i]).max(0.0)).sum();
        let own = var / (var + 0.012);
        let add = (1.0 - own) * s[3];
        Stats([mean[0] * add, mean[1] * add, mean[2] * add, own * s[3], s[3], 0.0, 0.0, 0.0])
    });
    fit.blur(sigma * k, Edge::Clamp);
    Half { field: fit, shift }
}

/// The softened colour of the visible pixel `c` (straight) at `(x, y)`.
#[inline]
fn softened(fit: &Half<Stats>, c: Rgba, x: usize, y: usize) -> Rgba {
    let f = fit.sample(x as f32 + 0.5, y as f32 + 0.5).0;
    let a = f[4].max(1e-5);
    let tone = |i: usize| (f[i] + f[3] * c[i]) / a;
    [tone(0), tone(1), tone(2), c[3]]
}

/// Parallel pencil strokes at a stage place: 1 on a stroke. Each stroke wavers
/// and varies in pressure along its length.
fn strokes(
    table: &[f32],
    (sx, sy): (f32, f32),
    dir: (f32, f32),
    period: f32,
    per: f32,
    tone: f32,
) -> f32 {
    if tone <= 0.0 {
        return 0.0;
    }
    let u = (sx * dir.0 + sy * dir.1) / period;
    let mut v = (sy * dir.0 - sx * dir.1) / period;
    let cell = period * per;
    let width = 0.75 * tone.min(1.0);
    if cell < 2.0 {
        return width;
    }
    v += 0.2 * noise_at(table, u * 0.16, v * 0.7);
    let k = v.floor();
    let off = (v - k - 0.5).abs();
    let cover = ((width * 0.5 - off) * cell + 0.5).clamp(0.0, 1.0);
    let shift = unit(hash2(k as i32, 0, 41)) * 17.0;
    let press = 0.8 + 0.5 * noise_at(table, u * 0.13 + shift, k * 0.37 + 9.5);
    mix(width, cover, smoothstep(2.0, 3.5, cell)) * press.clamp(0.0, 1.0)
}

/// Paper tooth in about -1..1.
fn tooth(table: &[f32], sx: f32, sy: f32) -> f32 {
    noise_at(table, sx * 0.62, sy * 0.62) + 0.6 * noise_at(table, sx * 0.23 + 7.3, sy * 0.23)
}

/// Pencil lines, hatching in the shadows and paper grain over soft colour.
fn pencil(pic: &mut Picture, v: &Values, view: &View) {
    let mode = v.choice("mode");
    let strength = if mode == 1 { 0.0 } else { v.f("lines") };
    let (hatch, grain, soften) = (v.f("hatching"), v.f("grain"), length(view, v.num("soften")));
    if mode != 2 && strength <= 0.0 && hatch <= 0.0 && grain <= 0.0 && soften <= 0.0 {
        return;
    }
    let lines = (strength > 0.0).then(|| {
        let light = on_paper(pic);
        find_lines(&light, line_sigma(view, v.num("thickness")), 0.6)
    });
    let colour = (mode != 2 && soften > 0.0).then(|| soft_colour(pic, view, soften));
    let to = view.to_stage();
    let per = view.ppu as f32;
    let angle = v.num("angle").to_radians();
    let first = (angle.cos() as f32, angle.sin() as f32);
    let second = ((angle + 1.4).cos() as f32, (angle + 1.4).sin() as f32);
    let period = 4.0 + 2.0 * v.f("thickness");
    let table = NOISE.as_slice();
    let w = pic.w;
    rows(pic.px, w, |y, row| {
        for (x, p) in row.iter_mut().enumerate() {
            if *p >> 24 == 0 {
                continue;
            }
            let i = y * w + x;
            let src = straight(*p);
            let c = colour.as_ref().map_or(src, |f| softened(f, src, x, y));
            let (sx, sy) = to.map(x as f32 + 0.5, y as f32 + 0.5);
            let paper = if grain > 0.0 { tooth(table, sx, sy) } else { 0.0 };
            let dark = 1.0 - luma(c[0], c[1], c[2]);
            let mut shade = 0.0;
            if hatch > 0.0 {
                let one =
                    strokes(table, (sx, sy), first, period, per, smoothstep(0.12, 0.85, dark));
                let two = strokes(table, (sx, sy), second, period, per, smoothstep(0.5, 1.0, dark));
                shade = (one + two - one * two) * hatch;
            }
            // Graphite catches on the high points of the paper.
            let rough = (1.0 - grain * 0.7 * (0.5 - paper).clamp(0.0, 1.0)).clamp(0.0, 1.0);
            let line = lines.as_ref().map_or(0.0, |l| l.data[i]) * strength * rough;
            let shade = shade * rough;
            *p = if mode == 2 {
                let ink = line + shade * 0.8 * (1.0 - line);
                premultiply([0.16, 0.16, 0.18, ink * src[3]])
            } else {
                let tone = |c: f32| {
                    // Coloured pencil leaves paper showing in its grain.
                    let c = c + (1.0 - c) * (grain * 0.45 * (paper + 0.25)).clamp(0.0, 1.0);
                    let c = c * (1.0 - grain * 0.18 * (-paper).clamp(0.0, 1.0));
                    let c = c * (1.0 - 0.6 * shade);
                    mix(c, 0.13, line)
                };
                premultiply([tone(c[0]), tone(c[1]), tone(c[2]), src[3]])
            };
        }
    });
}

// ---- Painting --------------------------------------------------------------------

/// Sums that are averaged together: colour, alpha and their squares.
#[derive(Clone, Copy, Default)]
struct Stats([f32; 8]);
impl Cell for Stats {
    #[inline]
    fn add(self, o: Stats) -> Stats {
        Stats(std::array::from_fn(|i| self.0[i] + o.0[i]))
    }
    #[inline]
    fn sub(self, o: Stats) -> Stats {
        Stats(std::array::from_fn(|i| self.0[i] - o.0[i]))
    }
    #[inline]
    fn mul(self, k: f32) -> Stats {
        Stats(std::array::from_fn(|i| self.0[i] * k))
    }
}

fn painting_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(length(view, v.num("radius")) * 2.0 + 4.0)
}

/// One place under the brush, and the two of the eight sectors that share it.
struct Tap {
    x: f32,
    y: f32,
    sector: [usize; 2],
    share: [f32; 2],
}

/// Places spread over a round brush of radius 1: the middle and three rings.
/// The sectors overlap smoothly, so the patches have no facets.
fn brush() -> Vec<Tap> {
    let mut taps = Vec::new();
    for (radius, count) in [(0.0f32, 1), (0.34, 7), (0.66, 12), (0.95, 17)] {
        for i in 0..count {
            let turn = i as f32 / count as f32;
            let (s, c) = (turn * std::f32::consts::TAU).sin_cos();
            let at = turn * 8.0;
            let (k, part) = (at as usize % 8, at - at.floor());
            let fall = (-1.4 * radius * radius).exp();
            taps.push(Tap {
                x: c * radius,
                y: s * radius,
                sector: [k, (k + 1) % 8],
                share: [(1.0 - part) * fall, part * fall],
            });
        }
    }
    taps
}

/// An anisotropic Kuwahara filter: each pixel takes the colour of the calmest
/// sectors of an ellipse around it, so areas turn into patches and edges stay
/// hard. The ellipse is stretched along the local forms, like a brush stroke.
fn painting(pic: &mut Picture, v: &Values, view: &View) {
    let radius = length(view, v.num("radius")).min(400.0);
    let (sharp, steps) = (v.f("sharpness"), v.f("colours").round());
    if radius < 0.5 {
        return;
    }
    let (w, h) = (pic.w, pic.h);
    // A big brush reads a smoothed copy, so its few places leave no speckle.
    let mut src = pic.to_field();
    src.blur((radius / 9.0 - 0.3).max(0.0), Edge::Clamp);

    // A square with nothing but its own colour around it is flat; without
    // colour steps it stays as it is.
    let around = 3.0 * (radius / 9.0 - 0.3).max(0.0) + radius + 3.0;
    let calm = (steps < 1.0).then(|| pic.calm(around as usize));
    let across = w.div_ceil(CALM);

    // The structure tensor tells which way the forms run.
    let light = Half::new(&on_paper(pic), view);
    let shift = light.shift;
    let light = light.field;
    let mut tensor: Field<Rgba> = Field::from_fn(light.w, light.h, |x, y| {
        let (x, y) = (x as i32, y as i32);
        let at = |i: i32, j: i32| light.at(x + i, y + j, Edge::Clamp);
        let gx = at(1, -1) + 2.0 * at(1, 0) + at(1, 1) - at(-1, -1) - 2.0 * at(-1, 0) - at(-1, 1);
        let gy = at(-1, 1) + 2.0 * at(0, 1) + at(1, 1) - at(-1, -1) - 2.0 * at(0, -1) - at(1, -1);
        [gx * gx, gy * gy, gx * gy, 0.0]
    });
    tensor.blur((radius * 0.18).max(0.5), Edge::Clamp);
    let tensor = Half { field: tensor, shift };

    let taps = brush();
    let power = 2.0 + 6.0 * sharp;
    // What each place adds to a sector, worked out once.
    let adds: Field<Stats> = Field::from_fn(w, h, |x, y| {
        let [r, g, b, a] = src.data[y * w + x];
        // The blur leaves tiny remains on clear ground.
        if a < 0.5 {
            return Stats::default();
        }
        let [r, g, b] = [r, g, b].map(|v| (v / a).clamp(0.0, 1.0));
        let a = a / 255.0;
        Stats([r * a, g * a, b * a, a, r * r * a, g * g * a, b * b * a, 0.0])
    });
    // The place `(dx, dy)` away from the middle of a pixel. Rounded from the
    // offset alone, so it does not depend on where the pixel is.
    let at = |x: usize, y: usize, dx: f32, dy: f32| {
        let step = |d: f32| (d + 0.5).floor() as isize;
        let i = (x as isize + step(dx)).clamp(0, w as isize - 1) as usize;
        let j = (y as isize + step(dy)).clamp(0, h as isize - 1) as usize;
        j * w + i
    };
    pic.each(|x, y, p| {
        if p >> 24 == 0 || calm.as_ref().is_some_and(|c| c[y / CALM * across + x / CALM]) {
            return p;
        }
        let (px, py) = (x as f32 + 0.5, y as f32 + 0.5);
        let own = straight(p);
        // Flat surroundings stay as they are, which is most of a drawing.
        let here = src.data[y * w + x];
        let far = radius * 0.95;
        let flat = [(-1.0, 0.0), (1.0, 0.0), (0.0, -1.0), (0.0, 1.0), (-0.7, -0.7)]
            .iter()
            .chain([(0.7, -0.7), (-0.7, 0.7), (0.7, 0.7), (0.5, 0.0), (0.0, 0.5)].iter())
            .all(|&(dx, dy)| {
                let c = src.data[at(x, y, dx * far, dy * far)];
                (0..4).all(|k| (c[k] - here[k]).abs() < 2.5)
            });
        let mut c = if flat {
            own
        } else {
            let t = tensor.sample(px, py);
            let (diff, both) = (t[0] - t[1], 2.0 * t[2]);
            let spread = diff.hypot(both);
            let strong = (spread / (t[0] + t[1] + 1e-4)).min(1.0);
            // The forms run across the strongest change. Where nothing
            // changes the brush lies level.
            let (ax, ay) = (1e-3 - diff, -both);
            let len = ax.hypot(ay);
            let (cos2, sin2) = if len > 1e-9 { (ax / len, ay / len) } else { (1.0, 0.0) };
            let cos = (0.5 * (1.0 + cos2)).max(0.0).sqrt();
            let sin = (0.5 * (1.0 - cos2)).max(0.0).sqrt().copysign(sin2);
            let long = radius * (1.0 + 0.6 * strong);
            let short = radius / (1.0 + 0.6 * strong);
            let sums = widest(|| {
                let mut sums = [Stats::default(); 8];
                for tap in &taps {
                    let (u, v) = (tap.x * long, tap.y * short);
                    let add = adds.data[at(x, y, u * cos - v * sin, u * sin + v * cos)];
                    for (&k, &share) in tap.sector.iter().zip(&tap.share) {
                        sums[k & 7] = sums[k & 7].add(add.mul(share));
                    }
                }
                sums
            });
            let mut seen = [([0.0f32; 3], f32::MAX); 8];
            let mut calm = f32::MAX;
            for (slot, &Stats(s)) in seen.iter_mut().zip(&sums) {
                // An almost empty sector would look calm and win.
                if s[3] < 0.25 {
                    continue;
                }
                let mean = [s[0] / s[3], s[1] / s[3], s[2] / s[3]];
                let var: f32 = (0..3).map(|c| (s[4 + c] / s[3] - mean[c] * mean[c]).max(0.0)).sum();
                calm = calm.min(var + 4e-4);
                *slot = (mean, var + 4e-4);
            }
            let mut sum = [0.0f32; 4];
            for (mean, var) in seen.iter().filter(|s| s.1 < f32::MAX) {
                let weight = (calm / var).powf(power);
                for c in 0..3 {
                    sum[c] += mean[c] * weight;
                }
                sum[3] += weight;
            }
            if sum[3] > 0.0 {
                [sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3], own[3]]
            } else {
                own
            }
        };
        if steps >= 1.0 {
            let n = steps.max(2.0) - 1.0;
            let old = luma(c[0], c[1], c[2]);
            // Flat steps with a narrow smooth border.
            let at = old * n;
            let new = (at.floor() + smoothstep(0.4, 0.6, at - at.floor())) / n;
            let shift = new - old;
            c = [c[0] + shift, c[1] + shift, c[2] + shift, c[3]];
        } else if flat {
            return p;
        }
        premultiply(c)
    });
}

// ---- Watercolour edge --------------------------------------------------------------

fn watercolour_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(length(view, v.num("width")) * 3.0 + 4.0)
}

/// Pigment gathers where a wet area ends: at the outline of the shape and,
/// more weakly, where one colour meets another.
fn watercolour_edge(pic: &mut Picture, v: &Values, view: &View) {
    let width = length(view, v.num("width"));
    let (darkness, lighten) = (v.f("darkness"), v.f("lighten"));
    if darkness <= 0.0 && lighten <= 0.0 {
        return;
    }
    let (soft, uneven, seed) = (v.f("softness"), v.f("unevenness"), v.seed());
    let sigma = (width * 0.55).max(0.4);
    let mut around = Half::new(&pic.to_field(), view);
    around.field.blur(sigma * 0.5, Edge::Clamp);
    let to = view.to_stage();
    let blot = v.f("width") * 2.0 + 8.0;
    let (lo, hi) = (0.4 * (1.0 - soft), 0.6 + 0.4 * soft);
    let table = NOISE.as_slice();
    let shift = (unit(hash(seed)) * 32.0, unit(hash(seed ^ 0x5555)) * 32.0);
    let w = pic.w;
    rows(pic.px, w, |y, row| {
        for (x, p) in row.iter_mut().enumerate() {
            if *p >> 24 == 0 {
                continue;
            }
            let c = straight(*p);
            let (sx, sy) = to.map(x as f32 + 0.5, y as f32 + 0.5);
            let (mut qx, mut qy) = (x as f32 + 0.5, y as f32 + 0.5);
            let (mut swell, mut fleck) = (0.0, 0.0);
            if uneven > 0.0 {
                let (nx, ny) = (sx / blot + shift.0, sy / blot + shift.1);
                swell = noise_at(table, nx, ny) * 1.3;
                fleck = noise_at(table, sx / 3.0 + shift.1, sy / 3.0 + shift.0);
                let shake = noise_at(table, nx * 2.3 + 11.0, ny * 2.3);
                qx += shake * uneven * width * 0.5;
                qy += swell * uneven * width * 0.5;
            }
            let b = around.sample(qx, qy);
            // Half of the surroundings are empty at a straight outline.
            let outline = (2.0 * (1.0 - b[3] / 255.0 / c[3].max(0.01))).clamp(0.0, 1.0);
            let a = b[3].max(1.0);
            let step = (0..3).map(|i| (b[i] / a - c[i]).powi(2)).sum::<f32>().sqrt();
            let seam = (step * 1.4).min(1.0) * 0.7;
            let rim = outline.max(seam) * (1.0 + uneven * 0.9 * swell);
            let rim = smoothstep(lo, hi, rim);
            let gather = (darkness * rim * (1.0 + uneven * 0.7 * fleck)).clamp(0.0, 1.0);
            let pale = (lighten * (1.0 - rim) * (1.0 + uneven * 1.2 * swell)).clamp(0.0, 1.0);
            let tone = |c: f32| {
                let c = c + (1.0 - c) * pale * 0.6;
                // Thicker pigment deepens the colour before it blackens it.
                let deep = c * c * 0.75;
                mix(c, deep, gather)
            };
            *p = premultiply([tone(c[0]), tone(c[1]), tone(c[2]), c[3]]);
        }
    });
}

// ---- Rough edges -------------------------------------------------------------------

fn rough_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(length(view, v.num("amount")) * 1.8 + 3.0)
}

fn rough_moves(v: &Values) -> bool {
    v.num("rate") >= 0.5 && v.num("amount") > 0.0
}

/// `Field::sample` with the edge repeated, read from the pixels themselves.
#[inline]
fn bilinear(px: &[u32], w: usize, h: usize, x: f32, y: f32) -> Rgba {
    if !(x.abs() < 1e7 && y.abs() < 1e7) {
        return [0.0; 4];
    }
    let (x, y) = (x - 0.5, y - 0.5);
    let (fx, fy) = (x.floor(), y.floor());
    let (tx, ty) = (x - fx, y - fy);
    let (ix, iy) = (fx as i32, fy as i32);
    let at = |i: i32, j: i32| {
        unpack(px[j.clamp(0, h as i32 - 1) as usize * w + i.clamp(0, w as i32 - 1) as usize])
    };
    let top = at(ix, iy).mul(1.0 - tx).add(at(ix + 1, iy).mul(tx));
    let below = at(ix, iy + 1).mul(1.0 - tx).add(at(ix + 1, iy + 1).mul(tx));
    top.mul(1.0 - ty).add(below.mul(ty))
}

/// Shakes the art with noise fixed to the stage. With a rate the noise is
/// drawn anew a few times a second, the "boil" of hand-drawn animation.
fn rough_edges(pic: &mut Picture, v: &Values, view: &View) {
    let amount = v.f("amount");
    if length(view, v.num("amount")) < 0.01 {
        return;
    }
    let (scale, rate, seed) = (v.f("scale"), v.f("rate").round(), v.seed());
    let drawing = if rate > 0.0 { (view.seconds() * rate + 1e-3).floor() } else { 0.0 };
    let to = view.to_stage();
    // The noise is smooth, so it is computed on a grid and read in between.
    let fine = 1.0 / (view.ppu as f32).max(1e-3);
    let step = (scale / 10.0).max(fine);
    let Some(grid) = Lattice::new(&to, pic.w, pic.h, step, step) else { return };
    let m = view.to_pixel.map(|v| v as f32);
    let limit = amount * 1.7;
    // No pixel is moved further than this, and a pixel whose surroundings are
    // all its own colour looks the same wherever it is read from: nothing has
    // to be worked out there.
    let reach = (limit * (m[0].abs() + m[2].abs()).max(m[1].abs() + m[3].abs())).min(1e5);
    let calm = pic.calm(reach.ceil() as usize + 2);
    let (w, h, across) = (pic.w, pic.h, pic.w.div_ceil(CALM));
    // The grid places that some other pixel reads.
    let mut wanted = vec![false; grid.w * grid.h];
    for (i, _) in calm.iter().enumerate().filter(|(_, calm)| !**calm) {
        let (x, y) = ((i % across) * CALM, (i / across) * CALM);
        let mut b = [f32::MAX, f32::MAX, f32::MIN, f32::MIN];
        for (px, py) in [(x, y), (x + CALM, y), (x, y + CALM), (x + CALM, y + CALM)] {
            let (sx, sy) = to.map(px.min(w) as f32, py.min(h) as f32);
            let (gx, gy) = (sx / step - grid.x0 as f32, sy / step - grid.y0 as f32);
            b = [b[0].min(gx), b[1].min(gy), b[2].max(gx), b[3].max(gy)];
        }
        let from = |v: f32| (v.floor() - 1.0).max(0.0) as usize;
        let until = |v: f32, n: usize| ((v.floor() + 3.0).max(0.0) as usize).min(n);
        for gy in from(b[1])..until(b[3], grid.h) {
            wanted[gy * grid.w + from(b[0])..gy * grid.w + until(b[2], grid.w)].fill(true);
        }
    }
    // Three sizes of noise on top of each other (as `fractal`), for each of the
    // two directions, along the rows of the grid.
    let z = (drawing % 9973.0) as i32;
    let mut offsets: Field<Rgba> = Field::new(grid.w, grid.h);
    rows(&mut offsets.data, grid.w, |j, row| {
        let y = (grid.y0 + j as i32) as f32 * step / scale;
        let mut squares = [[Square::default(); 3]; 2];
        for (i, out) in row.iter_mut().enumerate() {
            if !wanted[j * grid.w + i] {
                continue;
            }
            let x = (grid.x0 + i as i32) as f32 * step / scale;
            for (k, part) in [0u32, 7919].into_iter().enumerate() {
                let (mut sum, mut weight, mut total, mut size) = (0.0, 1.0, 0.0, 1.0);
                for (o, square) in squares[k].iter_mut().enumerate() {
                    let s = seed.wrapping_add(part).wrapping_add(o as u32 * 1013);
                    sum += weight * square.perlin(x * size, y * size, z, s);
                    total += weight;
                    weight *= 0.55;
                    size *= 2.0;
                }
                out[k] = sum / total * amount * 1.7;
            }
        }
    });
    let src = pic.px.to_vec();
    pic.each(|x, y, p| {
        if calm[y / CALM * across + x / CALM] {
            return p;
        }
        let (px, py) = (x as f32 + 0.5, y as f32 + 0.5);
        let (sx, sy) = to.map(px, py);
        let gx = sx / step - grid.x0 as f32 + 0.5;
        let gy = sy / step - grid.y0 as f32 + 0.5;
        let d = offsets.sample(gx, gy, Edge::Clamp);
        let (dx, dy) = (d[0].clamp(-limit, limit), d[1].clamp(-limit, limit));
        pack(bilinear(&src, w, h, px + m[0] * dx + m[2] * dy, py + m[1] * dx + m[3] * dy))
    });
}

// ---- Line width --------------------------------------------------------------------

fn line_radius(v: &Values, view: &View) -> f32 {
    (length(view, v.num("amount").abs()) * 0.5).min(200.0)
}

fn line_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(line_radius(v, view) + 3.0)
}

/// The largest item within `n` places on each side, for every place, in a few
/// steps per place whatever `n` is.
fn sliding_max(src: &[u64], n: usize, out: &mut [u64], ahead: &mut Vec<u64>) {
    let (len, size) = (src.len(), 2 * n + 1);
    // `out` first holds the running maximum from each block start.
    ahead.clear();
    ahead.resize(len, 0);
    let mut run = 0;
    for (i, &v) in src.iter().enumerate() {
        run = if i % size == 0 { v } else { run.max(v) };
        ahead[i] = run;
    }
    let mut back = vec![0; len];
    for i in (0..len).rev() {
        run = if i % size == size - 1 || i == len - 1 { src[i] } else { run.max(src[i]) };
        back[i] = run;
    }
    for (i, o) in out.iter_mut().enumerate() {
        let (lo, hi) = (i.saturating_sub(n), (i + n).min(len - 1));
        *o = if lo / size == hi / size {
            // The window is inside one block: only at the two ends.
            if lo == 0 { ahead[hi] } else { back[lo] }
        } else {
            back[lo].max(ahead[hi])
        };
    }
}

/// Grows or shrinks lines with a round brush: every pixel takes the strongest
/// pixel under the brush, with the brush edge counted in part.
fn line_width(pic: &mut Picture, v: &Values, view: &View) {
    let r = line_radius(v, view);
    if r < 0.01 {
        return;
    }
    let thicker = v.num("amount") > 0.0;
    let by_light = v.choice("source") == 1;
    let (w, h) = (pic.w, pic.h);
    // Strength above, colour below, so the larger number wins.
    let items: Vec<u64> = pic
        .px
        .iter()
        .map(|&c| {
            let [r, g, b, a] = unpack(c);
            let light = 0.3 * r + 0.5 * g + 0.2 * b;
            let key = if by_light {
                ((255.0 - (light + 255.0 - a)) * 256.0).clamp(0.0, 65535.0) as u64
            } else {
                // More cover wins, then the darker ink: outlines lead.
                let dark = if a > 0.0 { 255.0 - light * 255.0 / a } else { 0.0 };
                (a as u64) << 8 | dark.clamp(0.0, 255.0) as u64
            };
            let key = if thicker { key } else { 65535 - key };
            key << 32 | u64::from(c)
        })
        .collect();
    let blend = |a: u64, b: u64, t: f32| -> u64 {
        if b <= a || t <= 0.0 {
            return a;
        }
        let (ka, kb) = ((a >> 32) as f32, (b >> 32) as f32);
        let (ca, cb) = (unpack(a as u32), unpack(b as u32));
        let c = pack(std::array::from_fn(|i| mix(ca[i], cb[i], t)));
        (mix(ka, kb, t) as u64) << 32 | u64::from(c)
    };
    let tall = (r + 0.5).floor() as i32;
    let blocks = rayon::current_num_threads().max(1);
    let block = h.div_ceil(blocks).max(8);
    let mut out = vec![0u64; w * h];
    use rayon::prelude::*;
    out.par_chunks_mut(block * w).enumerate().for_each(|(b, lines)| {
        let (mut wide, mut ahead) = (vec![0u64; w], Vec::new());
        for (i, line) in lines.chunks_exact_mut(w).enumerate() {
            let y = (b * block + i) as i32;
            line.copy_from_slice(&items[y as usize * w..][..w]);
            for dy in -tall..=tall {
                let chord = ((r + 0.5).powi(2) - (dy * dy) as f32).max(0.0).sqrt() - 0.5;
                if chord <= -0.5 {
                    continue;
                }
                if y + dy < 0 || y + dy >= h as i32 {
                    continue;
                }
                let from = (y + dy) as usize;
                let row = &items[from * w..][..w];
                let n = chord.floor();
                let part = chord - n;
                if n < 0.0 {
                    for x in 0..w {
                        line[x] = line[x].max(blend(line[x], row[x], part));
                    }
                    continue;
                }
                let n = (n as usize).min(w);
                sliding_max(row, n, &mut wide, &mut ahead);
                for x in 0..w {
                    let mut best = wide[x];
                    let left = x.checked_sub(n + 1).map_or(0, |i| row[i]);
                    let right = row.get(x + n + 1).copied().unwrap_or(0);
                    best = blend(best, left.max(right), part);
                    line[x] = line[x].max(best);
                }
            }
        }
    });
    pic.each(|x, y, _| out[y * w + x] as u32);
}

// ---- Pixel art ---------------------------------------------------------------------

fn pixel_reach(v: &Values, view: &View) -> Reach {
    Reach::Pixels(length(view, v.num("size")) * 1.5 + 3.0)
}

/// The ordered-dither threshold of a cell, spread evenly in -0.5..0.5.
fn bayer(x: i32, y: i32) -> f32 {
    let mut v = 0;
    for bit in 0..3 {
        let (a, b) = ((x >> bit) & 1, (y >> bit) & 1);
        v = v << 2 | (a ^ b) << 1 | b;
    }
    (v as f32 + 0.5) / 64.0 - 0.5
}

/// Large pixels on a stage grid, few colour steps and ordered dithering.
fn pixel_art(pic: &mut Picture, v: &Values, view: &View) {
    let size = v.f("size");
    let cell = length(view, v.num("size"));
    let (levels, dither, hard) = (v.f("levels").round().max(2.0), v.f("dither"), v.flag("hard"));
    let to = view.to_stage();
    // A block is never smaller than one pixel.
    let size = if cell < 1.0 { size / cell.max(1e-3) } else { size };
    let cell = cell.max(1.0);
    let Some(grid) = Lattice::new(&to, pic.w, pic.h, size, size) else { return };
    let spots = spots_of(pic.w, pic.h, |x, y| {
        let (sx, sy) = to.map(x as f32 + 0.5, y as f32 + 0.5);
        let own = grid.index((sx / size).floor() as i32, (sy / size).floor() as i32);
        Spot { own, next: own, border: cell }
    });
    let n = levels - 1.0;
    let colours: Vec<u32> = cell_means(pic, &spots, grid.len())
        .into_iter()
        .enumerate()
        .map(|(k, m)| {
            if m[3] <= 0.0 {
                return 0;
            }
            let (x, y) = (grid.x0 + (k % grid.w) as i32, grid.y0 + (k / grid.w) as i32);
            let shift = bayer(x, y) * dither;
            let step = |c: f32| ((c / m[3] * n + 0.5 + shift).floor() / n).clamp(0.0, 1.0);
            let alpha = if hard { f32::from(u8::from(m[3] >= 127.5)) } else { m[3] / 255.0 };
            premultiply([step(m[0]), step(m[1]), step(m[2]), alpha])
        })
        .collect();
    let w = pic.w;
    pic.each(|x, y, _| colours[spots[y * w + x].own as usize]);
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::apply;

    /// A soft-edged disc with a dark line across it.
    fn art(w: usize, h: usize) -> Vec<u32> {
        (0..w * h)
            .map(|i| {
                let (x, y) = ((i % w) as f32, (i / w) as f32);
                let (dx, dy) = (x - w as f32 / 2.0, y - h as f32 / 2.0);
                let a = (h as f32 * 0.3 - dx.hypot(dy) + 0.5).clamp(0.0, 1.0);
                let line = if dy.abs() < 2.0 { 0.1 } else { 1.0 };
                premultiply([0.9 * line, 0.5 * line, (x / w as f32) * line, a])
            })
            .collect()
    }

    fn fx(id: &str) -> &'static Fx {
        EFFECTS.iter().find(|f| f.id == id).expect("a known effect")
    }

    /// The default values with some of them changed.
    fn with(fx: &Fx, set: &[(&str, f64)]) -> Vec<f64> {
        use crate::catalog::ParamKind;
        fx.params
            .iter()
            .map(|p| {
                let given = set.iter().find(|s| s.0 == p.key).map(|s| s.1);
                given.unwrap_or(match p.kind {
                    ParamKind::Number { default, .. } => default,
                    ParamKind::Color(c) => f64::from(c),
                    ParamKind::Flag(b) => f64::from(u8::from(b)),
                    ParamKind::Choice(_, i) => f64::from(i),
                    _ => 0.0,
                })
            })
            .collect()
    }

    fn run(id: &str, set: &[(&str, f64)], w: usize, h: usize, view: View) -> Vec<u32> {
        let fx = fx(id);
        let values = with(fx, set);
        let mut px = art(w, h);
        apply(fx, &mut Picture { px: &mut px, w, h }, &Values::new(fx, &values), &view);
        px
    }

    #[test]
    fn neutral_settings_change_nothing() {
        let (w, h) = (90, 70);
        let view = View::centred(w, h);
        let neutral: [(&str, &[(&str, f64)]); 5] = [
            ("mosaic", &[("size", 1.0)]),
            ("roughEdges", &[("amount", 0.0)]),
            ("lineWidth", &[("amount", 0.0)]),
            ("watercolourEdge", &[("darkness", 0.0), ("lighten", 0.0)]),
            ("pencil", &[("lines", 0.0), ("hatching", 0.0), ("grain", 0.0), ("soften", 0.0)]),
        ];
        for (id, set) in neutral {
            assert!(run(id, set, w, h, view) == art(w, h), "{id}");
        }
    }

    #[test]
    fn every_mode_gives_valid_colour_at_any_size() {
        use crate::catalog::ParamKind;
        for fx in EFFECTS {
            for p in fx.params {
                let ParamKind::Choice(names, _) = p.kind else { continue };
                for mode in 0..names.len() {
                    for (w, h) in [(1, 1), (33, 1), (1, 33), (64, 48)] {
                        let px = run(fx.id, &[(p.key, mode as f64)], w, h, View::centred(w, h));
                        for c in px {
                            let [r, g, b, a] = unpack(c);
                            assert!(r.max(g).max(b) <= a, "{} {mode} {c:08x}", fx.id);
                        }
                    }
                }
            }
        }
    }

    /// Zooming the view must not change the picture, only its sharpness.
    #[test]
    fn double_scale_looks_the_same() {
        let (w, h) = (96, 80);
        let one = View::centred(w, h);
        let two = View { ppu: 2.0, to_pixel: [2.0, 0.0, 0.0, 2.0, w as f64, h as f64], ..one };
        for fx in EFFECTS {
            let small = run(fx.id, &[], w, h, one);
            // The same art drawn at twice the size.
            let source = art(w, h);
            let mut big: Vec<u32> =
                (0..4 * w * h).map(|i| source[i / (4 * w) * w + i % (2 * w) / 2]).collect();
            let values = with(fx, &[]);
            let mut pic = Picture { px: &mut big, w: 2 * w, h: 2 * h };
            apply(fx, &mut pic, &Values::new(fx, &values), &two);
            // Means of 8 by 8 stage blocks.
            let mean = |px: &[u32], w: usize, n: usize, bx: usize, by: usize| -> f32 {
                (0..n * n)
                    .map(|k| unpack(px[(by * n + k / n) * w + bx * n + k % n])[1])
                    .sum::<f32>()
                    / (n * n) as f32
            };
            let off: f32 = (0..(w / 8) * (h / 8))
                .map(|i| {
                    let (x, y) = (i % (w / 8), i / (w / 8));
                    (mean(&small, w, 8, x, y) - mean(&big, 2 * w, 16, x, y)).abs()
                })
                .sum::<f32>()
                / ((w / 8) * (h / 8)) as f32;
            assert!(off < 7.0, "{}: {off}", fx.id);
        }
    }

    #[test]
    fn defaults_change_the_art() {
        let (w, h) = (120, 100);
        for fx in EFFECTS {
            let px = run(fx.id, &[], w, h, View::centred(w, h));
            let changed = px.iter().zip(art(w, h)).filter(|(a, b)| **a != *b).count();
            assert!(changed > 60, "{}: {changed}", fx.id);
        }
    }

    #[test]
    fn line_width_moves_the_outline_by_half_the_change() {
        let (w, h) = (90, 70);
        let area = |amount: f64| -> f32 {
            let px = run("lineWidth", &[("amount", amount)], w, h, View::centred(w, h));
            px.iter().map(|&c| unpack(c)[3] / 255.0).sum()
        };
        let radius = |a: f32| (a / std::f32::consts::PI).sqrt();
        let still = radius(area(0.0));
        for amount in [-6.0, -1.0, 1.0, 6.0] {
            let moved = radius(area(amount)) - still;
            assert!((moved - amount as f32 / 2.0).abs() < 0.35, "{amount}: {moved}");
        }
    }

    #[test]
    fn a_sliding_maximum_matches_the_plain_one() {
        let src: Vec<u64> = (0..57u32).map(|i| u64::from(hash(i) % 1000)).collect();
        let mut out = vec![0; src.len()];
        let mut ahead = Vec::new();
        for n in [0, 1, 2, 5, 13, 56, 80] {
            sliding_max(&src, n, &mut out, &mut ahead);
            for (i, &got) in out.iter().enumerate() {
                let want = src[i.saturating_sub(n)..(i + n + 1).min(src.len())].iter().max();
                assert_eq!(Some(&got), want, "n {n} at {i}");
            }
        }
    }

    #[test]
    fn the_boil_holds_each_drawing_and_then_changes() {
        let (w, h) = (90, 70);
        let at = |frame: f64| {
            let view = View { frame, ..View::centred(w, h) };
            run("roughEdges", &[("rate", 8.0)], w, h, view)
        };
        // Eight drawings a second at 24 frames: three frames each.
        assert!(at(0.0) == at(2.0));
        assert!(at(2.0) != at(3.0));
        let fx = fx("roughEdges");
        assert!((fx.moves)(&Values::new(fx, &with(fx, &[("rate", 8.0)]))));
        assert!(!(fx.moves)(&Values::new(fx, &with(fx, &[]))));
    }
}
