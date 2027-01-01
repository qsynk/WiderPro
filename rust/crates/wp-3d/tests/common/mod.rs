use wp_3d::Space;
use wp_3d::math::*;
use wp_3d::mesh::Mesh;

#[allow(dead_code)]
pub fn make(script: &str) -> Space {
    let mut s = Space::new();
    wp_3d::apply(&mut s, script).unwrap_or_else(|e| panic!("{e}\n{script}"));
    s
}

/// The current object's mesh with its modifiers.
#[allow(dead_code)]
pub fn mesh(s: &Space) -> Mesh {
    (*wp_3d::eval::modified(s, s.state.sel.obj).unwrap()).clone()
}

/// Edges with one face, and with more than two.
#[allow(dead_code)]
pub fn open_and_bad(m: &Mesh) -> (usize, usize) {
    let e = m.edges();
    (e.list.iter().filter(|e| e.count == 1).count(), e.list.iter().filter(|e| e.count > 2).count())
}

#[allow(dead_code)]
pub fn volume(m: &Mesh) -> f64 {
    let mut tris = Vec::new();
    let mut v = 0.0;
    for f in 0..m.faces() {
        tris.clear();
        m.triangulate(f, &mut tris);
        let c = m.verts_of(f);
        for t in &tris {
            let p = t.map(|i| m.p(c[i as usize]));
            v += dot(p[0], cross(p[1], p[2])) / 6.0;
        }
    }
    v
}

#[allow(dead_code)]
pub fn closed(m: &Mesh, what: &str) {
    assert_eq!(open_and_bad(m), (0, 0), "{what} is not closed");
    m.check().unwrap();
}
