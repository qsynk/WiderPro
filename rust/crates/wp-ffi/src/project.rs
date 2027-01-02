//! The project file (wp-project), as C calls.

use std::ffi::{CStr, c_char, c_void};
use std::io;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::path::PathBuf;
use wp_project::{Chunk, Entry, Packed, Part, Reader, Writer};

#[repr(C)]
pub struct WpPart {
    pub kind: i32,
    pub a: u32,
    pub b: u32,
    pub data: *const c_void,
    pub len: u64,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct WpEntry {
    pub kind: i32,
    pub offset: u64,
    pub stored: u64,
    pub raw: u64,
    pub crc: u32,
}

#[repr(C)]
pub struct WpError {
    pub code: i32,
    pub text: [u8; 200],
}

fn report(error: *mut WpError, e: &io::Error) {
    use io::ErrorKind as K;
    let code = match e.kind() {
        K::StorageFull | K::QuotaExceeded | K::FileTooLarge => 1,
        K::PermissionDenied | K::ReadOnlyFilesystem => 2,
        K::Unsupported => 3,
        K::InvalidData | K::UnexpectedEof => 4,
        K::AlreadyExists => 5,
        _ => 6,
    };
    // SAFETY: null or a WpError of the caller.
    let Some(error) = (unsafe { error.as_mut() }) else { return };
    error.code = code;
    let text = e.to_string();
    let n = text.len().min(error.text.len() - 1);
    error.text[..n].copy_from_slice(&text.as_bytes()[..n]);
    error.text[n] = 0;
}

pub(super) fn guard<T>(error: *mut WpError, failed: T, work: impl FnOnce() -> io::Result<T>) -> T {
    let result = catch_unwind(AssertUnwindSafe(work))
        .unwrap_or_else(|_| Err(io::Error::other("internal error")));
    result.unwrap_or_else(|e| {
        report(error, &e);
        failed
    })
}

fn wrong() -> io::Error {
    io::Error::new(io::ErrorKind::InvalidInput, "wrong arguments")
}

/// # Safety
/// `path` is a UTF-8 string that ends with 0, or null.
unsafe fn path_of(path: *const c_char) -> io::Result<PathBuf> {
    if path.is_null() {
        return Err(wrong());
    }
    // SAFETY: promised by the caller.
    unsafe { CStr::from_ptr(path) }.to_str().map(PathBuf::from).map_err(|_| wrong())
}

/// # Safety
/// `data` holds `len` values of `T`, or is null with `len` 0.
unsafe fn slice<'a, T>(data: *const c_void, len: u64) -> io::Result<&'a [T]> {
    let n = usize::try_from(len).map_err(|_| wrong())?;
    if n == 0 {
        Ok(&[])
    } else if data.is_null() || n > (1 << 31) {
        Err(wrong())
    } else {
        // SAFETY: promised by the caller.
        Ok(unsafe { std::slice::from_raw_parts(data.cast::<T>(), n) })
    }
}

/// # Safety
/// `parts` points to `count` parts: bytes (`len`), numbers (`len` doubles in
/// rows of `b`) or pixels (`a` x `b`, rows `len` bytes apart).
unsafe fn parts_of(parts: *const WpPart, count: i32) -> io::Result<Vec<Part>> {
    if parts.is_null() || count < 0 {
        return Err(wrong());
    }
    // SAFETY: promised by the caller.
    let list = unsafe { std::slice::from_raw_parts(parts, count as usize) };
    list.iter()
        .map(|p| {
            Ok(match p.kind {
                // SAFETY: as described above.
                0 => Part::Bytes(unsafe { slice::<u8>(p.data, p.len) }?.to_vec()),
                1 => Part::Numbers {
                    // SAFETY: as described above.
                    values: unsafe { slice::<f64>(p.data, p.len) }?.to_vec(),
                    stride: p.b as usize,
                },
                2 => {
                    let row = p.a as usize * 4;
                    if p.len < row as u64 {
                        return Err(wrong());
                    }
                    let all = if p.a == 0 || p.b == 0 {
                        0
                    } else {
                        p.len * u64::from(p.b - 1) + row as u64
                    };
                    // SAFETY: as described above; the last row may end early.
                    let bytes = unsafe { slice::<u8>(p.data, all) }?;
                    let mut data = Vec::with_capacity(row * p.b as usize);
                    if row > 0 {
                        for line in bytes.chunks(p.len as usize).take(p.b as usize) {
                            data.extend_from_slice(&line[..row]);
                        }
                    }
                    Part::Pixels { width: p.a, height: p.b, data }
                }
                _ => return Err(wrong()),
            })
        })
        .collect()
}

/// # Safety
/// See [`parts_of`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_packed_new(
    parts: *const WpPart,
    count: i32,
    error: *mut WpError,
) -> *mut Packed {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let parts = unsafe { parts_of(parts, count) }?;
        Ok(Box::into_raw(Box::new(Packed::new(&parts, 1)?)))
    })
}

/// # Safety
/// `packed` came from `wp_packed_new`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_packed_free(packed: *mut Packed) {
    if !packed.is_null() {
        // SAFETY: promised by the caller.
        drop(unsafe { Box::from_raw(packed) });
    }
}

/// The compressed bytes of a chunk, for keeping it in memory.
///
/// # Safety
/// `packed` came from `wp_packed_new`; `len` and `raw` are valid. The bytes
/// live as long as `packed`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_packed_bytes(
    packed: *const Packed,
    len: *mut u64,
    raw: *mut u64,
) -> *const u8 {
    // SAFETY: promised by the caller.
    let (packed, len, raw) = unsafe { (packed.as_ref(), len.as_mut(), raw.as_mut()) };
    let (Some(packed), Some(len), Some(raw)) = (packed, len, raw) else {
        return std::ptr::null();
    };
    *len = packed.data.len() as u64;
    *raw = packed.raw;
    packed.data.as_ptr()
}

/// Unpacks bytes that `wp_packed_bytes` gave. Freed with `wp_chunk_free`.
///
/// # Safety
/// `data` is `len` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_chunk_unpack(data: *const u8, len: u64, raw: u64) -> *mut Chunk {
    guard(std::ptr::null_mut(), std::ptr::null_mut(), || {
        if data.is_null() {
            return Err(wrong());
        }
        // SAFETY: promised by the caller.
        let bytes = unsafe { std::slice::from_raw_parts(data, len as usize) };
        Ok(Box::into_raw(Box::new(Chunk::unpack(bytes, raw)?)))
    })
}

/// # Safety
/// `path` is a UTF-8 string, `error` a `WpError` or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_writer_new(path: *const c_char, error: *mut WpError) -> *mut Writer {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let path = unsafe { path_of(path) }?;
        Ok(Box::into_raw(Box::new(Writer::create(&path)?)))
    })
}

/// # Safety
/// `writer` from `wp_writer_new`, `packed` from `wp_packed_new`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_writer_add(
    writer: *mut Writer,
    kind: i32,
    packed: *const Packed,
    error: *mut WpError,
) -> i64 {
    guard(error, -2, || {
        // SAFETY: promised by the caller.
        let (writer, packed) = unsafe { (writer.as_mut(), packed.as_ref()) };
        let (writer, packed) = (writer.ok_or_else(wrong)?, packed.ok_or_else(wrong)?);
        Ok(i64::from(writer.add(kind as u8, packed)?))
    })
}

/// The new number, -1 when `source` no longer holds the chunk, -2 on error.
///
/// # Safety
/// `writer` from `wp_writer_new`, `source` a UTF-8 string, `entry` one entry.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_writer_copy(
    writer: *mut Writer,
    source: *const c_char,
    entry: *const WpEntry,
    error: *mut WpError,
) -> i64 {
    guard(error, -2, || {
        // SAFETY: promised by the caller.
        let (writer, source, e) = unsafe { (writer.as_mut(), path_of(source)?, entry.as_ref()) };
        let (writer, e) = (writer.ok_or_else(wrong)?, e.ok_or_else(wrong)?);
        let entry = Entry {
            kind: e.kind as u8,
            offset: e.offset,
            stored: e.stored,
            raw: e.raw,
            crc: e.crc,
        };
        Ok(writer.copy(&source, entry)?.map_or(-1, i64::from))
    })
}

fn give(out: *mut WpEntry, entry: Option<Entry>) -> i32 {
    // SAFETY: null or an entry of the caller.
    match (unsafe { out.as_mut() }, entry) {
        (Some(out), Some(e)) => {
            *out = WpEntry {
                kind: i32::from(e.kind),
                offset: e.offset,
                stored: e.stored,
                raw: e.raw,
                crc: e.crc,
            };
            1
        }
        _ => 0,
    }
}

/// # Safety
/// `writer` from `wp_writer_new`, `out` one entry.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_writer_entry(
    writer: *const Writer,
    index: u32,
    out: *mut WpEntry,
) -> i32 {
    // SAFETY: promised by the caller.
    let writer = unsafe { writer.as_ref() };
    give(out, writer.and_then(|w| w.entry(index)))
}

/// Ends and frees the writer. 1 when the file is in place.
///
/// # Safety
/// `writer` from `wp_writer_new`, not used afterwards.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_writer_finish(
    writer: *mut Writer,
    keep_existing: i32,
    error: *mut WpError,
) -> i32 {
    guard(error, 0, || {
        if writer.is_null() {
            return Err(wrong());
        }
        // SAFETY: promised by the caller.
        let writer = unsafe { Box::from_raw(writer) };
        writer.finish(keep_existing != 0)?;
        Ok(1)
    })
}

/// Gives up: the old file stays as it was.
///
/// # Safety
/// `writer` from `wp_writer_new` and not finished, or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_writer_free(writer: *mut Writer) {
    if !writer.is_null() {
        // SAFETY: promised by the caller.
        drop(unsafe { Box::from_raw(writer) });
    }
}

/// # Safety
/// `path` is a UTF-8 string, `error` a `WpError` or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_reader_open(path: *const c_char, error: *mut WpError) -> *mut Reader {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let path = unsafe { path_of(path) }?;
        Ok(Box::into_raw(Box::new(Reader::open(&path)?)))
    })
}

/// # Safety
/// `reader` from `wp_reader_open`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_reader_count(reader: *const Reader) -> u32 {
    // SAFETY: promised by the caller.
    unsafe { reader.as_ref() }.map_or(0, |r| r.entries().len() as u32)
}

/// # Safety
/// `reader` from `wp_reader_open`, `out` one entry.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_reader_entry(
    reader: *const Reader,
    index: u32,
    out: *mut WpEntry,
) -> i32 {
    // SAFETY: promised by the caller.
    let reader = unsafe { reader.as_ref() };
    give(out, reader.and_then(|r| r.entries().get(index as usize).copied()))
}

/// May be called from several threads for one reader.
///
/// # Safety
/// `reader` from `wp_reader_open`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_reader_read(
    reader: *const Reader,
    index: u32,
    error: *mut WpError,
) -> *mut Chunk {
    guard(error, std::ptr::null_mut(), || {
        // SAFETY: promised by the caller.
        let reader = unsafe { reader.as_ref() }.ok_or_else(wrong)?;
        Ok(Box::into_raw(Box::new(reader.read(index)?)))
    })
}

/// # Safety
/// `reader` from `wp_reader_open`, not used afterwards, or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_reader_free(reader: *mut Reader) {
    if !reader.is_null() {
        // SAFETY: promised by the caller.
        drop(unsafe { Box::from_raw(reader) });
    }
}

/// Part `index` of a chunk; its data lives as long as the chunk.
///
/// # Safety
/// `chunk` from `wp_reader_read`, `out` one part.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_chunk_part(chunk: *const Chunk, index: u32, out: *mut WpPart) -> i32 {
    // SAFETY: promised by the caller.
    let (chunk, out) = unsafe { (chunk.as_ref(), out.as_mut()) };
    let (Some(chunk), Some(out)) = (chunk, out) else { return 0 };
    let Some(part) = chunk.parts.get(index as usize) else { return 0 };
    *out = match part {
        Part::Bytes(d) => {
            WpPart { kind: 0, a: 0, b: 0, data: d.as_ptr().cast(), len: d.len() as u64 }
        }
        Part::Numbers { values, stride } => WpPart {
            kind: 1,
            a: 0,
            b: *stride as u32,
            data: values.as_ptr().cast(),
            len: values.len() as u64,
        },
        Part::Pixels { width, height, data } => WpPart {
            kind: 2,
            a: *width,
            b: *height,
            data: data.as_ptr().cast(),
            len: u64::from(*width) * 4,
        },
    };
    1
}

/// # Safety
/// `chunk` from `wp_reader_read`, not used afterwards, or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wp_chunk_free(chunk: *mut Chunk) {
    if !chunk.is_null() {
        // SAFETY: promised by the caller.
        drop(unsafe { Box::from_raw(chunk) });
    }
}
