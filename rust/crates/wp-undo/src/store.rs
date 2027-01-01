//! Where the compressed steps live: in memory, and above the budget in a file.

use std::collections::VecDeque;
use std::fs::{File, OpenOptions};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex, MutexGuard, Weak};

enum Place {
    Memory(Arc<Vec<u8>>),
    Disk(u64),
}

pub struct Entry {
    len: usize,
    place: Mutex<Place>,
}

/// Bytes that all steps together take.
#[derive(Clone, Copy, Debug, Default)]
pub struct Usage {
    pub memory: usize,
    pub disk: usize,
}

struct Store {
    /// In memory, the oldest first. Entries that are gone are skipped.
    queue: VecDeque<Weak<Entry>>,
    used: Usage,
    budget: usize,
    /// None: the temporary folder of the system.
    dir: Option<PathBuf>,
    file: Option<File>,
    end: u64,
}

static STORE: Mutex<Store> = Mutex::new(Store {
    queue: VecDeque::new(),
    used: Usage { memory: 0, disk: 0 },
    budget: usize::MAX,
    dir: None,
    file: None,
    end: 0,
});

/// A panic elsewhere must not make undo impossible.
fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

/// A file that disappears with the program, also when it crashes.
fn temporary(dir: &Path) -> std::io::Result<File> {
    let nanos = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0, |d| d.as_nanos());
    let path = dir.join(format!("widerpro-undo-{}-{nanos}.tmp", std::process::id()));
    let mut o = OpenOptions::new();
    o.read(true).write(true).create_new(true);
    #[cfg(windows)]
    {
        use std::os::windows::fs::OpenOptionsExt;
        const FILE_FLAG_DELETE_ON_CLOSE: u32 = 0x0400_0000;
        const FILE_ATTRIBUTE_TEMPORARY: u32 = 0x0000_0100;
        o.custom_flags(FILE_FLAG_DELETE_ON_CLOSE).attributes(FILE_ATTRIBUTE_TEMPORARY);
    }
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        o.mode(0o600);
    }
    let file = o.open(&path)?;
    #[cfg(unix)]
    std::fs::remove_file(&path)?;
    Ok(file)
}

impl Store {
    fn write(&mut self, data: &[u8]) -> std::io::Result<u64> {
        if self.file.is_none() {
            let dir = self.dir.clone().unwrap_or_else(std::env::temp_dir);
            self.file = Some(temporary(&dir)?);
            self.end = 0;
        }
        let at = self.end;
        let file = self.file.as_mut().expect("just opened");
        file.seek(SeekFrom::Start(at))?;
        file.write_all(data)?;
        self.end += data.len() as u64;
        Ok(at)
    }

    fn shrink(&mut self) {
        while self.used.memory > self.budget {
            let Some(oldest) = self.queue.pop_front() else { return };
            let Some(entry) = oldest.upgrade() else { continue };
            let mut place = lock(&entry.place);
            if let Place::Memory(data) = &*place {
                let Ok(at) = self.write(data) else {
                    // The disk is full or not writable: memory it is.
                    self.queue.push_front(oldest);
                    return;
                };
                *place = Place::Disk(at);
                self.used.memory -= entry.len;
                self.used.disk += entry.len;
            }
            drop(place);
            // This may be the last reference, and its drop needs the store.
            self.graveyard(entry);
        }
    }

    /// Counts an entry whose last other owner went away while it was moved.
    fn graveyard(&mut self, entry: Arc<Entry>) {
        if let Some(e) = Arc::into_inner(entry) {
            self.forget(&e);
            std::mem::forget(e);
        }
    }

    fn forget(&mut self, entry: &Entry) {
        match &*lock(&entry.place) {
            Place::Memory(_) => self.used.memory -= entry.len,
            Place::Disk(_) => {
                self.used.disk -= entry.len;
                if self.used.disk == 0 {
                    self.file = None; // Gives the space back
                }
            }
        }
    }
}

impl Entry {
    pub fn len(&self) -> usize {
        self.len
    }

    pub fn read(&self) -> Option<Arc<Vec<u8>>> {
        let at = match &*lock(&self.place) {
            Place::Memory(data) => return Some(data.clone()),
            Place::Disk(at) => *at,
        };
        let mut store = lock(&STORE);
        let file = store.file.as_mut()?;
        let mut data = vec![0; self.len];
        file.seek(SeekFrom::Start(at)).ok()?;
        file.read_exact(&mut data).ok()?;
        Some(Arc::new(data))
    }
}

impl Drop for Entry {
    fn drop(&mut self) {
        lock(&STORE).forget(self);
    }
}

pub fn keep(data: Vec<u8>) -> Arc<Entry> {
    let len = data.len();
    let entry = Arc::new(Entry { len, place: Mutex::new(Place::Memory(Arc::new(data))) });
    let mut store = lock(&STORE);
    store.used.memory += len;
    store.queue.push_back(Arc::downgrade(&entry));
    if store.queue.len() > 4096
        && store.queue.len() > 2 * store.queue.iter().filter(|e| e.strong_count() > 0).count()
    {
        store.queue.retain(|e| e.strong_count() > 0);
    }
    store.shrink();
    entry
}

/// How much memory all steps together may use, and where the rest goes.
pub fn set_budget(bytes: usize, dir: &Path) {
    let mut store = lock(&STORE);
    store.budget = bytes;
    if store.file.is_none() {
        store.dir = Some(dir.to_path_buf());
    }
    store.shrink();
}

pub fn usage() -> Usage {
    lock(&STORE).used
}
