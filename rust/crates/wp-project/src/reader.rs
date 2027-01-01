use crate::{Chunk, END_MAGIC, Entry, FOOTER, HEADER, INDEX_ENTRY, MAGIC, VERSION};
use std::fs::File;
use std::io::{self, Read, Seek, SeekFrom};
use std::path::Path;
use std::sync::Mutex;

/// A project file opened for reading. Chunks can be read from several threads.
pub struct Reader {
    file: Mutex<File>,
    entries: Vec<Entry>,
}

fn bad(what: &str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, what)
}

fn u64_at(b: &[u8]) -> u64 {
    let mut v = [0; 8];
    v.copy_from_slice(&b[..8]);
    u64::from_le_bytes(v)
}

fn u32_at(b: &[u8]) -> u32 {
    u32::from_le_bytes([b[0], b[1], b[2], b[3]])
}

impl Reader {
    pub fn open(path: &Path) -> io::Result<Reader> {
        let mut file = File::open(path)?;
        let length = file.metadata()?.len();
        if length < HEADER + FOOTER as u64 {
            return Err(bad("the file is cut short"));
        }
        let mut head = [0; HEADER as usize];
        file.read_exact(&mut head)?;
        if &head[..MAGIC.len()] != MAGIC {
            return Err(bad("not a project file"));
        }
        if u32_at(&head[MAGIC.len()..]) > VERSION {
            return Err(io::Error::new(io::ErrorKind::Unsupported, "newer version"));
        }
        let mut footer = [0; FOOTER];
        file.seek(SeekFrom::Start(length - FOOTER as u64))?;
        file.read_exact(&mut footer)?;
        if &footer[16..] != END_MAGIC {
            return Err(bad("the file is cut short"));
        }
        let index_at = u64_at(&footer);
        let count = u32_at(&footer[8..]) as u64;
        let size = count * INDEX_ENTRY as u64;
        if index_at < HEADER || index_at.checked_add(size) != Some(length - FOOTER as u64) {
            return Err(bad("the list of contents is damaged"));
        }
        let mut index = vec![0; size as usize];
        file.seek(SeekFrom::Start(index_at))?;
        file.read_exact(&mut index)?;
        if crc32fast::hash(&index) != u32_at(&footer[12..]) {
            return Err(bad("the list of contents is damaged"));
        }
        let mut entries = Vec::with_capacity(count as usize);
        for e in index.chunks_exact(INDEX_ENTRY) {
            let entry = Entry {
                kind: e[0],
                offset: u64_at(&e[1..]),
                stored: u64_at(&e[9..]),
                raw: u64_at(&e[17..]),
                crc: u32_at(&e[25..]),
            };
            let inside = entry.offset >= HEADER
                && entry.offset.checked_add(entry.stored).is_some_and(|end| end <= index_at);
            if !inside {
                return Err(bad("the list of contents is damaged"));
            }
            entries.push(entry);
        }
        Ok(Reader { file: Mutex::new(file), entries })
    }

    pub fn entries(&self) -> &[Entry] {
        &self.entries
    }

    /// Reads, checks and unpacks one chunk.
    pub fn read(&self, index: u32) -> io::Result<Chunk> {
        let entry = *self.entries.get(index as usize).ok_or_else(|| bad("no such chunk"))?;
        let mut bytes = vec![0; entry.stored as usize];
        {
            let mut file = self.file.lock().map_err(|_| bad("lock"))?;
            file.seek(SeekFrom::Start(entry.offset))?;
            file.read_exact(&mut bytes)?;
        }
        if crc32fast::hash(&bytes) != entry.crc {
            return Err(bad("checksum"));
        }
        Chunk::unpack(&bytes, entry.raw)
    }
}
