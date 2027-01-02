//! The project file. See `format` below.
//!
//! ```text
//! "\x89WPRO\r\n\x1a\n"  u32 version
//! chunk bytes, one after another, each compressed on its own
//! index: per chunk  u8 kind, u64 offset, u64 stored, u64 raw, u32 crc32
//! footer: u64 index offset, u32 chunk count, u32 index crc32, "WPROEND1"
//! ```
//!
//! All numbers are little endian. A chunk is a list of parts: plain bytes,
//! columns of numbers (kept to thousandths) or the pixels of one picture.
//! Every chunk has its own checksum, so a file with one damaged chunk still
//! opens, and an unchanged chunk can be copied into the next file as it is.

mod chunk;
pub mod pixels;
mod reader;
mod writer;

pub use chunk::{Chunk, Packed, Part};
pub use reader::Reader;
pub use writer::{Entry, Writer};

pub const MAGIC: &[u8; 9] = b"\x89WPRO\r\n\x1a\n";
pub const END_MAGIC: &[u8; 8] = b"WPROEND1";
pub const VERSION: u32 = 1;
pub(crate) const HEADER: u64 = MAGIC.len() as u64 + 4;
pub(crate) const INDEX_ENTRY: usize = 29;
pub(crate) const FOOTER: usize = 24;
/// No chunk is larger than this once unpacked. A damaged length must not ask
/// for all the memory there is.
pub(crate) const MAX_RAW: u64 = 1 << 30;
