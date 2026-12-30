//! The pixels of undo steps.
//!
//! A painted step used to keep two copies of everything between its outermost
//! changed pixels: 66 MB for a few strokes across a 4K picture, and that 500
//! times over. A [`Patch`] keeps the tiles that really changed, compressed.
//! Together all patches stay below a budget: the oldest ones move to a
//! temporary file, and come back when somebody undoes that far.

mod store;

use rayon::prelude::*;
use std::sync::Arc;
use store::Entry;

pub use store::{Usage, set_budget, usage};

const TILE: usize = 64;
const TILES_IN_CHUNK: usize = 16;

/// A picture in memory whose rows may be further apart than they are wide.
#[derive(Clone, Copy)]
pub struct Pixels<'a> {
    pub px: &'a [u32],
    pub stride: usize,
}

impl Pixels<'_> {
    fn row(&self, x: usize, y: usize, len: usize) -> &[u32] {
        &self.px[y * self.stride + x..][..len]
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Side {
    Before,
    After,
}

/// The difference between two pictures of the same size.
pub struct Patch {
    w: usize,
    h: usize,
    /// Number of each changed tile, row by row.
    tiles: Vec<u32>,
    data: Arc<Entry>,
}

fn tile_area(tile: u32, w: usize, h: usize) -> (usize, usize, usize, usize) {
    let across = w.div_ceil(TILE);
    let (x, y) = (tile as usize % across * TILE, tile as usize / across * TILE);
    (x, y, TILE.min(w - x), TILE.min(h - y))
}

fn bytes_of(px: &[u32]) -> impl Iterator<Item = u8> + '_ {
    px.iter().flat_map(|p| p.to_le_bytes())
}

impl Patch {
    /// `None` when the sizes do not fit the slices.
    pub fn new(before: Pixels, after: Pixels, w: usize, h: usize) -> Option<Patch> {
        let fits =
            |p: &Pixels| w > 0 && h > 0 && p.stride >= w && p.px.len() >= (h - 1) * p.stride + w;
        if !fits(&before) || !fits(&after) {
            return None;
        }
        let across = w.div_ceil(TILE);
        let tiles: Vec<u32> = (0..h.div_ceil(TILE))
            .into_par_iter()
            .flat_map_iter(|ty| {
                let y0 = ty * TILE;
                (0..across).filter_map(move |tx| {
                    let (x, len) = (tx * TILE, TILE.min(w - tx * TILE));
                    (y0..(y0 + TILE).min(h))
                        .any(|y| before.row(x, y, len) != after.row(x, y, len))
                        .then_some((ty * across + tx) as u32)
                })
            })
            .collect();
        // A chunk holds the old pixels of its tiles and then what turns them
        // into the new ones. Where a stroke only touches a corner of a tile
        // that is almost all zeros, and takes no room.
        let chunks: Vec<Vec<u8>> = tiles
            .par_chunks(TILES_IN_CHUNK)
            .map(|chunk| {
                let mut raw = Vec::with_capacity(chunk.len() * TILE * TILE * 8);
                for &t in chunk {
                    let (x, y, tw, th) = tile_area(t, w, h);
                    (y..y + th).for_each(|y| raw.extend(bytes_of(before.row(x, y, tw))));
                }
                for &t in chunk {
                    let (x, y, tw, th) = tile_area(t, w, h);
                    for y in y..y + th {
                        let pairs = before.row(x, y, tw).iter().zip(after.row(x, y, tw));
                        raw.extend(pairs.flat_map(|(b, a)| (b ^ a).to_le_bytes()));
                    }
                }
                lz4_flex::compress(&raw)
            })
            .collect();
        let mut data = Vec::with_capacity(chunks.iter().map(|c| c.len() + 4).sum());
        for c in &chunks {
            data.extend((c.len() as u32).to_le_bytes());
            data.extend(c);
        }
        Some(Patch { w, h, tiles, data: store::keep(data) })
    }

    /// Nothing differs.
    pub fn is_empty(&self) -> bool {
        self.tiles.is_empty()
    }

    /// Compressed size, in memory or on disk.
    pub fn bytes(&self) -> usize {
        self.data.len()
    }

    /// Turns the picture into the one before or after the step. False when it
    /// has another size, or the temporary file is gone; it is unchanged then.
    pub fn apply(&self, px: &mut [u32], stride: usize, w: usize, h: usize, side: Side) -> bool {
        if (w, h) != (self.w, self.h) || stride < w || px.len() < (h - 1) * stride + w {
            return false;
        }
        if self.tiles.is_empty() {
            return true;
        }
        let Some(data) = self.data.read() else { return false };
        let mut chunks = Vec::new();
        let mut rest = &data[..];
        while let Some((len, tail)) = rest.split_first_chunk::<4>() {
            let len = u32::from_le_bytes(*len) as usize;
            let Some((chunk, tail)) = tail.split_at_checked(len) else { return false };
            chunks.push(chunk);
            rest = tail;
        }
        let raw: Option<Vec<Vec<u8>>> = self
            .tiles
            .par_chunks(TILES_IN_CHUNK)
            .zip(chunks)
            .map(|(tiles, chunk)| {
                let area = |&t: &u32| {
                    let (_, _, tw, th) = tile_area(t, w, h);
                    tw * th
                };
                let half = tiles.iter().map(area).sum::<usize>() * 4;
                let mut raw = lz4_flex::decompress(chunk, half * 2).ok()?;
                if raw.len() != half * 2 {
                    return None;
                }
                if side == Side::After {
                    let (old, change) = raw.split_at_mut(half);
                    old.iter_mut().zip(change).for_each(|(o, c)| *o ^= *c);
                }
                Some(raw)
            })
            .collect();
        let Some(raw) = raw else { return false };
        for (tiles, raw) in self.tiles.chunks(TILES_IN_CHUNK).zip(raw) {
            let mut from =
                raw.chunks_exact(4).map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]));
            for &t in tiles {
                let (x, y, tw, th) = tile_area(t, w, h);
                for y in y..y + th {
                    for (p, new) in px[y * stride + x..][..tw].iter_mut().zip(from.by_ref()) {
                        *p = new;
                    }
                }
            }
        }
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn noise(n: usize, seed: u32) -> Vec<u32> {
        let mut x = seed | 1;
        (0..n)
            .map(|_| {
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                x
            })
            .collect()
    }

    fn both_ways(before: &[u32], after: &[u32], stride: usize, w: usize, h: usize) -> Patch {
        let p =
            Patch::new(Pixels { px: before, stride }, Pixels { px: after, stride }, w, h).unwrap();
        let mut px = after.to_vec();
        assert!(p.apply(&mut px, stride, w, h, Side::Before));
        assert!(px == before);
        assert!(p.apply(&mut px, stride, w, h, Side::After));
        assert!(px == after);
        p
    }

    #[test]
    fn steps_go_back_and_forth() {
        for (w, h) in [(1, 1), (64, 64), (65, 63), (300, 200), (7, 1000)] {
            let stride = w + 5;
            let before = noise(stride * h, 7);
            let mut after = before.clone();
            for y in 0..h {
                for x in (y % 3..w).step_by(11) {
                    after[y * stride + x] ^= 0x00ff_00ff;
                }
            }
            both_ways(&before, &after, stride, w, h);
        }
        let same = noise(100 * 100, 3);
        assert!(both_ways(&same, &same, 100, 100, 100).is_empty());
    }

    /// A line across a 4K picture needs kilobytes, not 66 megabytes.
    #[test]
    fn a_stroke_on_4k_is_small() {
        let (w, h) = (3840, 2160);
        let before = vec![0u32; w * h];
        let mut after = before.clone();
        for x in 0..w {
            for d in 0..12 {
                after[(x * (h - 12) / w + d) * w + x] = 0xff20_3040;
            }
        }
        let p = both_ways(&before, &after, w, w, h);
        assert!(p.bytes() < 200_000, "{} bytes", p.bytes());
    }

    #[test]
    fn wrong_sizes_are_refused() {
        let px = vec![0u32; 100];
        let p = Pixels { px: &px, stride: 10 };
        assert!(Patch::new(p, p, 11, 10).is_none());
        assert!(Patch::new(p, p, 10, 11).is_none());
        assert!(Patch::new(p, p, 0, 10).is_none());
        let patch = Patch::new(p, p, 10, 10).unwrap();
        assert!(!patch.apply(&mut px.clone(), 9, 9, 10, Side::After));
    }

    /// Old steps move to the disk and still work. One test, because the
    /// budget counts for the whole program.
    #[test]
    fn the_budget_is_kept() {
        let (w, h) = (256, 256);
        let pictures: Vec<Vec<u32>> = (0..12).map(|i| noise(w * h, 1001 * (i + 1) * 2)).collect();
        set_budget(1 << 20, &std::env::temp_dir());
        let patches: Vec<Patch> = pictures
            .windows(2)
            .map(|p| {
                Patch::new(Pixels { px: &p[0], stride: w }, Pixels { px: &p[1], stride: w }, w, h)
                    .unwrap()
            })
            .collect();
        let used = usage();
        // The other tests keep their steps in the same place meanwhile.
        assert!(used.memory <= (1 << 20) + 200_000, "{used:?}");
        assert!(used.disk > 3 << 20, "{used:?}");
        let mut px = pictures[11].clone();
        for (i, p) in patches.iter().enumerate().rev() {
            assert!(p.apply(&mut px, w, w, h, Side::Before));
            assert!(px == pictures[i], "step {i}");
        }
        for p in &patches {
            assert!(p.apply(&mut px, w, w, h, Side::After));
        }
        assert!(px == pictures[11]);
        drop(patches);
        set_budget(usize::MAX, &std::env::temp_dir());
    }
}
