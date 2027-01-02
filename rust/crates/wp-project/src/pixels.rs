//! A painted picture kept small in memory, without loss.
//!
//! The picture is cut into bands of rows. Of each band only the rectangle that
//! holds something other than clear pixels is kept, compressed with LZ4. What
//! is not kept is not written again either, so untouched memory stays untouched.

use rayon::prelude::*;

const ROWS: usize = 64;
/// Smaller pictures are not worth the round through the thread pool.
const PARALLEL: usize = 1 << 19;

/// The kept rectangle of one band, in pixels from the band's first row.
struct Band {
    x: usize,
    y: usize,
    width: usize,
    height: usize,
    data: Box<[u8]>,
}

/// A packed picture of `width` x `height` pixels of 32 bits.
pub struct Picture {
    width: usize,
    height: usize,
    bands: Vec<Option<Band>>,
}

// The rectangle of `rows` rows that is not all zero: x, y, width, height.
fn used(px: &[u32], stride: usize, width: usize, rows: usize) -> Option<[usize; 4]> {
    let (mut left, mut right, mut top, mut bottom) = (width, 0, rows, 0);
    for y in 0..rows {
        let row = &px[y * stride..y * stride + width];
        let Some(first) = row.iter().position(|&p| p != 0) else { continue };
        let last = row.iter().rposition(|&p| p != 0).unwrap_or(first);
        left = left.min(first);
        right = right.max(last + 1);
        top = top.min(y);
        bottom = y + 1;
    }
    (bottom > 0).then(|| [left, top, right - left, bottom - top])
}

fn pack_band(px: &[u32], stride: usize, width: usize, rows: usize) -> Option<Band> {
    let [x, y, w, h] = used(px, stride, width, rows)?;
    let mut bytes = Vec::with_capacity(w * h * 4);
    for row in y..y + h {
        let from = row * stride + x;
        for p in &px[from..from + w] {
            bytes.extend_from_slice(&p.to_ne_bytes());
        }
    }
    let data = lz4_flex::block::compress(&bytes).into_boxed_slice();
    Some(Band { x, y, width: w, height: h, data })
}

fn unpack_band(band: &Band, out: &mut [u32], stride: usize) -> bool {
    let size = band.width * band.height * 4;
    let mut bytes = vec![0u8; size];
    if lz4_flex::block::decompress_into(&band.data, &mut bytes).ok() != Some(size) {
        return false;
    }
    for (row, line) in bytes.chunks_exact(band.width * 4).enumerate() {
        let from = (band.y + row) * stride + band.x;
        for (p, b) in out[from..from + band.width].iter_mut().zip(line.chunks_exact(4)) {
            *p = u32::from_ne_bytes([b[0], b[1], b[2], b[3]]);
        }
    }
    true
}

// How many pixels rows of `stride` need for `height` rows of `width`.
fn span(stride: usize, width: usize, height: usize) -> Option<usize> {
    stride.checked_mul(height.checked_sub(1)?)?.checked_add(width)
}

impl Picture {
    /// `px` holds rows of `stride` pixels. `None` when the sizes do not fit.
    pub fn pack(px: &[u32], stride: usize, width: usize, height: usize) -> Option<Picture> {
        if width == 0 || stride < width || px.len() < span(stride, width, height)? {
            return None;
        }
        let band = |i: usize| {
            let rows = ROWS.min(height - i * ROWS);
            pack_band(&px[i * ROWS * stride..], stride, width, rows)
        };
        let count = height.div_ceil(ROWS);
        let bands = if width * height < PARALLEL {
            (0..count).map(band).collect()
        } else {
            (0..count).into_par_iter().map(band).collect()
        };
        Some(Picture { width, height, bands })
    }

    /// Writes the picture into `out`, which has to be all zero. False when it
    /// could not be restored; `out` is then of no use.
    pub fn unpack(&self, out: &mut [u32], stride: usize) -> bool {
        let fits = span(stride, self.width, self.height).is_some_and(|n| out.len() >= n);
        if stride < self.width || !fits {
            return false;
        }
        let one = |(i, out): (usize, &mut [u32])| {
            self.bands[i].as_ref().is_none_or(|b| unpack_band(b, out, stride))
        };
        let bands = out.chunks_mut(ROWS * stride).take(self.bands.len()).enumerate();
        if self.width * self.height < PARALLEL {
            let mut bands = bands;
            bands.all(one)
        } else {
            let list: Vec<_> = bands.collect();
            list.into_par_iter().all(one)
        }
    }

    /// The memory this takes.
    pub fn bytes(&self) -> usize {
        self.bands.capacity() * std::mem::size_of::<Option<Band>>()
            + self.bands.iter().flatten().map(|b| b.data.len()).sum::<usize>()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn round(width: usize, height: usize, stride: usize, fill: impl Fn(usize, usize) -> u32) {
        let mut px = vec![0u32; stride * height];
        for y in 0..height {
            for x in 0..width {
                px[y * stride + x] = fill(x, y);
            }
        }
        let packed = Picture::pack(&px, stride, width, height).unwrap();
        let mut out = vec![0u32; stride * height];
        assert!(packed.unpack(&mut out, stride));
        assert_eq!(px, out, "{width} x {height}");
    }

    #[test]
    fn every_picture_comes_back() {
        let noise = |x: usize, y: usize| {
            (x as u32).wrapping_mul(2_654_435_761) ^ (y as u32).wrapping_mul(40_503).rotate_left(7)
        };
        for (w, h) in [(1, 1), (1, 200), (200, 1), (63, 65), (513, 129), (1001, 999)] {
            round(w, h, w, noise);
            round(w, h, w + 3, noise);
            round(w, h, w, |_, _| 0);
            round(w, h, w, |_, _| 0xff20_4060);
            round(w, h, w, |x, y| if x == w - 1 && y == h - 1 { 1 } else { 0 });
        }
    }

    #[test]
    fn clear_pictures_take_next_to_nothing() {
        let px = vec![0u32; 3840 * 2160];
        let packed = Picture::pack(&px, 3840, 3840, 2160).unwrap();
        assert!(packed.bytes() < 4096);
    }

    #[test]
    fn wrong_sizes_are_refused() {
        let px = vec![0u32; 10];
        assert!(Picture::pack(&px, 4, 4, 4).is_none());
        assert!(Picture::pack(&px, 2, 4, 2).is_none());
        assert!(Picture::pack(&px, 4, 0, 2).is_none());
    }
}
