mod common;
use common::*;
use wp_3d::save::{load, load_parts, part, part_names, save, state};

const SCENE: &str = "obj + mannequin name=doll\npose doll head 0 20 0\npose save nod\n\
    pose doll save nod\nobj + cube name=a at=1,0,0\nobj + sph name=b at=1,0.5,0\nsel obj a\n\
    bool - b\nmat + red color=#ff0000\nobj + plane\nsel f 0\nlt + point\nset cam/fov 30";

#[test]
fn everything_comes_back() {
    let mut s = make(&SCENE.replace("pose save nod\n", ""));
    let id = s.new_id();
    s.pictures.insert(id, wp_3d::model::Picture { w: 2, h: 1, px: vec![1, 0xffffffff] }.into());
    let bytes = save(&s);
    let back = load(&bytes).unwrap();
    assert_eq!(back.hash(), s.hash());
    let blocks: Vec<Vec<u8>> =
        (0..part_names(&s).len()).map(|i| part(&s, i).unwrap().data).collect();
    let slices: Vec<&[u8]> = blocks.iter().map(Vec::as_slice).collect();
    assert_eq!(load_parts(&state(&s), &slices).unwrap().hash(), s.hash());
    // Moving something leaves the names of the meshes as they were.
    let mut moved = s.clone();
    wp_3d::apply(&mut moved, "xf a pos=2,0,0\npose doll head 0 0 10").unwrap();
    assert_eq!(part_names(&moved), part_names(&s));
    wp_3d::apply(&mut moved, "sel obj a\nsel f 0\next 0.2").unwrap();
    assert_ne!(part_names(&moved), part_names(&s));
}

#[test]
fn damaged_data_is_refused() {
    let bytes = save(&make("obj + cube"));
    assert!(load(&[]).is_err() && load(b"WP3Dxxxxxxxxxxxx").is_err());
    for n in (1..bytes.len()).step_by(7) {
        let _ = load(&bytes[..n]);
        let mut changed = bytes.clone();
        changed[n] ^= 0x55;
        let _ = load(&changed);
    }
}
