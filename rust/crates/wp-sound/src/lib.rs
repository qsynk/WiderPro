//! All positions count stereo sample frames at 48 kHz. Ranges are half open.
mod decode;
use std::fs::File;
use std::io::{self, Read, Seek, SeekFrom};
use std::sync::Mutex;

pub const RATE: u64 = 48000;
pub type Stereo = [i16; 2];
const BIN: u64 = 128;

#[repr(C)]
#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub struct Peak {
    pub low: i16,
    pub high: i16,
    pub rms: u16,
}

pub struct Sound {
    file: Mutex<File>,
    frames: u64,
    levels: Vec<Vec<Peak>>,
}

impl Sound {
    pub fn frames(&self) -> u64 {
        self.frames
    }

    /// Choose a level at which a screen column spans at most five bins.
    /// No disk access, even at the closest zoom.
    pub fn peak(&self, start: u64, end: u64) -> Peak {
        let end = end.min(self.frames);
        if start >= end {
            return Peak::default();
        }
        let mut width = BIN;
        let mut level = 0;
        while level + 1 < self.levels.len() && width * 4 <= end - start {
            width *= 4;
            level += 1;
        }
        combine(&self.levels[level][(start / width) as usize..end.div_ceil(width) as usize])
    }

    fn read(&self, at: u64, dst: &mut [Stereo]) -> io::Result<()> {
        let mut file = self.file.lock().map_err(|_| io::Error::other("Sound cache unavailable"))?;
        file.seek(SeekFrom::Start(at * 4))?;
        file.read_exact(bytemuck::cast_slice_mut(dst))
    }
}

fn combine(bins: &[Peak]) -> Peak {
    let mut result = bins[0];
    let mut energy = 0u64;
    for bin in bins {
        result.low = result.low.min(bin.low);
        result.high = result.high.max(bin.high);
        energy += u64::from(bin.rms).pow(2);
    }
    result.rms = (energy / bins.len() as u64).isqrt() as u16;
    result
}

/// Gain is in thousandths. Key positions are in the untrimmed source.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Key {
    pub at: u64,
    pub gain: u32,
}

pub struct Clip<'a> {
    pub sound: &'a Sound,
    pub start: u64,
    pub from: u64,
    pub to: u64,
    pub fade_in: u64,
    pub fade_out: u64,
    pub fade_in_offset: u64,
    pub fade_out_offset: u64,
    pub gain: u32,
    pub keys: &'a [Key],
}

pub struct Track<'a> {
    pub clips: Vec<Clip<'a>>,
    pub gain: u32,
    pub mute: bool,
    pub solo: bool,
}

fn ramp(value: i64, elapsed: u64, length: u64) -> i64 {
    if elapsed >= length {
        value
    } else {
        (i128::from(value) * i128::from(elapsed) / i128::from(length)) as i64
    }
}

fn envelope(keys: &[Key], at: u64) -> i64 {
    let gain = |key: &Key| i64::from(key.gain.min(8000));
    let i = keys.partition_point(|key| key.at <= at);
    match (i.checked_sub(1).map(|j| &keys[j]), keys.get(i)) {
        (Some(a), Some(b)) if b.at > at && a.at <= at => {
            gain(a) + ramp(gain(b) - gain(a), at - a.at, b.at - a.at)
        }
        (Some(k), _) | (_, Some(k)) => gain(k),
        _ => 1000,
    }
}

/// Integer gain arithmetic, stable summation and one final saturation. No
/// running oscillator or cursor state: seeking and block boundaries are exact.
pub fn mix(tracks: &[Track<'_>], start: u64, out: &mut [Stereo]) -> io::Result<()> {
    let solo = tracks.iter().any(|t| t.solo);
    for (block, output) in out.chunks_mut(2048).enumerate() {
        let pos = start.saturating_add(block as u64 * 2048);
        // At maximum gain 550 coincident clips could overflow a signed 64-bit sum.
        let mut sum = [[0i128; 2]; 2048];
        let mut samples = [[0i16; 2]; 2048];
        for track in tracks.iter().filter(|t| !t.mute && (!solo || t.solo)) {
            for c in &track.clips {
                let length = c.to.min(c.sound.frames).saturating_sub(c.from);
                let offset = c.start.saturating_sub(pos);
                let skip = pos.saturating_sub(c.start);
                let n =
                    length.saturating_sub(skip).min((output.len() as u64).saturating_sub(offset))
                        as usize;
                if n == 0 {
                    continue;
                }
                c.sound.read(c.from + skip, &mut samples[..n])?;
                let gain = i64::from(track.gain.min(8000)) * i64::from(c.gain.min(8000));
                for (i, s) in samples[..n].iter().enumerate() {
                    let t = skip + i as u64;
                    let v = ramp(
                        gain * envelope(c.keys, c.from + t),
                        t.saturating_add(c.fade_in_offset),
                        c.fade_in,
                    );
                    let v = ramp(v, (length - 1 - t).saturating_add(c.fade_out_offset), c.fade_out);
                    for ch in 0..2 {
                        sum[offset as usize + i][ch] += i128::from(i64::from(s[ch]) * v);
                    }
                }
            }
        }
        for (dst, src) in output.iter_mut().zip(sum) {
            *dst = src.map(|s| (s / 1_000_000_000).clamp(-32768, 32767) as i16);
        }
    }
    Ok(())
}

#[repr(C)]
#[derive(Default, Debug)]
pub struct Speech {
    pub rms: u16,
    /// Closed, small, open, wide, round, teeth.
    pub shape: u16,
}

/// Estimate articulation from energy and the zero crossing rate of one frame.
pub fn speech(samples: &[Stereo]) -> Speech {
    let mut energy = 0u64;
    let mut crossings = 0u64;
    let mut last = 0;
    for &[l, r] in samples {
        let s = (i64::from(l) + i64::from(r)) / 2;
        energy += s.unsigned_abs().pow(2);
        crossings += u64::from((last < 0) != (s < 0));
        last = s;
    }
    let n = samples.len().max(1) as u64;
    let rms = (energy / n).isqrt() as u16;
    let hz = crossings * RATE / (2 * n);
    let shape = if rms < 240 {
        0
    } else if hz > 3000 {
        5
    } else if rms < 1400 {
        1
    } else if hz < 330 {
        4
    } else if rms > 6000 || hz > 1500 {
        3
    } else {
        2
    };
    Speech { rms, shape }
}
