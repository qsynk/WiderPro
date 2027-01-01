//! Model files in and out. Every test model is made here by code.

mod common;
use common::*;
use std::path::PathBuf;
use wp_3d::Space;
use wp_3d::io::{export, import};
use wp_3d::render::{self, View};

fn folder(name: &str) -> PathBuf {
    let dir = PathBuf::from(env!("CARGO_TARGET_TMPDIR")).join(name);
    std::fs::create_dir_all(&dir).unwrap();
    dir
}

fn read(path: &std::path::Path) -> (Space, wp_3d::io::Report) {
    let mut s = Space::new();
    let r = import(&mut s, path, "", &mut |_| true).unwrap_or_else(|e| panic!("{e}"));
    (s, r)
}

fn extent(s: &Space) -> [f64; 3] {
    let items = render::collect(s).unwrap();
    let corners = items.iter().flat_map(|i| [i.geo.bounds.0, i.geo.bounds.1]);
    let (lo, hi) = wp_3d::mesh::bounds(corners).unwrap();
    [hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]]
}

fn picture(s: &Space) -> Vec<u32> {
    let mut v = View::new(160, 160);
    v.camera = Some(wp_3d::model::Camera {
        eye: [2.0, 1.6, 3.5],
        target: [0.0, 0.8, 0.0],
        ..Default::default()
    });
    v.flags = render::NO_SHADOW | render::NO_LINES;
    render::render(s, &v, render::COLOR).unwrap().color
}

/// The share of pixels that differ noticeably.
fn differ(a: &[u32], b: &[u32]) -> f64 {
    let far =
        |x: u32, y: u32| (0..4).any(|k| (x >> (8 * k) & 255).abs_diff(y >> (8 * k) & 255) > 24);
    a.iter().zip(b).filter(|(x, y)| far(**x, **y)).count() as f64 / a.len() as f64
}

#[test]
fn glb_keeps_shapes_colours_textures_and_places() {
    let mut s = make(
        "obj + cube at=0,0.5,0 color=#d04030 name=box\nobj + sph at=0,1.4,0 r=0.4 color=#3060d0\nuv box",
    );
    let id = s.new_id();
    let px =
        (0..16).map(|i| if (i + i / 4) % 2 == 0 { 0xffffff00u32 } else { 0xff00a000 }).collect();
    s.pictures.insert(id, wp_3d::model::Picture { w: 4, h: 4, px }.into());
    wp_3d::apply(
        &mut s,
        &format!("mat + check picture={id} color=#ffffff\nsel obj box\nuv box\nmat use check"),
    )
    .unwrap();
    let path = folder("glb").join("scene.glb");
    let report = export(&s, &path, "").unwrap();
    assert_eq!((report.meshes, report.pictures), (2, 1));
    let (back, report) = read(&path);
    assert_eq!((report.meshes, report.pictures), (2, 1), "{:?}", report.notes);
    assert!(
        differ(&picture(&s), &picture(&back)) < 0.01,
        "{}",
        differ(&picture(&s), &picture(&back))
    );
    // A cube split by its flat sides is whole again.
    let cube = back.state.objects.iter().find(|(_, o)| o.name == "box").unwrap().0;
    assert_eq!(back.mesh_of(*cube).unwrap().pos.len(), 8);
}

#[test]
fn a_posed_figure_goes_through_glb_with_its_bones() {
    let mut s = make("obj + mannequin name=doll");
    wp_3d::apply(&mut s, "pose doll leftUpperArm 0 0 30\npose doll head 0 40 0").unwrap();
    let path = folder("figure").join("doll.vrm.glb");
    let report = export(&s, &path, "").unwrap();
    assert!(report.bones > 40);
    let (mut back, report) = read(&path);
    assert_eq!(report.bones, 49, "{:?}", report.notes);
    let before = extent(&s);
    let after = extent(&back);
    assert!((0..3).all(|i| (before[i] - after[i]).abs() < 0.01), "{before:?} {after:?}");
    assert!(differ(&picture(&s), &picture(&back)) < 0.03);
    // The bones still move it.
    let rig = *back.state.objects.iter().find(|(_, o)| o.skel.is_some()).unwrap().0;
    wp_3d::apply(&mut back, &format!("pose {rig} rightUpperArm 0 0 -60")).unwrap();
    assert!(differ(&picture(&s), &picture(&back)) > 0.01);
}

/// A GLB by hand: one triangle on two joints, a shape, a clip and the VRM
/// names of the parts.
fn vrm(path: &std::path::Path) {
    let mut bin: Vec<u8> = Vec::new();
    let floats = |bin: &mut Vec<u8>, v: &[f32]| {
        let at = bin.len();
        bin.extend(v.iter().flat_map(|x| x.to_le_bytes()));
        (at, v.len() * 4)
    };
    let pos = floats(&mut bin, &[-0.5, 0.0, 0.0, 0.5, 0.0, 0.0, 0.0, 1.0, 0.0]);
    let joints_at = bin.len();
    bin.extend([0u8, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0]);
    let weights = floats(&mut bin, &[1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0]);
    let morph = floats(&mut bin, &[0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.5, 0.0]);
    let times = floats(&mut bin, &[0.0, 1.0]);
    let moves = floats(&mut bin, &[0.0, 0.5, 0.0, 1.0, 0.5, 0.0]);
    let views: Vec<_> = [pos, (joints_at, 12), weights, morph, times, moves]
        .iter()
        .map(|&(o, l)| serde_json::json!({ "buffer": 0, "byteOffset": o, "byteLength": l }))
        .collect();
    let acc = |view: usize, kind: &str, count: usize, part: u32| serde_json::json!({ "bufferView": view, "type": kind, "count": count, "componentType": part });
    let mut accessors = vec![
        acc(0, "VEC3", 3, 5126),
        acc(1, "VEC4", 3, 5121),
        acc(2, "VEC4", 3, 5126),
        acc(3, "VEC3", 3, 5126),
        acc(4, "SCALAR", 2, 5126),
        acc(5, "VEC3", 2, 5126),
    ];
    accessors[0]["min"] = serde_json::json!([-0.5, 0, 0]);
    accessors[0]["max"] = serde_json::json!([0.5, 1, 0]);
    let doc = serde_json::json!({
        "asset": { "version": "2.0" },
        "buffers": [{ "byteLength": bin.len() }],
        "bufferViews": views,
        "accessors": accessors,
        "scenes": [{ "nodes": [0, 2] }],
        "nodes": [
            { "name": "hips", "children": [1] },
            { "name": "head", "translation": [0, 0.5, 0] },
            { "name": "body", "mesh": 0, "skin": 0 },
        ],
        "skins": [{ "joints": [0, 1] }],
        "meshes": [{ "primitives": [{
            "attributes": { "POSITION": 0, "JOINTS_0": 1, "WEIGHTS_0": 2 },
            "targets": [{ "POSITION": 3 }], "material": 0 }],
            "extras": { "targetNames": ["stretch"] } }],
        "materials": [{ "pbrMetallicRoughness": { "baseColorFactor": [1, 0, 0, 1] },
            "doubleSided": true }],
        "animations": [{ "name": "step", "samplers": [{ "input": 4, "output": 5 }],
            "channels": [{ "sampler": 0, "target": { "node": 1, "path": "translation" } }] }],
        "extensionsUsed": ["VRMC_vrm"],
        "extensions": { "VRMC_vrm": {
            "specVersion": "1.0",
            "humanoid": { "humanBones": { "hips": { "node": 0 }, "head": { "node": 1 } } },
            "expressions": { "preset": { "happy": {
                "morphTargetBinds": [{ "node": 2, "index": 0, "weight": 1.0 }] } } },
        } },
    });
    let mut json = serde_json::to_vec(&doc).unwrap();
    json.resize(json.len().next_multiple_of(4), b' ');
    bin.resize(bin.len().next_multiple_of(4), 0);
    let mut out = b"glTF".to_vec();
    for v in [2, 28 + json.len() + bin.len(), json.len()] {
        out.extend((v as u32).to_le_bytes());
    }
    out.extend(b"JSON");
    out.extend(&json);
    out.extend((bin.len() as u32).to_le_bytes());
    out.extend(b"BIN\0");
    out.extend(&bin);
    std::fs::write(path, out).unwrap();
}

#[test]
fn a_vrm_has_parts_of_a_person_expressions_and_clips() {
    let path = folder("vrm").join("tiny.vrm");
    vrm(&path);
    let (mut s, report) = read(&path);
    assert_eq!((report.bones, report.clips, report.shapes), (2, 1, 1), "{:?}", report.notes);
    let rig = *s.state.objects.iter().find(|(_, o)| o.skel.is_some()).unwrap().0;
    let outline = wp_3d::query::query(&s, "outline").unwrap();
    assert!(outline.contains("\"human\":\"head\"") && outline.contains("happy"), "{outline}");
    let tall = |s: &Space| extent(s)[1];
    // The third point hangs on the head, half a metre up.
    assert!((tall(&s) - 1.5).abs() < 1e-5);
    wp_3d::apply(&mut s, &format!("expr {rig} happy")).unwrap();
    assert!((tall(&s) - 2.0).abs() < 1e-5);
    wp_3d::apply(&mut s, &format!("expr {rig} happy 0\nclip {rig} step time=1")).unwrap();
    assert!(extent(&s)[0] > 1.4, "{:?}", extent(&s));
}

#[test]
fn obj_with_mtl_stl_and_ply() {
    let dir = folder("plain");
    let s = make("obj + cube at=0,0.5,0 color=#20a060\nobj + cyl at=2,0.5,0 seg=8 color=#d0a000");
    for ext in ["obj", "stl"] {
        let path = dir.join(format!("two.{ext}"));
        export(&s, &path, "").unwrap();
        let mut back = Space::new();
        let options = if ext == "stl" { "up=y" } else { "" };
        let report = import(&mut back, &path, options, &mut |_| true).unwrap();
        let (a, b) = (extent(&s), extent(&back));
        assert!((0..3).all(|i| (a[i] - b[i]).abs() < 1e-3), "{ext}: {a:?} {b:?}");
        assert_eq!(report.triangles, 40, "{ext}");
        if ext == "obj" {
            assert_eq!(report.meshes, 2);
            let colours: Vec<u32> = back.state.materials.values().map(|m| m.color).collect();
            assert!(colours.contains(&0x20a060), "{colours:x?}");
        }
    }
    let ascii = "ply\nformat ascii 1.0\nelement vertex 4\nproperty float x\nproperty float y\n\
        property float z\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n\
        0 0 0\n1 0 0\n1 1 0\n0 1 0\n4 0 1 2 3\n";
    std::fs::write(dir.join("q.ply"), ascii).unwrap();
    assert_eq!(read(&dir.join("q.ply")).1.triangles, 2);
    let mut binary = b"ply\nformat binary_little_endian 1.0\nelement vertex 3\nproperty float x\n\
        property float y\nproperty float z\nelement face 1\n\
        property list uchar uint vertex_indices\nend_header\n"
        .to_vec();
    for v in [0.0f32, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0] {
        binary.extend(v.to_le_bytes());
    }
    binary.push(3);
    for i in 0..3u32 {
        binary.extend(i.to_le_bytes());
    }
    std::fs::write(dir.join("b.ply"), binary).unwrap();
    assert_eq!(read(&dir.join("b.ply")).1.triangles, 1);
}

#[test]
fn a_small_fbx() {
    let text = r#"; FBX 7.4.0 project file
FBXHeaderExtension:  {
    FBXHeaderVersion: 1003
    FBXVersion: 7400
}
GlobalSettings:  {
    Version: 1000
    Properties70:  {
        P: "UpAxis", "int", "Integer", "",1
        P: "UpAxisSign", "int", "Integer", "",1
        P: "FrontAxis", "int", "Integer", "",2
        P: "FrontAxisSign", "int", "Integer", "",1
        P: "CoordAxis", "int", "Integer", "",0
        P: "CoordAxisSign", "int", "Integer", "",1
        P: "UnitScaleFactor", "double", "Number", "",1
    }
}
Objects:  {
    Geometry: 100, "Geometry::", "Mesh" {
        Vertices: *12 {
            a: 0,0,0,100,0,0,100,200,0,0,200,0
        }
        PolygonVertexIndex: *4 {
            a: 0,1,2,-4
        }
    }
    Model: 200, "Model::Sign", "Mesh" {
        Version: 232
    }
    Material: 300, "Material::paint", "" {
        Version: 102
        Properties70:  {
            P: "DiffuseColor", "Color", "", "A",0,0,1
        }
    }
}
Connections:  {
    C: "OO",200,0
    C: "OO",100,200
    C: "OO",300,200
}
"#;
    let path = folder("fbx").join("sign.fbx");
    std::fs::write(&path, text).unwrap();
    let (s, report) = read(&path);
    assert_eq!(
        (report.meshes, report.triangles, report.materials),
        (1, 2, 1),
        "{:?}",
        report.notes
    );
    let size = extent(&s);
    // Centimetres in the file.
    assert!((size[0] - 1.0).abs() < 1e-5 && (size[1] - 2.0).abs() < 1e-5, "{size:?}");
    assert!(s.state.materials.values().any(|m| m.color == 0x0000ff));
}

#[test]
fn damaged_and_strange_files_are_refused() {
    let dir = folder("bad");
    let good = dir.join("good.glb");
    export(&make("obj + mannequin"), &good, "").unwrap();
    let data = std::fs::read(&good).unwrap();
    let mut s = Space::new();
    let before = s.hash();
    for (name, bytes) in [
        ("cut.glb", data[..data.len() / 2].to_vec()),
        ("noise.glb", (0..4000u32).map(|i| (i.wrapping_mul(2654435761) >> 13) as u8).collect()),
        ("noise.fbx", b"FBX nonsense".to_vec()),
        ("empty.obj", Vec::new()),
        ("short.stl", vec![0; 90]),
        ("big.ply", b"ply\nformat ascii 1.0\nelement vertex 999999999\nend_header\n".to_vec()),
        ("far.obj", b"v 0 0 0\nf 1 2 3\n".to_vec()),
        ("model.xyz", b"hello".to_vec()),
    ] {
        std::fs::write(dir.join(name), bytes).unwrap();
        assert!(import(&mut s, &dir.join(name), "", &mut |_| true).is_err(), "{name}");
    }
    // Every byte changed in turn, here and there: never a crash.
    for i in (0..data.len().min(4000)).step_by(97) {
        let mut bytes = data.clone();
        bytes[i] ^= 0xff;
        std::fs::write(dir.join("flip.glb"), &bytes).unwrap();
        let _ = import(&mut Space::new(), &dir.join("flip.glb"), "", &mut |_| true);
    }
    assert!(import(&mut s, &good, "", &mut |done| done < 0.2).unwrap_err().contains("cancelled"));
    assert!(import(&mut s, &good, "sclae=2", &mut |_| true).is_err());
    assert_eq!(s.hash(), before, "a failed import changes nothing");
}
