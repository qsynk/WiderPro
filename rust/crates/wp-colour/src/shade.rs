//! A first proposal for shade and light on flat colours. Each area of one
//! colour is blown up like a balloon: a circle becomes a ball, a long shape a
//! rounded one. The light then falls on these forms, as an artist imagines them.

use rayon::prelude::*;

/// The long side of the picture the forms are worked out in.
const FINE: usize = 448;
/// How high the light stands over the page.
const RISE: f64 = 0.62;

/// Shade and light for flat areas. Both are premultiplied: black with alpha, and
/// white with alpha. `angle` runs clockwise from the right, in degrees.
pub fn shade(
    pixels: &[u32],
    width: usize,
    angle: f64,
    steps: usize,
    soft: bool,
) -> Option<(Vec<u32>, Vec<u32>)> {
    let n = pixels.len();
    if width == 0
        || n == 0
        || n > super::LIMIT
        || n % width != 0
        || !(1..=64).contains(&steps)
        || !angle.is_finite()
    {
        return None;
    }
    let height = n / width;
    let forms = Forms::new(pixels, width, height);
    let turn = angle.to_radians();
    let flat = libm::sqrt(1.0 - RISE * RISE);
    let lit = forms.lit([libm::cos(turn) * flat, libm::sin(turn) * flat, RISE]);

    let mut dark = vec![0u32; n];
    let mut light = vec![0u32; n];
    const ROWS: usize = 32;
    dark.par_chunks_mut(width * ROWS).zip(light.par_chunks_mut(width * ROWS)).enumerate().for_each(
        |(part, (dark, light))| {
            let row = |y: usize| -> Vec<f32> {
                let y = y.min(height - 1);
                (0..width).map(|x| forms.at(&lit, pixels, width, x, y)).collect()
            };
            let mut below = row(part * ROWS);
            for (i, (dark, light)) in
                dark.chunks_mut(width).zip(light.chunks_mut(width)).enumerate()
            {
                let y = part * ROWS + i;
                let here = std::mem::replace(&mut below, row(y + 1));
                for x in 0..width {
                    let v = here[x];
                    if v.is_nan() {
                        continue;
                    }
                    // How much it changes within a pixel: a hard border is smooth all
                    // the same.
                    let mut change = 1e-4f32;
                    for other in [here[(x + 1).min(width - 1)], below[x]] {
                        if !other.is_nan() {
                            change = change.max((other - v).abs());
                        }
                    }
                    let (d, l) = tones(v, change.min(0.2), steps, soft);
                    let alpha = (pixels[y * width + x] >> 24) as f32;
                    dark[x] = ((d * alpha + 0.5) as u32) << 24;
                    light[x] = (l * alpha + 0.5) as u32 * 0x0101_0101;
                }
            }
        },
    );
    Some((dark, light))
}

/// Alpha of the shade and of the light where the cosine to the light is `v`.
fn tones(v: f32, change: f32, steps: usize, soft: bool) -> (f32, f32) {
    const DARK: f32 = 0.55;
    const LIGHT: f32 = 0.5;
    // The shade begins a little before the form turns away from the light, the
    // light is a spot on its bright side.
    let (from, to, gloss, top) = (0.46f32, -0.25f32, 0.93f32, 0.995f32);
    if soft {
        let ease = |t: f32| {
            let t = t.clamp(0.0, 1.0);
            t * t * (3.0 - 2.0 * t)
        };
        return (DARK * ease((from - v) / (from - to)), LIGHT * ease((v - 0.8) / (top - 0.8)));
    }
    let mut dark = 0.0;
    let mut light = 0.0;
    for k in 0..steps {
        let part = k as f32 / steps as f32;
        let edge = |over: f32| (over / change + 0.5).clamp(0.0, 1.0) / steps as f32;
        dark += edge(from + (to - from) * part - v);
        light += edge(v - gloss - (top - gloss) * part);
    }
    (DARK * dark, LIGHT * light)
}

/// The areas in a smaller picture, and how high each place stands.
struct Forms {
    w: usize,
    h: usize,
    /// Cells of the small picture in one pixel.
    scale: f32,
    colour: Vec<u32>,
    /// Square of half the height; 0 outside of areas with a form.
    bulge: Vec<f32>,
}

impl Forms {
    fn new(pixels: &[u32], width: usize, height: usize) -> Forms {
        let long = width.max(height);
        let scale = (FINE as f64 / long as f64).min(1.0);
        let w = ((width as f64 * scale) as usize).max(1);
        let h = ((height as f64 * scale) as usize).max(1);
        // The colour in the middle of each cell. A cell that is not all of this
        // colour is a border: lines stay closed however thin they are.
        let mut colour = vec![0u32; w * h];
        colour.par_chunks_mut(w).enumerate().for_each(|(y, row)| {
            let (y0, y1) = (y * height / h, ((y + 1) * height / h).max(y * height / h + 1));
            for (x, out) in row.iter_mut().enumerate() {
                let (x0, x1) = (x * width / w, ((x + 1) * width / w).max(x * width / w + 1));
                let c = pixels[(y0 + y1) / 2 * width + (x0 + x1) / 2];
                let whole = (y0..y1)
                    .all(|y| pixels[y * width + x0..y * width + x1].iter().all(|&p| p == c));
                *out = if whole { c } else { 0 };
            }
        });
        let mut forms =
            Forms { w, h, scale: w as f32 / width as f32, colour, bulge: vec![0.0; w * h] };
        forms.leave_out();
        forms.blow_up();
        forms
    }

    /// Takes away what has no form: the paper behind everything, lines, specks.
    fn leave_out(&mut self) {
        let (w, h) = (self.w, self.h);
        // The paper: the colour that most of the border has.
        let border = (0..w)
            .flat_map(|x| [x, (h - 1) * w + x])
            .chain((0..h).flat_map(|y| [y * w, y * w + w - 1]));
        let mut seen: Vec<u32> = border.map(|i| self.colour[i]).collect();
        seen.sort_unstable();
        let (mut paper, mut most) = (0, 0);
        for group in seen.chunk_by(|a, b| a == b) {
            if group.len() > most {
                (paper, most) = (group[0], group.len());
            }
        }
        let common = most * 2 > seen.len();
        let mut done = vec![false; w * h];
        let mut area = Vec::new();
        for start in 0..w * h {
            if done[start] || self.colour[start] >> 24 == 0 {
                continue;
            }
            area.clear();
            area.push(start);
            done[start] = true;
            let c = self.colour[start];
            let (mut at, mut rim, mut outside) = (0, 0usize, false);
            while at < area.len() {
                let i = area[at];
                at += 1;
                let (x, y) = (i % w, i / w);
                let next = [
                    (x > 0).then(|| i - 1),
                    (x + 1 < w).then(|| i + 1),
                    (y > 0).then(|| i - w),
                    (y + 1 < h).then(|| i + w),
                ];
                let mut edge = false;
                for j in next {
                    match j {
                        Some(j) if self.colour[j] == c => {
                            if !done[j] {
                                done[j] = true;
                                area.push(j);
                            }
                        }
                        Some(_) => edge = true,
                        None => outside = true,
                    }
                }
                rim += usize::from(edge);
            }
            // Thin: hardly more than its rim.
            let thin = area.len() < 24 || area.len() < rim * 2;
            if thin || (outside && common && c == paper) {
                for &i in &area {
                    self.colour[i] = 0;
                }
            }
        }
    }

    /// Solves the shape of a skin that is held at the rim and pushed up evenly.
    fn blow_up(&mut self) {
        let (w, h) = (self.w, self.h);
        // From coarse to fine: each size begins with the result of the last.
        let mut sizes = vec![(w, h, self.colour.clone())];
        while let Some((w, h, c)) = sizes.last()
            && w.min(h) > &24
        {
            let (sw, sh) = (w / 2, h / 2);
            let small = (0..sw * sh).map(|i| c[(i / sw * 2) * w + i % sw * 2]).collect();
            sizes.push((sw, sh, small));
        }
        let mut last: Option<(usize, usize, Vec<f32>)> = None;
        for (w, h, colour) in sizes.iter().rev() {
            let (w, h) = (*w, *h);
            let mut u = vec![0.0f32; w * h];
            if let Some((lw, lh, old)) = &last {
                for y in 0..h {
                    for x in 0..w {
                        let c = colour[y * w + x];
                        if c == 0 {
                            continue;
                        }
                        // Between the four small cells around; those of another
                        // area are at the rim's height.
                        let near = |v: usize, most: usize| {
                            let low = v / 2;
                            (low, if v % 2 == 1 { (low + 1).min(most - 1) } else { low })
                        };
                        let ((x0, x1), (y0, y1)) = (near(x, *lw), near(y, *lh));
                        let sum: f32 = [(x0, y0), (x1, y0), (x0, y1), (x1, y1)]
                            .iter()
                            .map(|&(x, y)| old[y.min(lh - 1) * lw + x.min(lw - 1)])
                            .sum();
                        u[y * w + x] = sum; // Four times the mean: twice the size
                    }
                }
            }
            relax(&mut u, colour, w, h, if last.is_none() { 200 } else { 120 });
            last = Some((w, h, u));
        }
        self.bulge = last.map_or_else(Vec::new, |l| l.2);
    }

    /// The cosine between each cell's surface and the light; NaN without a form.
    fn lit(&self, light: [f64; 3]) -> Vec<f32> {
        let (w, h) = (self.w, self.h);
        let light = light.map(|v| v as f32);
        let value = |i: usize, c: u32| if self.colour[i] == c { self.bulge[i] } else { 0.0 };
        let mut out = vec![f32::NAN; w * h];
        out.par_chunks_mut(w).enumerate().for_each(|(y, row)| {
            for (x, out) in row.iter_mut().enumerate() {
                let i = y * w + x;
                let (c, u) = (self.colour[i], self.bulge[i]);
                if c == 0 || u <= 0.0 {
                    continue;
                }
                // Beyond the picture the form goes on as it is.
                let side = |inside: bool, j: usize| if inside { value(j, c) } else { u };
                let dx = (side(x + 1 < w, i + 1) - side(x > 0, i.wrapping_sub(1))) * 0.5;
                let dy = (side(y + 1 < h, i + w) - side(y > 0, i.wrapping_sub(w))) * 0.5;
                // Height is twice the root of the bulge: a circle is a half ball.
                let root = u.sqrt().max(1e-3);
                let (nx, ny) = (-dx / root, -dy / root);
                let long = (nx * nx + ny * ny + 1.0).sqrt();
                *out = (nx * light[0] + ny * light[1] + light[2]) / long;
            }
        });
        // The rims are stairs of cells: smooth within each area what comes from it.
        for _ in 0..6 {
            let old = out.clone();
            out.par_chunks_mut(w).enumerate().for_each(|(y, row)| {
                for (x, out) in row.iter_mut().enumerate() {
                    let i = y * w + x;
                    if old[i].is_nan() {
                        continue;
                    }
                    let (mut sum, mut total) = (old[i] * 2.0, 2.0);
                    let mut add = |inside: bool, j: usize| {
                        if inside && self.colour[j] == self.colour[i] && !old[j].is_nan() {
                            sum += old[j];
                            total += 1.0;
                        }
                    };
                    add(x > 0, i.wrapping_sub(1));
                    add(x + 1 < w, i + 1);
                    add(y > 0, i.wrapping_sub(w));
                    add(y + 1 < h, i + w);
                    *out = sum / total;
                }
            });
        }
        out
    }

    /// The value at a pixel, from the cells of its own colour around it.
    fn at(&self, lit: &[f32], pixels: &[u32], width: usize, x: usize, y: usize) -> f32 {
        let c = pixels[y * width + x];
        if c >> 24 == 0 {
            return f32::NAN;
        }
        let fx = (x as f32 + 0.5) * self.scale - 0.5;
        let fy = (y as f32 + 0.5) * self.scale - 0.5;
        let (x0, y0) = (fx.floor() as i64, fy.floor() as i64);
        let (tx, ty) = (fx - x0 as f32, fy - y0 as f32);
        let cell = |x: i64, y: i64| -> Option<f32> {
            if x < 0 || y < 0 || x >= self.w as i64 || y >= self.h as i64 {
                return None;
            }
            let i = y as usize * self.w + x as usize;
            (self.colour[i] == c && !lit[i].is_nan()).then(|| lit[i])
        };
        let (mut sum, mut total) = (0.0f32, 0.0f32);
        for (dx, dy, weight) in [
            (0, 0, (1.0 - tx) * (1.0 - ty)),
            (1, 0, tx * (1.0 - ty)),
            (0, 1, (1.0 - tx) * ty),
            (1, 1, tx * ty),
        ] {
            if let Some(v) = cell(x0 + dx, y0 + dy) {
                sum += v * weight;
                total += weight;
            }
        }
        if total > 1e-3 {
            return sum / total;
        }
        // At a rim the cells around are borders: what is next to them goes on.
        for dy in -2..=3i64 {
            for dx in -2..=3i64 {
                if let Some(v) = cell(x0 + dx, y0 + dy) {
                    let far = (dx as f32 - tx).powi(2) + (dy as f32 - ty).powi(2);
                    let weight = 1.0 / (0.05 + far * far);
                    sum += v * weight;
                    total += weight;
                }
            }
        }
        if total > 0.0 { sum / total } else { f32::NAN }
    }
}

/// Sweeps of over-relaxation. The cells are split like the fields of a chess board:
/// those of one colour only look at those of the other, so that all threads can
/// work at once and the result is the same with any number of them.
fn relax(u: &mut [f32], colour: &[u32], w: usize, h: usize, sweeps: usize) {
    let reach = w.min(h) as f32;
    let over = 2.0 / (1.0 + std::f32::consts::PI / reach.clamp(8.0, 400.0));
    let mut fields = [u.to_vec(), u.to_vec()];
    for sweep in 0..sweeps * 2 {
        let odd = sweep & 1;
        let [even_cells, odd_cells] = &mut fields;
        let (write, read) =
            if odd == 0 { (even_cells, odd_cells) } else { (odd_cells, even_cells) };
        write.par_chunks_mut(w).enumerate().with_min_len(32).for_each(|(y, row)| {
            for x in ((y + odd) & 1..w).step_by(2) {
                let i = y * w + x;
                let c = colour[i];
                if c == 0 {
                    continue;
                }
                let (mut sum, mut sides) = (1.0f32, 0.0f32);
                let mut look = |inside: bool, j: usize| {
                    if inside {
                        sides += 1.0;
                        if colour[j] == c {
                            sum += read[j];
                        }
                    }
                };
                look(x > 0, i.wrapping_sub(1));
                look(x + 1 < w, i + 1);
                look(y > 0, i.wrapping_sub(w));
                look(y + 1 < h, i + w);
                row[x] += over * (sum / sides.max(1.0) - row[x]);
            }
        });
    }
    for (i, out) in u.iter_mut().enumerate() {
        *out = fields[(i / w + i % w) & 1][i];
    }
}
