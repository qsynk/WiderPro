//! Trace tightly packed, premultiplied RGBA. Coordinates refer to pixel edges.
use rayon::prelude::*;
mod areas;
mod lines;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Options {
    /// Bit 0 for lines, bit 1 for areas.
    pub what: u32,
    pub specks: u32,
    pub gap: u32,
    pub separate: u32,
    pub tolerance: f32,
    pub smooth: f32,
}
impl Default for Options {
    fn default() -> Self {
        Self { what: 1, specks: 3, gap: 0, separate: 0, tolerance: 0.85, smooth: 0.5 }
    }
}
#[repr(C)]
#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub struct Point {
    pub x: f32,
    pub y: f32,
    pub width: f32,
}
#[derive(Debug, PartialEq)]
pub struct Stroke {
    pub points: Vec<Point>,
    pub closed: bool,
    /// It has sharp bends: straight from point to point, not a curve through them.
    pub corners: bool,
    pub colour: u32,
}
#[derive(Debug, PartialEq)]
pub struct Fill {
    pub colour: u32,
    /// Each ring has a start followed by triples of controls and endpoint.
    pub rings: Vec<Vec<Point>>,
}
#[derive(Debug, Default, PartialEq)]
pub struct Art {
    pub strokes: Vec<Stroke>,
    pub fills: Vec<Fill>,
}

struct Grid<'a> {
    pixels: &'a [u8],
    stride: usize,
    mask: Vec<u8>,
    opt: Options,
}
fn light(p: &[u8]) -> u16 {
    (p[0] as u16 * 3 + p[1] as u16 * 6 + p[2] as u16) / 10
}
fn rgb(p: &[u8]) -> u32 {
    let c = |i: usize| (u32::from(p[i]) * 255 / u32::from(p[3].max(1))).min(255);
    0xff000000 | c(0) << 16 | c(1) << 8 | c(2)
}
impl Grid<'_> {
    fn colour(&self, i: usize) -> u32 {
        if self.mask[i] == 0 {
            return 0;
        }
        let j = 4 * (i - 1 - self.stride - 2 * (i / self.stride - 1));
        rgb(&self.pixels[j..])
    }
    fn around(&self, i: usize) -> [usize; 8] {
        let s = self.stride;
        [i - s, i - s + 1, i + 1, i + s + 1, i + s, i + s - 1, i - 1, i - s - 1]
    }
    // Bound the queue by the speck threshold plus the live wavefront.
    fn clean(&mut self) {
        let min = self.opt.specks as usize;
        if min <= 1 {
            return;
        }
        let mut seen = vec![false; self.mask.len()];
        let mut q = std::collections::VecDeque::new();
        let mut small = Vec::new();
        for i in self.stride..self.mask.len() - self.stride {
            let label = self.mask[i];
            if label == 0 || seen[i] {
                continue;
            }
            seen[i] = true;
            q.push_back(i);
            small.clear();
            while let Some(k) = q.pop_front() {
                if small.len() < min {
                    small.push(k)
                }
                for n in self.around(k) {
                    if !seen[n] && self.mask[n] == label {
                        seen[n] = true;
                        q.push_back(n)
                    }
                }
            }
            if small.len() < min {
                for &k in &small {
                    self.mask[k] = 0
                }
            }
        }
    }
}

/// Returns None for invalid dimensions, parameters or excessive complexity.
pub fn trace(pixels: &[u8], w: usize, h: usize, opt: Options) -> Option<Art> {
    if w == 0
        || h == 0
        || w > 65535
        || h > 65535
        || w * h > 40_000_000
        || pixels.len() != 4 * w * h
        || !(1..=3).contains(&opt.what)
        || opt.specks > 100000
        || opt.gap > 128
        || !(0.05..=10.).contains(&opt.tolerance)
        || !(0.0..=1.).contains(&opt.smooth)
    {
        return None;
    }
    let s = w + 2;
    let mut mask = vec![0; s * (h + 2)];
    // Local paper estimate from the brightest sample in scan tiles.
    let opaque = pixels.par_chunks(16384).all(|row| row.chunks_exact(4).all(|p| p[3] == 255));
    let cols = w.div_ceil(32);
    let mut paper = vec![0u16; cols * h.div_ceil(32)];
    paper.par_chunks_mut(cols).enumerate().for_each(|(ty, row)| {
        for (tx, b) in row.iter_mut().enumerate() {
            for y in (ty * 32..h.min(ty * 32 + 32)).step_by(4) {
                for x in (tx * 32..w.min(tx * 32 + 32)).step_by(4) {
                    let p = &pixels[(y * w + x) * 4..];
                    if p[3] == 255 {
                        *b = (*b).max(light(p))
                    }
                }
            }
        }
    });
    mask[s..s * (h + 1)].par_chunks_mut(s).enumerate().for_each(|(y, row)| {
        for (x, p) in pixels[y * w * 4..(y + 1) * w * 4].chunks_exact(4).enumerate() {
            if p[3] < 96 {
                continue;
            }
            let bg = paper[y / 32 * cols + x / 32];
            if opaque
                && light(p) >= bg.saturating_sub(22).max(145)
                && p[0].max(p[1]).max(p[2]) - p[0].min(p[1]).min(p[2]) < 30
            {
                continue;
            }
            row[x + 1] = if opt.separate == 0 {
                1
            } else {
                let c = rgb(p);
                1 + (((c >> 16) & 224) | ((c >> 11) & 28) | ((c >> 6) & 3)).min(254) as u8
            };
        }
    });
    let mut g = Grid { pixels, stride: s, mask, opt };
    g.clean();
    let mut out = Art::default();
    if opt.what & 2 != 0 {
        out.fills = areas::outline(&g)?
    }
    if opt.what & 1 != 0 {
        out.strokes = lines::skeleton(g)?
    }
    Some(out)
}
