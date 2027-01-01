use std::fs;
use std::path::{Path, PathBuf};
use wp_project::{Packed, Part, Reader, Writer};

fn folder(name: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("wp-project-{name}-{}", std::process::id()));
    let _ = fs::remove_dir_all(&dir);
    fs::create_dir_all(&dir).unwrap();
    dir
}

fn parts(seed: u8) -> Vec<Part> {
    vec![
        Part::Bytes(vec![seed; 100]),
        Part::Numbers { values: vec![1.5, -2.001, 3e9, 0.0, 7.25, -0.5], stride: 3 },
        Part::Pixels { width: 3, height: 2, data: (0..24).map(|v| v * 9 + seed).collect() },
    ]
}

fn write(path: &Path) {
    let mut w = Writer::create(path).unwrap();
    for seed in [1, 2] {
        w.add(seed, &Packed::new(&parts(seed), 1).unwrap()).unwrap();
    }
    w.finish(false).unwrap();
}

#[test]
fn what_is_written_comes_back_and_can_be_copied() {
    let dir = folder("round");
    let path = dir.join("a.wpro");
    write(&path);
    let reader = Reader::open(&path).unwrap();
    assert_eq!(reader.read(1).unwrap().parts, parts(2));
    let mut w = Writer::create(&path).unwrap();
    assert_eq!(w.copy(&path, reader.entries()[1]).unwrap(), Some(0));
    let mut wrong = reader.entries()[0];
    wrong.crc ^= 1;
    assert_eq!(w.copy(&path, wrong).unwrap(), None);
    drop(reader);
    w.finish(false).unwrap();
    assert_eq!(Reader::open(&path).unwrap().read(0).unwrap().parts, parts(2));
    assert_eq!(fs::read_dir(&dir).unwrap().count(), 1);
    let _ = fs::remove_dir_all(dir);
}

#[test]
fn unfinished_and_unwanted_files_leave_the_old_one() {
    let dir = folder("keep");
    let path = dir.join("a.wpro");
    write(&path);
    let before = fs::read(&path).unwrap();
    drop(Writer::create(&path).unwrap());
    let w = Writer::create(&path).unwrap();
    assert!(w.finish(true).is_err());
    assert_eq!(fs::read(&path).unwrap(), before);
    assert_eq!(fs::read_dir(&dir).unwrap().count(), 1);
    let _ = fs::remove_dir_all(dir);
}

#[test]
fn damage_is_noticed_without_a_crash() {
    let dir = folder("damage");
    let path = dir.join("a.wpro");
    write(&path);
    let good = fs::read(&path).unwrap();
    for at in 0..good.len() {
        let mut bad = good.clone();
        bad[at] ^= 0x55;
        fs::write(&path, &bad).unwrap();
        if let Ok(reader) = Reader::open(&path) {
            for i in 0..reader.entries().len() as u32 {
                let _ = reader.read(i);
            }
        }
    }
    for length in 0..good.len() {
        fs::write(&path, &good[..length]).unwrap();
        assert!(Reader::open(&path).is_err());
    }
    let _ = fs::remove_dir_all(dir);
}
