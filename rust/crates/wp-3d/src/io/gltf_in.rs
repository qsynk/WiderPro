//! glTF 2.0, GLB, and VRM (a humanoid in a GLB).

use super::{Import, side_file, srgb_rgb, tidy};
use crate::math::*;
use crate::mesh::{Face, MAX_CORNERS, MAX_VERTS, Mesh, Morph, strongest};
use crate::model::*;
use serde_json::Value;
use std::collections::{BTreeMap, BTreeSet};
use std::path::Path;
use std::sync::Arc;

/// Data written into the file itself as text.
fn data_uri(uri: &str) -> Option<Vec<u8>> {
    let (head, body) = uri.strip_prefix("data:")?.split_once(',')?;
    if !head.ends_with(";base64") {
        return None;
    }
    let mut out = Vec::with_capacity(body.len() / 4 * 3);
    let (mut bits, mut have) = (0u32, 0);
    for c in body.bytes() {
        let v = match c {
            b'A'..=b'Z' => c - b'A',
            b'a'..=b'z' => c - b'a' + 26,
            b'0'..=b'9' => c - b'0' + 52,
            b'+' | b'-' => 62,
            b'/' | b'_' => 63,
            b'=' | b'\n' | b'\r' => continue,
            _ => return None,
        };
        bits = (bits << 6) | u32::from(v);
        have += 6;
        if have >= 8 {
            have -= 8;
            out.push((bits >> have) as u8);
        }
    }
    Some(out)
}

fn resource(folder: &Path, uri: &str) -> Option<Vec<u8>> {
    if uri.starts_with("data:") {
        return data_uri(uri);
    }
    // %20 and friends.
    let mut name = Vec::new();
    let b = uri.as_bytes();
    let mut i = 0;
    while i < b.len() {
        let hex = |c: u8| (c as char).to_digit(16);
        if b[i] == b'%'
            && i + 2 < b.len()
            && let (Some(h), Some(l)) = (hex(b[i + 1]), hex(b[i + 2]))
        {
            name.push((h * 16 + l) as u8);
            i += 3;
            continue;
        }
        name.push(b[i]);
        i += 1;
    }
    side_file(folder, &String::from_utf8_lossy(&name))
}

/// The JSON of a .gltf, or of the first part of a .glb.
fn json_of(data: &[u8]) -> Value {
    let text = if data.starts_with(b"glTF") {
        let len = data.get(12..16).map_or(0, |b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]));
        data.get(20..20 + len as usize).unwrap_or_default()
    } else {
        data
    };
    serde_json::from_slice(text).unwrap_or_default()
}

fn local(n: &gltf::Node) -> Xf {
    let (t, r, s) = n.transform().decomposed();
    Xf::trs(f64s(t), quat(r), f64s(s))
}

fn quat(r: [f32; 4]) -> Quat {
    Quat(r.map(f64::from)).normalised()
}

fn apply_local(o: &mut Object, xf: &Xf) {
    crate::ops::objects::set_local(o, xf);
}

/// The skeleton made of all joints of all skins.
struct Rig {
    object: u32,
    /// Node number to bone number.
    bone: BTreeMap<usize, u32>,
    bones: Vec<Bone>,
    rest: Vec<Xf>,
    /// Per node that is a root bone: what lies above it.
    above: BTreeMap<usize, Xf>,
}

struct Read<'a> {
    doc: &'a gltf::Document,
    buffers: &'a [Vec<u8>],
    parent: Vec<Option<usize>>,
    world: Vec<Xf>,
}

fn build_rig(
    im: &mut Import,
    r: &Read,
    root: u32,
    human: &BTreeMap<usize, String>,
) -> Result<Option<Rig>, String> {
    let joints: BTreeSet<usize> =
        r.doc.skins().flat_map(|s| s.joints().map(|j| j.index()).collect::<Vec<_>>()).collect();
    if joints.is_empty() {
        return Ok(None);
    }
    // The nodes between joints belong to the skeleton too.
    let mut all = joints.clone();
    for &j in &joints {
        let mut between = Vec::new();
        let mut at = r.parent[j];
        let mut steps = 0;
        while let Some(p) = at {
            if all.contains(&p) {
                all.extend(between.drain(..));
                break;
            }
            between.push(p);
            at = r.parent[p];
            steps += 1;
            if steps > r.parent.len() {
                return Err("the nodes of the file run in a circle".into());
            }
        }
    }
    if all.len() > 2000 {
        return Err("too many bones".into());
    }
    let nodes: Vec<gltf::Node> = r.doc.nodes().collect();
    // Parents first.
    let mut order = Vec::new();
    let mut todo: Vec<usize> =
        all.iter().copied().filter(|&n| r.parent[n].is_none_or(|p| !all.contains(&p))).collect();
    todo.reverse();
    while let Some(n) = todo.pop() {
        order.push(n);
        let mut children: Vec<usize> =
            nodes[n].children().map(|c| c.index()).filter(|c| all.contains(c)).collect();
        children.reverse();
        todo.extend(children);
    }
    let mut rig = Rig {
        object: 0,
        bone: BTreeMap::new(),
        bones: Vec::new(),
        rest: Vec::new(),
        above: BTreeMap::new(),
    };
    for &n in &order {
        let node = &nodes[n];
        let parent = r.parent[n].and_then(|p| rig.bone.get(&p).copied());
        let xf = match (parent, r.parent[n]) {
            (None, Some(p)) => {
                rig.above.insert(n, r.world[p]);
                r.world[p].then_of(&local(node))
            }
            _ => local(node),
        };
        let mut o = Object::default();
        apply_local(&mut o, &xf);
        rig.bone.insert(n, rig.bones.len() as u32);
        rig.rest.push(match parent {
            Some(p) => rig.rest[p as usize].then_of(&xf),
            None => xf,
        });
        rig.bones.push(Bone {
            name: node.name().map_or_else(|| format!("bone {n}"), |s| s.replace('/', "-")),
            parent: parent.map_or(-1, |p| p as i32),
            pos: o.pos,
            rot: Quat::euler(o.rot),
            scl: o.scl,
            human: human.get(&n).cloned().unwrap_or_default(),
            tail: [0.0, 0.05, 0.0],
            ..Bone::default()
        });
    }
    // A bone ends where its first child begins.
    for i in (0..rig.bones.len()).rev() {
        if let Ok(p) = usize::try_from(rig.bones[i].parent) {
            rig.bones[p].tail = rig.bones[i].pos;
        }
    }
    im.report.bones = rig.bones.len();
    let skel = Skeleton { bones: rig.bones.clone(), expressions: BTreeMap::new() };
    let o = Object {
        name: "Skeleton".into(),
        parent: root,
        skel: Some(Arc::new(skel)),
        ..Object::default()
    };
    rig.object = im.object(o, None, &[])?;
    Ok(Some(rig))
}

fn materials(im: &mut Import, r: &Read, json: &Value, folder: &Path) -> Result<Vec<u32>, String> {
    let mut pictures: BTreeMap<(usize, u8), u32> = BTreeMap::new();
    let mut out = Vec::new();
    for (index, m) in r.doc.materials().enumerate() {
        let pbr = m.pbr_metallic_roughness();
        let f = pbr.base_color_factor().map(f64::from);
        let mut made = Material {
            name: m.name().unwrap_or("Material").to_string(),
            color: srgb_rgb([f[0], f[1], f[2]]),
            two_sided: m.double_sided(),
            ..Material::default()
        };
        // 0 opaque, 1 cut out, 2 see-through.
        let alpha = match m.alpha_mode() {
            gltf::material::AlphaMode::Opaque => 0,
            gltf::material::AlphaMode::Mask => 1,
            gltf::material::AlphaMode::Blend => 2,
        };
        if alpha == 2 {
            made.alpha = f[3];
        }
        let raw = &json["materials"][index];
        if !raw["extensions"]["KHR_materials_unlit"].is_null() {
            made.mode = ShadeMode::Flat;
        }
        // Toon colours: VRM 1.0, then VRM 0.x.
        let mtoon = &raw["extensions"]["VRMC_materials_mtoon"];
        let triple = |v: &Value| -> Option<[f64; 3]> {
            Some([v[0].as_f64()?, v[1].as_f64()?, v[2].as_f64()?])
        };
        if let Some(c) = triple(&mtoon["shadeColorFactor"]) {
            made.shade = Some(srgb_rgb(c));
        }
        if let Some(c) = triple(
            &json["extensions"]["VRM"]["materialProperties"][index]["vectorProperties"]["_ShadeColor"],
        ) {
            // These are already colours as seen.
            let v = c.map(|v| (v.clamp(0.0, 1.0) * 255.0) as u32);
            made.shade = Some((v[0] << 16) | (v[1] << 8) | v[2]);
        }
        if let Some(info) = pbr.base_color_texture() {
            let image = info.texture().source();
            let key = (image.index(), alpha);
            let id = match pictures.get(&key) {
                Some(&id) => Some(id),
                None => {
                    let bytes = match image.source() {
                        gltf::image::Source::View { view, .. } => r
                            .buffers
                            .get(view.buffer().index())
                            .and_then(|b| b.get(view.offset()..view.offset() + view.length()))
                            .map(<[u8]>::to_vec),
                        gltf::image::Source::Uri { uri, .. } => resource(folder, uri),
                    };
                    let picture = bytes.and_then(|b| im.picture(&b)).map(|mut p| {
                        if alpha != 2 {
                            for px in &mut p.px {
                                let a = *px >> 24;
                                if alpha == 1 && a < 128 {
                                    *px = 0;
                                } else if a > 0 && a < 255 {
                                    // Back from multiplied colours.
                                    let c = |s: u32| (((*px >> s) & 255) * 255 / a).min(255);
                                    *px = 0xff00_0000 | (c(16) << 16) | (c(8) << 8) | c(0);
                                } else if alpha == 0 {
                                    *px |= 0xff00_0000;
                                }
                            }
                        }
                        p
                    });
                    picture.map(|p| {
                        let id = im.add_picture(p);
                        pictures.insert(key, id);
                        id
                    })
                }
            };
            if let Some(id) = id {
                made.picture = id;
                // A shade colour given for the whole goes with the texture.
                if made.shade.is_some() && made.color == 0xffffff {
                    let c = made.shade.unwrap_or(0);
                    made.shade = (c != 0xffffff).then_some(c);
                }
            }
        }
        if m.normal_texture().is_some() || pbr.metallic_roughness_texture().is_some() {
            im.note("bump and metal textures are left out: the look is drawn, not glossy");
        }
        out.push(im.material(made));
        im.step(0.1 + 0.2 * index as f64 / r.doc.materials().len() as f64)?;
    }
    Ok(out)
}

/// Shape names of a mesh.
fn target_names(mesh: &gltf::Mesh, json: &Value, count: usize) -> Vec<String> {
    let listed = &json["meshes"][mesh.index()];
    let names = |v: &Value| v.as_array().cloned().unwrap_or_default();
    let mut from = names(&listed["extras"]["targetNames"]);
    if from.is_empty() {
        from = names(&listed["primitives"][0]["extras"]["targetNames"]);
    }
    (0..count)
        .map(|i| {
            from.get(i).and_then(Value::as_str).map_or_else(
                || format!("{} shape {}", mesh.name().unwrap_or("mesh"), i + 1),
                Into::into,
            )
        })
        .collect()
}

#[allow(clippy::too_many_arguments)]
fn mesh_of(
    im: &mut Import,
    r: &Read,
    json: &Value,
    mesh: &gltf::Mesh,
    node: &gltf::Node,
    materials: &[u32],
    rig: Option<&Rig>,
) -> Result<(Mesh, Vec<u32>, Vec<String>), String> {
    let mut out = Mesh { starts: vec![0], ..Mesh::default() };
    let mut slots: Vec<u32> = Vec::new();
    let mut normals: Vec<V3> = Vec::new();
    let mut names = Vec::new();
    // Where the joints put the points in the file's own rest state.
    let skin = node.skin().and_then(|s| {
        let rig = rig?;
        let reader = s.reader(|b| r.buffers.get(b.index()).map(Vec::as_slice));
        let inverse: Vec<Xf> = reader
            .read_inverse_bind_matrices()
            .map(|it| {
                it.map(|m| {
                    let v = |c: usize, row: usize| f64::from(m[c][row]);
                    Xf {
                        m: [0, 1, 2].map(|row| [v(0, row), v(1, row), v(2, row)]),
                        t: [v(3, 0), v(3, 1), v(3, 2)],
                    }
                })
                .collect()
            })
            .unwrap_or_default();
        Some(
            s.joints()
                .enumerate()
                .map(|(i, j)| {
                    let bone = rig.bone.get(&j.index()).copied().unwrap_or(0);
                    let bind =
                        rig.rest[bone as usize].then_of(&inverse.get(i).copied().unwrap_or(Xf::ID));
                    (bone, bind)
                })
                .collect::<Vec<_>>(),
        )
    });
    for prim in mesh.primitives() {
        use gltf::mesh::Mode;
        if !matches!(prim.mode(), Mode::Triangles | Mode::TriangleStrip | Mode::TriangleFan) {
            im.note("loose points and lines are left out");
            continue;
        }
        let reader = prim.reader(|b| r.buffers.get(b.index()).map(Vec::as_slice));
        let Some(positions) = reader.read_positions() else { continue };
        let positions: Vec<[f32; 3]> = positions.collect();
        let count = positions.len();
        if out.pos.len() + count > MAX_VERTS {
            return Err("too many points".into());
        }
        let normal: Vec<V3> =
            reader.read_normals().map(|n| n.map(f64s).collect()).unwrap_or_default();
        let uv: Vec<[f32; 2]> = reader
            .read_tex_coords(0)
            .map(|t| t.into_f32().map(|[u, v]| [u, 1.0 - v]).collect())
            .unwrap_or_default();
        let indices: Vec<u32> = reader
            .read_indices()
            .map_or_else(|| (0..count as u32).collect(), |i| i.into_u32().collect());
        if indices.iter().any(|&i| i as usize >= count) {
            return Err("the file points past its own points".into());
        }
        let tris: Vec<[u32; 3]> = match prim.mode() {
            Mode::TriangleStrip => (0..indices.len().saturating_sub(2))
                .map(|i| [indices[i], indices[i + 1 + i % 2], indices[i + 2 - i % 2]])
                .collect(),
            Mode::TriangleFan => (1..indices.len().saturating_sub(1))
                .map(|i| [indices[0], indices[i], indices[i + 1]])
                .collect(),
            _ => indices.chunks_exact(3).map(|t| [t[0], t[1], t[2]]).collect(),
        };
        if out.corner.len() + tris.len() * 3 > MAX_CORNERS {
            return Err("too many triangles".into());
        }
        let base = out.pos.len() as u32;
        // Skinned points are placed in the skeleton's rest state.
        let mut place: Vec<Xf> = Vec::new();
        if let Some(joints) = &skin {
            let j: Vec<[u16; 4]> =
                reader.read_joints(0).map(|j| j.into_u16().collect()).unwrap_or_default();
            let w: Vec<[f32; 4]> =
                reader.read_weights(0).map(|w| w.into_f32().collect()).unwrap_or_default();
            if reader.read_joints(1).is_some() {
                im.note("only four bones for each point are kept");
            }
            for i in 0..count {
                let mut list: Vec<(u16, f32)> = Vec::new();
                let mut bind = Xf { m: [[0.0; 3]; 3], t: [0.0; 3] };
                let mut total = 0.0;
                for k in 0..4 {
                    let (joint, weight) =
                        (j.get(i).map_or(0, |v| v[k]), w.get(i).map_or(0.0, |v| v[k]));
                    if weight > 0.0
                        && let Some(&(bone, m)) = joints.get(joint as usize)
                    {
                        list.push((bone as u16, weight));
                        let weight = f64::from(weight);
                        for row in 0..3 {
                            bind.m[row] = add(bind.m[row], mul(m.m[row], weight));
                        }
                        bind.t = add(bind.t, mul(m.t, weight));
                        total += weight;
                    }
                }
                if total > 0.0 {
                    for row in 0..3 {
                        bind.m[row] = mul(bind.m[row], 1.0 / total);
                    }
                    bind.t = mul(bind.t, 1.0 / total);
                } else {
                    bind = Xf::ID;
                }
                out.skin.resize(base as usize + i, Default::default());
                out.skin.push(strongest(list));
                place.push(bind);
            }
        }
        for (i, &p) in positions.iter().enumerate() {
            let p = place.get(i).map_or_else(|| f64s(p), |x| x.point(f64s(p)));
            out.pos.push(f32s(p));
        }
        if !out.skin.is_empty() {
            out.skin.resize(out.pos.len(), Default::default());
        }
        for (k, target) in reader.read_morph_targets().enumerate() {
            let Some(deltas) = target.0 else { continue };
            if out.morphs.len() <= k {
                out.morphs.resize_with(k + 1, Morph::default);
            }
            for (i, d) in deltas.enumerate().take(count) {
                if d != [0.0; 3] {
                    let d = place.get(i).map_or_else(|| f64s(d), |x| x.dir(f64s(d)));
                    out.morphs[k].deltas.push((base + i as u32, f32s(d)));
                }
            }
        }
        let material = prim.material().index().and_then(|i| materials.get(i)).copied();
        let material = material
            .unwrap_or_else(|| im.space.state.materials.keys().next().copied().unwrap_or(0));
        let slot = slots.iter().position(|&s| s == material).unwrap_or_else(|| {
            slots.push(material);
            slots.len() - 1
        });
        for t in tris {
            if t[0] == t[1] || t[1] == t[2] || t[0] == t[2] {
                continue;
            }
            out.push(&Face {
                v: t.map(|i| base + i).to_vec(),
                uv: if uv.is_empty() {
                    Vec::new()
                } else {
                    vec![t.map(|i| uv.get(i as usize).copied().unwrap_or_default()).to_vec()]
                },
                mat: slot as u16,
                smooth: true,
            });
            if !normal.is_empty() {
                normals.resize(out.corner.len() - 3, [0.0; 3]);
                for i in t {
                    let n = normal.get(i as usize).copied().unwrap_or_default();
                    normals.push(place.get(i as usize).map_or(n, |x| norm(x.dir(n))));
                }
            }
        }
    }
    if !normals.is_empty() {
        normals.resize(out.corner.len(), [0.0; 3]);
    }
    if !out.morphs.is_empty() {
        names = target_names(mesh, json, out.morphs.len());
        for (m, n) in out.morphs.iter_mut().zip(&names) {
            m.name.clone_from(n);
        }
        im.report.shapes += names.len();
    }
    tidy(&mut out, &normals);
    Ok((out, slots, names))
}

/// Node number to the name of the part of a person it is.
fn humanoid(json: &Value) -> BTreeMap<usize, String> {
    let mut out = BTreeMap::new();
    let number = |v: &Value| v.as_u64().map(|n| n as usize);
    if let Some(list) = json["extensions"]["VRM"]["humanoid"]["humanBones"].as_array() {
        for b in list {
            if let (Some(name), Some(node)) = (b["bone"].as_str(), number(&b["node"])) {
                out.insert(node, name.to_string());
            }
        }
    }
    if let Some(map) = json["extensions"]["VRMC_vrm"]["humanoid"]["humanBones"].as_object() {
        for (name, b) in map {
            // The newer names of the thumb joints, as the older ones.
            let name = if name.ends_with("ThumbProximal") {
                name.replace("Proximal", "Intermediate")
            } else {
                name.replace("ThumbMetacarpal", "ThumbProximal")
            };
            if let Some(node) = number(&b["node"]) {
                out.insert(node, name);
            }
        }
    }
    out
}

/// Expression names with their shapes and weights.
fn expressions(
    json: &Value,
    node_mesh: &[Option<usize>],
    shapes: &BTreeMap<usize, Vec<String>>,
) -> BTreeMap<String, Vec<(String, f64)>> {
    let mut out = BTreeMap::new();
    let mut add = |name: &str, mesh: Option<u64>, index: &Value, weight: f64| {
        let shape = mesh
            .and_then(|m| shapes.get(&(m as usize)))
            .and_then(|l| l.get(index.as_u64().unwrap_or(u64::MAX) as usize));
        if let Some(shape) = shape {
            out.entry(name.to_string()).or_insert_with(Vec::new).push((shape.clone(), weight));
        }
    };
    let groups = &json["extensions"]["VRM"]["blendShapeMaster"]["blendShapeGroups"];
    for g in groups.as_array().into_iter().flatten() {
        let name = g["presetName"]
            .as_str()
            .filter(|n| *n != "unknown")
            .or(g["name"].as_str())
            .unwrap_or("expression");
        for b in g["binds"].as_array().into_iter().flatten() {
            let w = b["weight"].as_f64().unwrap_or(100.0) / 100.0;
            add(name, b["mesh"].as_u64(), &b["index"], w);
        }
    }
    for kind in ["preset", "custom"] {
        let map = &json["extensions"]["VRMC_vrm"]["expressions"][kind];
        for (name, e) in map.as_object().into_iter().flatten() {
            for b in e["morphTargetBinds"].as_array().into_iter().flatten() {
                let mesh = b["node"]
                    .as_u64()
                    .and_then(|n| node_mesh.get(n as usize).copied().flatten())
                    .map(|m| m as u64);
                add(name, mesh, &b["index"], b["weight"].as_f64().unwrap_or(1.0));
            }
        }
    }
    out
}

const MAX_KEYS: usize = 2_000_000;

/// The animations: tracks of bones on the skeleton, tracks of objects on them.
fn clips(
    im: &mut Import,
    r: &Read,
    rig: Option<&Rig>,
    objects: &BTreeMap<usize, u32>,
    names: &BTreeMap<u32, Vec<String>>,
) -> Result<(), String> {
    let mut made: BTreeMap<u32, Vec<Clip>> = BTreeMap::new();
    let mut total = 0;
    for (number, animation) in r.doc.animations().enumerate() {
        let name = animation.name().map_or_else(|| format!("clip {}", number + 1), Into::into);
        let mut tracks: BTreeMap<u32, Vec<Track>> = BTreeMap::new();
        let mut length = 0.0f64;
        for channel in animation.channels() {
            use gltf::animation::{Interpolation, util::ReadOutputs};
            let node = channel.target().node().index();
            let reader = channel.reader(|b| r.buffers.get(b.index()).map(Vec::as_slice));
            let (Some(times), Some(outputs)) = (reader.read_inputs(), reader.read_outputs()) else {
                continue;
            };
            let times: Vec<f32> = times.collect();
            total += times.len();
            if total > MAX_KEYS {
                im.note("the animations are very long: some are left out");
                return Ok(());
            }
            let bone = rig.and_then(|g| g.bone.get(&node).copied());
            let above = rig.and_then(|g| g.above.get(&node)).copied().unwrap_or(Xf::ID);
            let target = match (bone, rig) {
                (Some(_), Some(g)) => g.object,
                _ => match objects.get(&node) {
                    Some(&o) => o,
                    None => continue,
                },
            };
            let (kind, mut values, width): (Channel, Vec<f32>, usize) = match outputs {
                ReadOutputs::Translations(t) => {
                    let v = t.flat_map(|p| f32s(above.point(f64s(p)))).collect();
                    (Channel::Move, v, 3)
                }
                ReadOutputs::Rotations(q) => {
                    let turn = above.rotation();
                    let v = q
                        .into_f32()
                        .flat_map(|q| turn.after(quat(q)).0.map(|v| v as f32))
                        .collect();
                    (Channel::Turn, v, 4)
                }
                ReadOutputs::Scales(s) => {
                    let col = |j: usize| len([above.m[0][j], above.m[1][j], above.m[2][j]]);
                    let k = [col(0), col(1), col(2)];
                    (Channel::Size, s.flat_map(|p| f32s(had(k, f64s(p)))).collect(), 3)
                }
                ReadOutputs::MorphTargetWeights(w) => {
                    let list = names.get(&target).cloned().unwrap_or_default();
                    let n = list.len();
                    (Channel::Shape(list), w.into_f32().collect(), n)
                }
            };
            if width == 0 {
                continue;
            }
            // Curves keep their middle values; steps hold until the next key.
            if channel.sampler().interpolation() == Interpolation::CubicSpline {
                values = values.chunks(width).skip(1).step_by(3).flatten().copied().collect();
            }
            let mut times = times;
            if channel.sampler().interpolation() == Interpolation::Step {
                let mut t = Vec::new();
                let mut v = Vec::new();
                for (i, row) in values.chunks(width).enumerate().take(times.len()) {
                    if i > 0 {
                        t.push(times[i] - 1e-4);
                        v.extend_from_slice(&values[(i - 1) * width..i * width]);
                    }
                    t.push(times[i]);
                    v.extend_from_slice(row);
                }
                times = t;
                values = v;
            }
            if values.len() < times.len() * width {
                continue;
            }
            length = length.max(times.last().copied().map_or(0.0, f64::from));
            tracks.entry(target).or_default().push(Track { bone, channel: kind, times, values });
        }
        for (target, tracks) in tracks {
            made.entry(target).or_default().push(Clip { name: name.clone(), length, tracks });
        }
        im.step(0.9)?;
    }
    for (target, list) in made {
        im.report.clips += list.len();
        im.space.object_mut(target)?.clips = Arc::new(list);
    }
    Ok(())
}

pub fn read(im: &mut Import, path: &Path, root: u32) -> Result<(), String> {
    let data = std::fs::read(path).map_err(|e| e.to_string())?;
    let folder = path.parent().unwrap_or(Path::new("."));
    let json = json_of(&data);
    let parsed = gltf::Gltf::from_slice(&data).map_err(|e| format!("not a glTF file: {e}"))?;
    let gltf::Gltf { document: doc, mut blob } = parsed;
    let mut buffers = Vec::new();
    for b in doc.buffers() {
        let bytes = match b.source() {
            gltf::buffer::Source::Bin => blob.take().ok_or("the file lacks its data")?,
            gltf::buffer::Source::Uri(uri) => {
                resource(folder, uri).ok_or("a data file of the model cannot be read")?
            }
        };
        if bytes.len() < b.length() {
            return Err("the file is cut short".into());
        }
        buffers.push(bytes);
    }
    // Nothing may reach past the end of its data.
    for v in doc.views() {
        let end = v.offset().checked_add(v.length());
        if end.is_none_or(|e| buffers.get(v.buffer().index()).is_none_or(|b| e > b.len())) {
            return Err("the file is damaged".into());
        }
    }
    for a in doc.accessors() {
        if a.count() > MAX_CORNERS {
            return Err("the file is too large".into());
        }
        if let Some(v) = a.view() {
            let stride = v.stride().unwrap_or(a.size());
            let need = a.count().saturating_sub(1).checked_mul(stride).map(|n| n + a.size());
            if need.and_then(|n| n.checked_add(a.offset())).is_none_or(|n| n > v.length()) {
                return Err("the file is damaged".into());
            }
        }
    }
    im.step(0.1)?;
    let count = doc.nodes().len();
    if count > MAX_OBJECTS {
        return Err("too many objects".into());
    }
    let mut parent = vec![None; count];
    for n in doc.nodes() {
        for c in n.children() {
            parent[c.index()] = Some(n.index());
        }
    }
    let nodes: Vec<gltf::Node> = doc.nodes().collect();
    let mut world = vec![Xf::ID; count];
    for i in 0..count {
        let mut xf = local(&nodes[i]);
        let mut at = parent[i];
        for _ in 0..count {
            let Some(p) = at else { break };
            xf = local(&nodes[p]).then_of(&xf);
            at = parent[p];
        }
        if at.is_some() {
            return Err("the nodes of the file run in a circle".into());
        }
        world[i] = xf;
    }
    let r = Read { doc: &doc, buffers: &buffers, parent, world };
    let human = humanoid(&json);
    // VRM 0.x characters look the other way.
    if !json["extensions"]["VRM"].is_null() {
        im.space.object_mut(root)?.rot = [0.0, 180.0, 0.0];
    }
    let materials = materials(im, &r, &json, folder)?;
    let rig = build_rig(im, &r, root, &human)?;

    // Which nodes become objects: those with a mesh, and what is above them.
    let mut wanted = vec![false; count];
    for n in doc.nodes() {
        if n.mesh().is_some() {
            let mut at = Some(n.index());
            while let Some(i) = at {
                wanted[i] = true;
                at = r.parent[i];
            }
        }
    }
    let bone_of = |n: usize| rig.as_ref().and_then(|g| g.bone.get(&n).copied());
    let mut objects: BTreeMap<usize, u32> = BTreeMap::new();
    let mut shape_names: BTreeMap<u32, Vec<String>> = BTreeMap::new();
    let mut mesh_names: BTreeMap<usize, Vec<String>> = BTreeMap::new();
    let mut todo: Vec<usize> = (0..count).filter(|&i| r.parent[i].is_none()).collect();
    todo.reverse();
    let mut done = 0;
    while let Some(i) = todo.pop() {
        let node = &nodes[i];
        let mut children: Vec<usize> = node.children().map(|c| c.index()).collect();
        children.reverse();
        todo.extend(children);
        if !wanted[i] || (bone_of(i).is_some() && node.mesh().is_none()) {
            continue;
        }
        let mut o = Object {
            name: node.name().or(node.mesh().and_then(|m| m.name())).unwrap_or("Object").into(),
            parent: r.parent[i].and_then(|p| objects.get(&p).copied()).unwrap_or(root),
            ..Object::default()
        };
        // Relative to the nearest ancestor that is an object.
        let mut above = r.parent[i];
        while above.is_some_and(|p| !objects.contains_key(&p)) {
            above = above.and_then(|p| r.parent[p]);
        }
        o.parent = above.and_then(|p| objects.get(&p).copied()).unwrap_or(root);
        let under = above.map_or(Xf::ID, |p| r.world[p]);
        apply_local(&mut o, &under.inverse().then_of(&r.world[i]));
        let mut slots = Vec::new();
        let mut mesh = None;
        let mut names = Vec::new();
        if let Some(m) = node.mesh() {
            let (mut built, s, n) = mesh_of(im, &r, &json, &m, node, &materials, rig.as_ref())?;
            slots = s;
            names = n;
            mesh_names.insert(m.index(), names.clone());
            for (name, &w) in names.iter().zip(m.weights().unwrap_or_default()) {
                if w != 0.0 {
                    o.shapes.insert(name.clone(), f64::from(w));
                }
            }
            if node.skin().is_some() && rig.is_some() {
                // The joints say where the points are, not the node.
                o.parent = rig.as_ref().map_or(root, |g| g.object);
                o.pos = [0.0; 3];
                o.rot = [0.0; 3];
                o.scl = [1.0; 3];
                o.skin_to = o.parent;
            } else if let (Some(bone), Some(g)) = (
                bone_of(i).or(
                    // A thing carried by a bone moves with it.
                    r.parent[i].and_then(bone_of),
                ),
                rig.as_ref(),
            ) {
                built.transform(&r.world[i]);
                built.skin = vec![strongest(vec![(bone as u16, 1.0)]); built.pos.len()];
                o.parent = g.object;
                o.skin_to = g.object;
                o.pos = [0.0; 3];
                o.rot = [0.0; 3];
                o.scl = [1.0; 3];
            }
            mesh = Some(built);
        }
        let id = im.object(o, mesh, &slots)?;
        objects.insert(i, id);
        if !names.is_empty() {
            shape_names.insert(id, names);
        }
        done += 1;
        im.step(0.3 + 0.5 * f64::from(done) / count as f64)?;
    }
    if let Some(g) = &rig {
        let node_mesh: Vec<Option<usize>> =
            doc.nodes().map(|n| n.mesh().map(|m| m.index())).collect();
        let list = expressions(&json, &node_mesh, &mesh_names);
        if !list.is_empty() {
            let mut skel = (*im.space.object(g.object)?.skel.clone().unwrap_or_default()).clone();
            skel.expressions = list;
            im.space.object_mut(g.object)?.skel = Some(Arc::new(skel));
        }
    }
    clips(im, &r, rig.as_ref(), &objects, &shape_names)?;
    if doc.cameras().next().is_some() {
        im.note("cameras in the file are left out");
    }
    if json["extensions"]["VRM"]["secondaryAnimation"].is_object()
        || !json["extensions"]["VRMC_springBone"].is_null()
    {
        im.note("springy hair and clothes stay still");
    }
    Ok(())
}
