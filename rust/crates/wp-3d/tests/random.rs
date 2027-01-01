//! Many operations in a fixed random order: each is applied or refused, none
//! ends the program, and the mesh stays sound.

mod common;
use common::*;

const LINES: [&str; 36] = [
    "sel f all",
    "sel f 0",
    "sel f 1,3",
    "sel v 0,1",
    "sel v 2-5",
    "sel e all",
    "sel none",
    "sel invert",
    "sel grow",
    "sel mode e",
    "sel mode f",
    "sel mode v",
    "sel facing up",
    "ext 0.2",
    "ext -0.1 mode=each",
    "ext 0.1 mode=normals",
    "ins 0.05",
    "ins 0.02 each=1",
    "bev 0.03",
    "bev 0.02 3",
    "bev 0.05 verts=1",
    "cut 1",
    "knife -1,0,0 1,0.3,0.1",
    "bridge",
    "fill",
    "merge",
    "merge 0.05",
    "diss",
    "del",
    "split",
    "flip",
    "connect",
    "sub",
    "mv 0.1 0.2 0 soft=0.5",
    "mark sharp",
    "uv unwrap",
];

#[test]
fn any_order_of_operations_is_survived() {
    let mut seed = 0x2545_f491_4f6c_dd1du64;
    let mut next = |n: usize| {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        (seed % n as u64) as usize
    };
    for round in 0..1000 {
        let shape =
            ["cube", "plane cuts=3", "cyl seg=7", "sph seg=8 rings=4", "stairs", "arch seg=4"];
        let mut s = make(&format!("obj + {}", shape[next(shape.len())]));
        let mut done = Vec::new();
        for _ in 0..25 {
            let line = LINES[next(LINES.len())];
            done.push(line);
            let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
                let mut t = s.clone();
                wp_3d::apply(&mut t, line).map(|()| t)
            }));
            match result {
                Ok(Ok(t)) => s = t,
                Ok(Err(_)) => {}
                Err(_) => panic!("round {round}: {done:?}"),
            }
            let m = s.mesh_of(s.state.sel.obj).unwrap();
            m.check().unwrap_or_else(|e| panic!("{e}: {done:?}"));
            if m.corner.len() > 4000 {
                break;
            }
        }
    }
}
