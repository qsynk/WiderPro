//! FBX and OBJ (with its MTL), read by ufbx.

use super::{Import, side_file, tidy};
use crate::math::*;
use crate::mesh::{Face, MAX_CORNERS, MAX_VERTS, Mesh, Morph, strongest};
use crate::model::*;
use std::collections::{BTreeMap, BTreeSet};
use std::path::Path;
use std::sync::Arc;

fn v3(v: ufbx::Vec3) -> V3 {
    [v.x, v.y, v.z]
}

fn xf(m: &ufbx::Matrix) -> Xf {
    Xf {
        m: [[m.m00, m.m01, m.m02], [m.m10, m.m11, m.m12], [m.m20, m.m21, m.m22]],
        t: [m.m03, m.m13, m.m23],
    }
}

fn trs(t: &ufbx::Transform) -> Xf {
    let q = Quat([t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w]).normalised();
    Xf::trs(v3(t.translation), q, v3(t.scale))
}

struct Rig {
    object: u32,
    bone: BTreeMap<u32, u32>,
    rest: Vec<Bone>,
    above: BTreeMap<u32, Xf>,
}

fn build_rig(im: &mut Import, scene: &ufbx::Scene, root: u32) -> Result<Option<Rig>, String> {
    let mut wanted = BTreeSet::new();
    for cluster in &scene.skin_clusters {
        let mut at = cluster.bone_node.as_deref();
        while let Some(n) = at {
            if n.is_root || !wanted.insert(n.element.typed_id) {
                break;
            }
            // Up to the first node that is not itself a bone.
            if n.parent.as_deref().is_none_or(|p| p.bone.is_none()) {
                break;
            }
            at = n.parent.as_deref();
        }
    }
    if wanted.is_empty() {
        return Ok(None);
    }
    if wanted.len() > 2000 {
        return Err("too many bones".into());
    }
    let mut nodes: Vec<&ufbx::Node> =
        scene.nodes.iter().map(|n| &**n).filter(|n| wanted.contains(&n.element.typed_id)).collect();
    nodes.sort_by_key(|n| (n.node_depth, n.element.typed_id));
    let mut rig =
        Rig { object: 0, bone: BTreeMap::new(), rest: Vec::new(), above: BTreeMap::new() };
    for n in nodes {
        let parent = n.parent.as_deref().and_then(|p| rig.bone.get(&p.element.typed_id).copied());
        let local = match (parent, n.parent.as_deref()) {
            (Some(_), Some(p)) => xf(&p.node_to_world).inverse().then_of(&xf(&n.node_to_world)),
            (None, Some(p)) => {
                rig.above.insert(n.element.typed_id, xf(&p.node_to_world));
                xf(&n.node_to_world)
            }
            _ => xf(&n.node_to_world),
        };
        let mut o = Object::default();
        crate::ops::objects::set_local(&mut o, &local);
        rig.bone.insert(n.element.typed_id, rig.rest.len() as u32);
        let name: &str = &n.element.name;
        rig.rest.push(Bone {
            name: name.replace('/', "-"),
            human: human_name(name),
            parent: parent.map_or(-1, |p| p as i32),
            pos: o.pos,
            rot: Quat::euler(o.rot),
            scl: o.scl,
            tail: [0.0, 0.05, 0.0],
            ..Bone::default()
        });
    }
    for i in (0..rig.rest.len()).rev() {
        if let Ok(p) = usize::try_from(rig.rest[i].parent) {
            rig.rest[p].tail = rig.rest[i].pos;
        }
    }
    im.report.bones = rig.rest.len();
    let skel = Skeleton { bones: rig.rest.clone(), expressions: BTreeMap::new() };
    let o = Object {
        name: "Skeleton".into(),
        parent: root,
        skel: Some(Arc::new(skel)),
        ..Object::default()
    };
    rig.object = im.object(o, None, &[])?;
    Ok(Some(rig))
}

/// A guess at the part of a person from common bone names.
fn human_name(name: &str) -> String {
    let short = name.rsplit([':', '|']).next().unwrap_or(name);
    let lower = short.to_ascii_lowercase().replace(['_', ' ', '.', '-'], "");
    let table = [
        ("hips", "hips"),
        ("pelvis", "hips"),
        ("spine", "spine"),
        ("spine1", "chest"),
        ("spine2", "upperChest"),
        ("chest", "chest"),
        ("neck", "neck"),
        ("head", "head"),
        ("leftshoulder", "leftShoulder"),
        ("leftarm", "leftUpperArm"),
        ("leftforearm", "leftLowerArm"),
        ("lefthand", "leftHand"),
        ("rightshoulder", "rightShoulder"),
        ("rightarm", "rightUpperArm"),
        ("rightforearm", "rightLowerArm"),
        ("righthand", "rightHand"),
        ("leftupleg", "leftUpperLeg"),
        ("leftleg", "leftLowerLeg"),
        ("leftfoot", "leftFoot"),
        ("lefttoebase", "leftToes"),
        ("rightupleg", "rightUpperLeg"),
        ("rightleg", "rightLowerLeg"),
        ("rightfoot", "rightFoot"),
        ("righttoebase", "rightToes"),
    ];
    table.iter().find(|t| t.0 == lower).map_or_else(String::new, |t| t.1.to_string())
}

fn materials(im: &mut Import, scene: &ufbx::Scene, folder: &Path) -> BTreeMap<u32, u32> {
    let mut pictures: BTreeMap<u32, u32> = BTreeMap::new();
    let mut out = BTreeMap::new();
    for m in &scene.materials {
        let map = if m.pbr.base_color.has_value || m.pbr.base_color.texture.is_some() {
            &m.pbr.base_color
        } else {
            &m.fbx.diffuse_color
        };
        let name: &str = &m.element.name;
        let mut made = Material { name: name.to_string(), ..Material::default() };
        if map.has_value {
            let c = map.value_vec4;
            // These files mean colours as seen.
            let byte = |v: f64| (v.clamp(0.0, 1.0) * 255.0 + 0.5) as u32;
            made.color = (byte(c.x) << 16) | (byte(c.y) << 8) | byte(c.z);
        }
        if let Some(t) = map.texture.as_deref() {
            let key = t.element.typed_id;
            let id = pictures.get(&key).copied().or_else(|| {
                let bytes = if t.content.is_empty() {
                    side_file(folder, &t.relative_filename)
                        .or_else(|| side_file(folder, &t.filename))
                } else {
                    Some(t.content.to_vec())
                };
                let Some(bytes) = bytes else {
                    im.note(format!("the texture of {name} was not found"));
                    return None;
                };
                let picture = im.picture(&bytes)?;
                let id = im.add_picture(picture);
                pictures.insert(key, id);
                Some(id)
            });
            if let Some(id) = id {
                made.picture = id;
                made.color = 0xffffff;
            }
        }
        out.insert(m.element.typed_id, im.material(made));
    }
    out
}

fn mesh_of(
    im: &mut Import,
    node: &ufbx::Node,
    mesh: &ufbx::Mesh,
    materials: &BTreeMap<u32, u32>,
    rig: Option<&Rig>,
) -> Result<(Mesh, Vec<u32>, bool), String> {
    if mesh.num_vertices > MAX_VERTS || mesh.num_indices > MAX_CORNERS {
        return Err("the mesh is too large".into());
    }
    let mut out = Mesh { starts: vec![0], ..Mesh::default() };
    let skin = mesh.skin_deformers.iter().next();
    let skinned = skin.is_some() && rig.is_some();
    // Skinned points go into the skeleton's space, others stay with the node.
    let place = xf(&node.geometry_to_node);
    let mut matrices = Vec::with_capacity(mesh.num_vertices);
    for i in 0..mesh.num_vertices {
        let p = v3(mesh.vertex_position.values[i]);
        let mut m = place;
        if let (true, Some(skin), Some(rig)) = (skinned, skin, rig) {
            let mut list: Vec<(u16, f32)> = Vec::new();
            let mut sum = Xf { m: [[0.0; 3]; 3], t: [0.0; 3] };
            let mut total = 0.0;
            if let Some(sv) = skin.vertices.get(i) {
                for k in 0..sv.num_weights {
                    let w = &skin.weights[(sv.weight_begin + k) as usize];
                    let cluster = &skin.clusters[w.cluster_index as usize];
                    let Some(bone_node) = cluster.bone_node.as_deref() else { continue };
                    let Some(&bone) = rig.bone.get(&bone_node.element.typed_id) else { continue };
                    let bind = xf(&bone_node.node_to_world).then_of(&xf(&cluster.geometry_to_bone));
                    for row in 0..3 {
                        sum.m[row] = add(sum.m[row], mul(bind.m[row], w.weight));
                    }
                    sum.t = add(sum.t, mul(bind.t, w.weight));
                    total += w.weight;
                    list.push((bone as u16, w.weight as f32));
                }
            }
            if total > 0.0 {
                for row in 0..3 {
                    sum.m[row] = mul(sum.m[row], 1.0 / total);
                }
                sum.t = mul(sum.t, 1.0 / total);
                m = sum;
            } else {
                m = xf(&node.geometry_to_world);
            }
            out.skin.push(strongest(list));
        }
        out.pos.push(f32s(m.point(p)));
        matrices.push(m);
    }
    for deformer in &mesh.blend_deformers {
        for channel in &deformer.channels {
            let Some(shape) = channel.target_shape.as_deref() else { continue };
            let deltas = shape
                .offset_vertices
                .iter()
                .zip(shape.position_offsets.iter())
                .filter(|(v, _)| (**v as usize) < mesh.num_vertices)
                .map(|(&v, &d)| (v, f32s(matrices[v as usize].dir(v3(d)))))
                .collect();
            let name: &str = &channel.element.name;
            out.morphs.push(Morph { name: name.to_string(), deltas });
            im.report.shapes += 1;
        }
    }
    let mut slots: Vec<u32> = Vec::new();
    let mut normals = Vec::new();
    let has_uv = mesh.vertex_uv.exists;
    for (f, face) in mesh.faces.iter().enumerate() {
        if face.num_indices < 3 || face.num_indices > 20_000 {
            continue;
        }
        let range = face.index_begin as usize..(face.index_begin + face.num_indices) as usize;
        let list = if node.materials.is_empty() { &mesh.materials } else { &node.materials };
        let material = mesh
            .face_material
            .get(f)
            .and_then(|&i| list.get(i as usize))
            .and_then(|m| materials.get(&m.element.typed_id))
            .copied()
            .unwrap_or_else(|| im.space.state.materials.keys().next().copied().unwrap_or(0));
        let slot = slots.iter().position(|&s| s == material).unwrap_or_else(|| {
            slots.push(material);
            slots.len() - 1
        });
        let v: Vec<u32> = range.clone().map(|i| mesh.vertex_indices[i]).collect();
        let uv = if has_uv {
            vec![
                range
                    .clone()
                    .map(|i| {
                        let t = mesh.vertex_uv[i];
                        [t.x as f32, t.y as f32]
                    })
                    .collect(),
            ]
        } else {
            Vec::new()
        };
        if mesh.vertex_normal.exists {
            for i in range.clone() {
                let m = matrices[mesh.vertex_indices[i] as usize].normal_matrix();
                normals.push(norm(m.dir(v3(mesh.vertex_normal[i]))));
            }
        }
        let face = Face { v, uv, mat: slot as u16, smooth: true };
        // A size below nothing turns faces inside out.
        let mirrored = matrices.first().is_some_and(|m| m.det() < 0.0);
        if mirrored && mesh.vertex_normal.exists {
            let n = face.v.len();
            let at = normals.len() - n;
            normals[at..].reverse();
        }
        out.push(&if mirrored { face.flipped() } else { face });
    }
    tidy(&mut out, &normals);
    Ok((out, slots, skinned))
}

const STEPS: f64 = 30.0;
const MAX_KEYS: usize = 2_000_000;

fn clips(im: &mut Import, scene: &ufbx::Scene, rig: &Rig) -> Result<(), String> {
    let mut list = Vec::new();
    let mut total = 0;
    for stack in &scene.anim_stacks {
        let length = (stack.time_end - stack.time_begin).clamp(0.0, 600.0);
        if length <= 0.0 {
            continue;
        }
        let keys = (length * STEPS).ceil() as usize + 1;
        total += keys * rig.bone.len();
        if total > MAX_KEYS {
            im.note("the animations are very long: some are left out");
            break;
        }
        let mut tracks = Vec::new();
        for node in &scene.nodes {
            let Some(&bone) = rig.bone.get(&node.element.typed_id) else { continue };
            let above = rig.above.get(&node.element.typed_id).copied();
            let mut times = Vec::with_capacity(keys);
            let (mut turn, mut shift) = (Vec::new(), Vec::new());
            for k in 0..keys {
                let t = (k as f64 / STEPS).min(length);
                let local = trs(&ufbx::evaluate_transform(&stack.anim, node, stack.time_begin + t));
                let local = above.map_or(local, |a| a.then_of(&local));
                times.push(t as f32);
                turn.extend(local.rotation().0.map(|v| v as f32));
                shift.extend(f32s(local.t));
            }
            tracks.push(Track {
                bone: Some(bone),
                channel: Channel::Turn,
                times: times.clone(),
                values: turn,
            });
            tracks.push(Track { bone: Some(bone), channel: Channel::Move, times, values: shift });
        }
        let name: &str = &stack.element.name;
        list.push(Clip { name: name.to_string(), length, tracks });
        im.step(0.9)?;
    }
    im.report.clips = list.len();
    im.space.object_mut(rig.object)?.clips = Arc::new(list);
    Ok(())
}

pub fn read(im: &mut Import, path: &Path, root: u32) -> Result<(), String> {
    let folder = path.parent().unwrap_or(Path::new("."));
    let text = path.to_str().ok_or("the file name is not readable")?;
    let mut cancelled = false;
    let scene = {
        let mut progress = |p: &ufbx::Progress| {
            if im.step(0.4 * p.bytes_read as f64 / p.bytes_total.max(1) as f64).is_ok() {
                ufbx::ProgressResult::Continue
            } else {
                cancelled = true;
                ufbx::ProgressResult::Cancel
            }
        };
        let options = ufbx::LoadOpts {
            target_axes: ufbx::CoordinateAxes::right_handed_y_up(),
            target_unit_meters: 1.0,
            load_external_files: true,
            ignore_missing_external_files: true,
            generate_missing_normals: false,
            node_depth_limit: 128,
            progress_cb: ufbx::ProgressCb::Mut(&mut progress),
            ..Default::default()
        };
        ufbx::load_file(text, options)
    };
    let scene = match scene {
        Ok(s) => s,
        Err(_) if cancelled => return Err("cancelled".into()),
        Err(e) => {
            let what: &str = &e.description;
            return Err(format!("the file cannot be read: {what}"));
        }
    };
    if scene.nodes.len() > MAX_OBJECTS {
        return Err("too many objects".into());
    }
    let materials = materials(im, &scene, folder);
    let rig = build_rig(im, &scene, root)?;
    let mut done = 0;
    for node in &scene.nodes {
        let Some(mesh) = node.mesh.as_deref() else { continue };
        let (built, slots, skinned) = mesh_of(im, node, mesh, &materials, rig.as_ref())?;
        let name: &str =
            if node.element.name.is_empty() { &mesh.element.name } else { &node.element.name };
        let mut o = Object {
            name: if name.is_empty() { "Mesh".into() } else { name.to_string() },
            parent: root,
            ..Object::default()
        };
        if let (true, Some(g)) = (skinned, rig.as_ref()) {
            o.parent = g.object;
            o.skin_to = g.object;
        } else {
            crate::ops::objects::set_local(&mut o, &xf(&node.node_to_world));
        }
        im.object(o, Some(built), &slots)?;
        done += 1;
        im.step(0.4 + 0.45 * f64::from(done) / scene.meshes.len().max(1) as f64)?;
    }
    if let Some(rig) = &rig {
        clips(im, &scene, rig)?;
    }
    Ok(())
}
