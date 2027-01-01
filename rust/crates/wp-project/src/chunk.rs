use std::io::{self, Read};

/// One piece of a chunk, before compression.
#[derive(Clone, Debug, PartialEq)]
pub enum Part {
    Bytes(Vec<u8>),
    /// Rows of `stride` numbers each.
    Numbers {
        values: Vec<f64>,
        stride: usize,
    },
    /// 32-bit pixels, rows without gaps.
    Pixels {
        width: u32,
        height: u32,
        data: Vec<u8>,
    },
}

/// A chunk as it lies in the file.
#[derive(Clone, Debug)]
pub struct Packed {
    pub data: Vec<u8>,
    pub raw: u64,
    pub crc: u32,
}

/// An unpacked chunk.
#[derive(Debug, Default)]
pub struct Chunk {
    pub parts: Vec<Part>,
}

const BYTES: u8 = 0;
const NUMBERS: u8 = 1;
const PIXELS: u8 = 2;

fn bad(what: &str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, what)
}

fn varint(out: &mut Vec<u8>, mut v: u64) {
    while v >= 0x80 {
        out.push(v as u8 | 0x80);
        v >>= 7;
    }
    out.push(v as u8);
}

fn thousandths(v: f64) -> i64 {
    if v.is_finite() { (v * 1000.0).round().clamp(-9e15, 9e15) as i64 } else { 0 }
}

// Column by column, each value as the difference from the one above: the
// coordinates of a line change by little from point to point.
fn put_numbers(out: &mut Vec<u8>, values: &[f64], stride: usize) {
    for column in 0..stride {
        let mut last = 0i64;
        for v in values.iter().skip(column).step_by(stride) {
            let q = thousandths(*v);
            let d = q.wrapping_sub(last);
            last = q;
            varint(out, ((d << 1) ^ (d >> 63)) as u64);
        }
    }
}

fn get_numbers(data: &[u8], count: usize, stride: usize) -> io::Result<Vec<f64>> {
    // Every value takes a byte at least.
    if stride == 0 || count % stride != 0 || count > data.len() {
        return Err(bad("numbers"));
    }
    let mut values = vec![0.0; count];
    let mut at = data.iter();
    for column in 0..stride {
        let mut last = 0i64;
        let mut row = column;
        while row < count {
            let mut v = 0u64;
            let mut shift = 0;
            loop {
                let b = *at.next().ok_or_else(|| bad("numbers end early"))?;
                v |= u64::from(b & 0x7f) << shift;
                if b < 0x80 {
                    break;
                }
                shift += 7;
                if shift > 63 {
                    return Err(bad("number too long"));
                }
            }
            last = last.wrapping_add((v >> 1) as i64 ^ -((v & 1) as i64));
            values[row] = last as f64 / 1000.0;
            row += stride;
        }
    }
    Ok(values)
}

// Each byte as the difference from the same channel of the pixel to the left:
// flat colour and soft edges become long runs of small numbers.
fn filter(row: &mut [u8]) {
    for i in (4..row.len()).rev() {
        row[i] = row[i].wrapping_sub(row[i - 4]);
    }
}

fn unfilter(row: &mut [u8]) {
    for i in 4..row.len() {
        row[i] = row[i].wrapping_add(row[i - 4]);
    }
}

impl Packed {
    /// `level` is the zstd level.
    pub fn new(parts: &[Part], level: i32) -> io::Result<Packed> {
        let mut raw = Vec::new();
        raw.extend_from_slice(&(parts.len() as u32).to_le_bytes());
        for part in parts {
            let (kind, a, b) = match part {
                Part::Bytes(_) => (BYTES, 0, 0),
                Part::Numbers { values, stride } => (NUMBERS, values.len() as u32, *stride as u32),
                Part::Pixels { width, height, .. } => (PIXELS, *width, *height),
            };
            raw.push(kind);
            raw.extend_from_slice(&a.to_le_bytes());
            raw.extend_from_slice(&b.to_le_bytes());
            let length_at = raw.len();
            raw.extend_from_slice(&[0; 8]);
            match part {
                Part::Bytes(data) => raw.extend_from_slice(data),
                Part::Numbers { values, stride } => put_numbers(&mut raw, values, (*stride).max(1)),
                Part::Pixels { width, data, .. } => {
                    let start = raw.len();
                    raw.extend_from_slice(data);
                    if *width > 0 {
                        raw[start..].chunks_mut(*width as usize * 4).for_each(filter);
                    }
                }
            }
            let length = (raw.len() - length_at - 8) as u64;
            raw[length_at..length_at + 8].copy_from_slice(&length.to_le_bytes());
        }
        if raw.len() as u64 > crate::MAX_RAW {
            return Err(bad("a drawing is too large to save"));
        }
        let data = zstd::bulk::compress(&raw, level)?;
        let crc = crc32fast::hash(&data);
        Ok(Packed { data, raw: raw.len() as u64, crc })
    }
}

impl Chunk {
    pub fn unpack(data: &[u8], raw_len: u64) -> io::Result<Chunk> {
        if raw_len > crate::MAX_RAW {
            return Err(bad("chunk too large"));
        }
        let mut raw = Vec::with_capacity((raw_len as usize).min(data.len().saturating_mul(64)));
        zstd::stream::read::Decoder::new(data)?.take(raw_len + 1).read_to_end(&mut raw)?;
        if raw.len() as u64 != raw_len {
            return Err(bad("chunk length"));
        }
        let mut rest = raw.as_slice();
        let mut take = |n: usize| -> io::Result<&[u8]> {
            if n > rest.len() {
                return Err(bad("chunk ends early"));
            }
            let (head, tail) = rest.split_at(n);
            rest = tail;
            Ok(head)
        };
        let u32_at = |b: &[u8]| u32::from_le_bytes([b[0], b[1], b[2], b[3]]);
        let count = u32_at(take(4)?);
        let mut parts = Vec::new();
        for _ in 0..count {
            let head = take(17)?;
            let (kind, a, b) = (head[0], u32_at(&head[1..5]), u32_at(&head[5..9]));
            let mut length = [0; 8];
            length.copy_from_slice(&head[9..17]);
            let length = usize::try_from(u64::from_le_bytes(length)).map_err(|_| bad("length"))?;
            let body = take(length)?;
            parts.push(match kind {
                BYTES => Part::Bytes(body.to_vec()),
                NUMBERS => Part::Numbers {
                    values: get_numbers(body, a as usize, b as usize)?,
                    stride: b as usize,
                },
                PIXELS => {
                    if u64::from(a) * u64::from(b) * 4 != body.len() as u64 {
                        return Err(bad("picture size"));
                    }
                    let mut data = body.to_vec();
                    if a > 0 {
                        data.chunks_mut(a as usize * 4).for_each(unfilter);
                    }
                    Part::Pixels { width: a, height: b, data }
                }
                _ => return Err(bad("unknown part")),
            });
        }
        Ok(Chunk { parts })
    }
}
