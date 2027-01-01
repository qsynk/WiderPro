use crate::{FOOTER, HEADER, INDEX_ENTRY, MAGIC, Packed, VERSION};
use std::collections::HashMap;
use std::fs::{self, File, OpenOptions};
use std::io::{self, BufWriter, Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU32, Ordering};
use std::time::{Duration, SystemTime};

/// Where a chunk lies in a file.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Entry {
    pub kind: u8,
    pub offset: u64,
    pub stored: u64,
    pub raw: u64,
    pub crc: u32,
}

impl Entry {
    pub(crate) fn write(&self, out: &mut Vec<u8>) {
        out.push(self.kind);
        out.extend_from_slice(&self.offset.to_le_bytes());
        out.extend_from_slice(&self.stored.to_le_bytes());
        out.extend_from_slice(&self.raw.to_le_bytes());
        out.extend_from_slice(&self.crc.to_le_bytes());
    }
}

/// Writes a new file beside the one it replaces and moves it into place at the
/// end. The old file stays whole whatever happens; dropped without `finish`,
/// nothing is left behind.
pub struct Writer {
    target: PathBuf,
    temp: PathBuf,
    out: Option<BufWriter<File>>,
    at: u64,
    entries: Vec<Entry>,
    sources: HashMap<PathBuf, File>,
    buffer: Vec<u8>,
}

fn temp_prefix(target: &Path) -> String {
    let name = target.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
    // Long names must not make the temporary name too long.
    let short: String = name.chars().take(40).collect();
    format!(".{short}.wptmp-")
}

// Files left by a program that was killed while it saved.
fn remove_leftovers(folder: &Path, prefix: &str) {
    let Ok(list) = fs::read_dir(folder) else { return };
    for entry in list.flatten() {
        if !entry.file_name().to_string_lossy().starts_with(prefix) {
            continue;
        }
        let age = entry
            .metadata()
            .and_then(|m| m.modified())
            .ok()
            .and_then(|t| SystemTime::now().duration_since(t).ok());
        if age.is_some_and(|a| a > Duration::from_secs(3600)) {
            let _ = fs::remove_file(entry.path());
        }
    }
}

impl Writer {
    pub fn create(path: &Path) -> io::Result<Writer> {
        static COUNT: AtomicU32 = AtomicU32::new(0);
        // A link stays a link: what it points to is replaced.
        let target = match fs::symlink_metadata(path) {
            Ok(m) if m.file_type().is_symlink() => fs::canonicalize(path)?,
            _ => path.to_path_buf(),
        };
        let folder = match target.parent() {
            Some(p) if !p.as_os_str().is_empty() => p.to_path_buf(),
            _ => PathBuf::from("."),
        };
        let prefix = temp_prefix(&target);
        remove_leftovers(&folder, &prefix);
        let temp = folder.join(format!(
            "{prefix}{}-{}",
            std::process::id(),
            COUNT.fetch_add(1, Ordering::Relaxed)
        ));
        let file = OpenOptions::new().write(true).create(true).truncate(true).open(&temp)?;
        let mut writer = Writer {
            target,
            temp,
            out: Some(BufWriter::with_capacity(1 << 20, file)),
            at: 0,
            entries: Vec::new(),
            sources: HashMap::new(),
            buffer: Vec::new(),
        };
        let mut head = MAGIC.to_vec();
        head.extend_from_slice(&VERSION.to_le_bytes());
        writer.put(&head)?;
        debug_assert_eq!(writer.at, HEADER);
        Ok(writer)
    }

    fn put(&mut self, bytes: &[u8]) -> io::Result<()> {
        let out = self.out.as_mut().ok_or_else(|| io::Error::other("closed"))?;
        out.write_all(bytes)?;
        self.at += bytes.len() as u64;
        Ok(())
    }

    /// The number of the new chunk.
    pub fn add(&mut self, kind: u8, packed: &Packed) -> io::Result<u32> {
        let entry = Entry {
            kind,
            offset: self.at,
            stored: packed.data.len() as u64,
            raw: packed.raw,
            crc: packed.crc,
        };
        self.put(&packed.data)?;
        self.entries.push(entry);
        Ok(self.entries.len() as u32 - 1)
    }

    /// Copies a chunk out of an earlier file without unpacking it. `None` when
    /// that file no longer holds it; only a failed write is an error.
    pub fn copy(&mut self, source: &Path, entry: Entry) -> io::Result<Option<u32>> {
        if entry.stored > crate::MAX_RAW {
            return Ok(None);
        }
        let mut bytes = std::mem::take(&mut self.buffer);
        bytes.resize(entry.stored as usize, 0);
        let mut read = || -> io::Result<()> {
            if !self.sources.contains_key(source) {
                self.sources.insert(source.to_path_buf(), File::open(source)?);
            }
            let mut file = &self.sources[source];
            file.seek(SeekFrom::Start(entry.offset))?;
            file.read_exact(&mut bytes)
        };
        if read().is_err() || crc32fast::hash(&bytes) != entry.crc {
            self.buffer = bytes;
            return Ok(None);
        }
        let here = Entry { offset: self.at, ..entry };
        let written = self.put(&bytes);
        self.buffer = bytes;
        written?;
        self.entries.push(here);
        Ok(Some(self.entries.len() as u32 - 1))
    }

    pub fn entry(&self, index: u32) -> Option<Entry> {
        self.entries.get(index as usize).copied()
    }

    /// Writes the index, makes sure everything is on the disk and moves the
    /// file into place. With `keep_existing` a file that is already there is
    /// not replaced.
    pub fn finish(mut self, keep_existing: bool) -> io::Result<()> {
        let index_at = self.at;
        let mut index = Vec::with_capacity(self.entries.len() * INDEX_ENTRY);
        for e in &self.entries {
            e.write(&mut index);
        }
        let mut footer = Vec::with_capacity(FOOTER);
        footer.extend_from_slice(&index_at.to_le_bytes());
        footer.extend_from_slice(&(self.entries.len() as u32).to_le_bytes());
        footer.extend_from_slice(&crc32fast::hash(&index).to_le_bytes());
        footer.extend_from_slice(crate::END_MAGIC);
        self.put(&index)?;
        self.put(&footer)?;
        let out = self.out.take().ok_or_else(|| io::Error::other("closed"))?;
        let file = out.into_inner().map_err(io::IntoInnerError::into_error)?;
        if let Ok(old) = fs::metadata(&self.target) {
            let _ = file.set_permissions(old.permissions());
        }
        file.sync_all()?;
        drop(file);
        // Windows cannot replace a file that is open.
        self.sources.clear();
        if keep_existing {
            match fs::hard_link(&self.temp, &self.target) {
                Ok(()) => {
                    let _ = fs::remove_file(&self.temp);
                }
                Err(e) if e.kind() == io::ErrorKind::AlreadyExists => return Err(e),
                // A file system without links.
                Err(_) => {
                    if self.target.exists() {
                        return Err(io::Error::from(io::ErrorKind::AlreadyExists));
                    }
                    fs::rename(&self.temp, &self.target)?;
                }
            }
        } else {
            fs::rename(&self.temp, &self.target)?;
        }
        self.temp = PathBuf::new();
        #[cfg(unix)]
        if let Some(folder) = self.target.parent() {
            let _ = File::open(folder).and_then(|f| f.sync_all());
        }
        Ok(())
    }
}

impl Drop for Writer {
    fn drop(&mut self) {
        self.out = None;
        if !self.temp.as_os_str().is_empty() {
            let _ = fs::remove_file(&self.temp);
        }
    }
}
