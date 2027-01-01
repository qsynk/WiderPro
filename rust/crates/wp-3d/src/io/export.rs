//! Writing GLB, OBJ (with MTL and textures) and STL.

use super::Report;
use crate::math::*;
use crate::mesh::Mesh;
use crate::model::*;
use serde_json::{Value, json};
use std::collections::{BTreeMap, BTreeSet};
use std::fmt::Write as _;
use std::path::Path;

fn png_of(p: &Picture) -> Result<Vec<u8>, String> {
    let rgba: Vec<u8> =
        p.px.iter()
            .flat_map(|&c| {
                let a = c >> 24;
                let un = |s: u32| {
                    (((c >> s) & 255) * 255 + a / 2).checked_div(a).map_or(0, |v| v.min(255) as u8)
                };
                [un(16), un(8), un(0), a as u8]
            })
            .collect();
    let mut out = Vec::new();
    let mut encoder = png::Encoder::new(&mut out, p.w, p.h);
    encoder.set_color(png::ColorType::Rgba);
    let fail = |e: png::EncodingError| e.to_string();
    let mut writer = encoder.write_header().map_err(fail)?;
    writer.write_image_data(&rgba).map_err(fail)?;
    writer.finish().map_err(fail)?;
    Ok(out)
}

fn linear(c: u32) -> [f64; 3] {
    let one = |v: u32| {
        let s = f64::from(v & 255) / 255.0;
        if s <= 0.04045 { s / 12.92 } else { libm::pow((s + 0.055) / 1.055, 2.4) }
    };
    [one(c >> 16), one(c >> 8), one(c)]
}

/// The objects to write: all, or the current one with what hangs on it.
fn chosen(space: &Space, only: bool) -> Vec<u32> {
    let current = space.state.sel.obj;
    let mut out: Vec<u32> = space
        .state
        .objects
        .keys()
        .copied()
        .filter(|&id| !only || space.is_below(id, current))
        .collect();
    // Bones that move a chosen mesh come with it.
    let rigs: BTreeSet<u32> =
        out.iter().filter_map(|&id| space.object(id).ok().map(|o| o.skin_to)).collect();
    out.extend(rigs.into_iter().filter(|r| *r != 0 && !out.contains(r)).collect::<Vec<_>>());
    out
}

struct Glb {
    data: Vec<u8>,
    views: Vec<Value>,
    accessors: Vec<Value>,
}

impl Glb {
    fn view(&mut self, bytes: &[u8]) -> usize {
        while self.data.len() % 4 > 0 {
            self.data.push(0);
        }
        let start = self.data.len();
        self.data.extend_from_slice(bytes);
        self.views.push(json!({ "buffer": 0, "byteOffset": start, "byteLength": bytes.len() }));
        self.views.len() - 1
    }
    fn accessor(&mut self, bytes: &[u8], count: usize, part: u32, kind: &str) -> usize {
        let view = self.view(bytes);
        self.accessors.push(
            json!({ "bufferView": view, "componentType": part, "count": count, "type": kind }),
        );
        self.accessors.len() - 1
    }
    fn floats<const N: usize>(&mut self, list: &[[f32; N]]) -> usize {
        let bytes: Vec<u8> = list.iter().flatten().flat_map(|v| v.to_le_bytes()).collect();
        let kind = ["SCALAR", "VEC2", "VEC3", "VEC4"][N - 1];
        let a = self.accessor(&bytes, list.len(), 5126, kind);
        // Positions and times need their bounds.
        let mut lo = [f32::MAX; N];
        let mut hi = [f32::MIN; N];
        for v in list {
            for i in 0..N {
                lo[i] = lo[i].min(v[i]);
                hi[i] = hi[i].max(v[i]);
            }
        }
        if !list.is_empty() {
            self.accessors[a]["min"] = json!(lo.to_vec());
            self.accessors[a]["max"] = json!(hi.to_vec());
        }
        a
    }
}

fn trs_json(node: &mut Value, xf: &Xf) {
    let mut o = Object::default();
    crate::ops::objects::set_local(&mut o, xf);
    let q = Quat::euler(o.rot);
    node["translation"] = json!(o.pos);
    node["rotation"] = json!(q.0);
    node["scale"] = json!(o.scl);
}

/// One mesh as glTF primitives, one per material slot.
fn primitives(glb: &mut Glb, m: &Mesh, materials: &[usize]) -> Vec<Value> {
    let normals = corner_normals(m);
    let mut out = Vec::new();
    let mut tris = Vec::new();
    for (slot, &material) in materials.iter().enumerate() {
        // Points of the file: one for each different (point, normal, uv).
        let mut seen: BTreeMap<[u32; 6], u32> = BTreeMap::new();
        let mut of: Vec<(usize, usize)> = Vec::new();
        let mut index: Vec<u32> = Vec::new();
        for f in 0..m.faces() {
            if m.fmat[f] as usize != slot && !(slot == 0 && m.fmat[f] as usize >= materials.len()) {
                continue;
            }
            tris.clear();
            m.triangulate(f, &mut tris);
            let start = m.range(f).start;
            for t in &tris {
                for &k in t {
                    let c = start + k as usize;
                    let uv = m.uvs.first().map_or([0.0; 2], |s| s[c]);
                    let n = normals[c];
                    let key = [
                        m.corner[c],
                        n[0].to_bits(),
                        n[1].to_bits(),
                        n[2].to_bits(),
                        uv[0].to_bits(),
                        uv[1].to_bits(),
                    ];
                    let i = *seen.entry(key).or_insert_with(|| {
                        of.push((m.corner[c] as usize, c));
                        of.len() as u32 - 1
                    });
                    index.push(i);
                }
            }
        }
        if index.is_empty() {
            continue;
        }
        let positions: Vec<[f32; 3]> = of.iter().map(|&(v, _)| m.pos[v]).collect();
        let normal: Vec<[f32; 3]> = of.iter().map(|&(_, c)| normals[c]).collect();
        let mut attributes =
            json!({ "POSITION": glb.floats(&positions), "NORMAL": glb.floats(&normal) });
        if let Some(uvs) = m.uvs.first() {
            let uv: Vec<[f32; 2]> = of.iter().map(|&(_, c)| [uvs[c][0], 1.0 - uvs[c][1]]).collect();
            attributes["TEXCOORD_0"] = json!(glb.floats(&uv));
        }
        if !m.skin.is_empty() {
            let joints: Vec<u8> = of
                .iter()
                .flat_map(|&(v, _)| m.skin[v].map(|w| w.0.to_le_bytes()))
                .flatten()
                .collect();
            attributes["JOINTS_0"] = json!(glb.accessor(&joints, of.len(), 5123, "VEC4"));
            let weights: Vec<[f32; 4]> = of
                .iter()
                .map(|&(v, _)| {
                    let w = m.skin[v].map(|w| w.1);
                    if w.iter().sum::<f32>() > 0.0 { w } else { [1.0, 0.0, 0.0, 0.0] }
                })
                .collect();
            attributes["WEIGHTS_0"] = json!(glb.floats(&weights));
        }
        let bytes: Vec<u8> = index.iter().flat_map(|i| i.to_le_bytes()).collect();
        let mut prim = json!({
            "attributes": attributes,
            "indices": glb.accessor(&bytes, index.len(), 5125, "SCALAR"),
            "material": material,
        });
        if !m.morphs.is_empty() {
            let targets: Vec<Value> = m
                .morphs
                .iter()
                .map(|x| {
                    let deltas: BTreeMap<u32, [f32; 3]> = x.deltas.iter().copied().collect();
                    let list: Vec<[f32; 3]> = of
                        .iter()
                        .map(|&(v, _)| deltas.get(&(v as u32)).copied().unwrap_or_default())
                        .collect();
                    json!({ "POSITION": glb.floats(&list) })
                })
                .collect();
            prim["targets"] = json!(targets);
        }
        out.push(prim);
    }
    out
}

fn corner_normals(m: &Mesh) -> Vec<[f32; 3]> {
    let around = m.vert_normals();
    let mut out = Vec::with_capacity(m.corner.len());
    for f in 0..m.faces() {
        let flat = m.normal(f);
        for &v in m.verts_of(f) {
            out.push(f32s(if m.fsmooth[f] { around[v as usize] } else { flat }));
        }
    }
    out
}

fn glb(space: &Space, only: bool, report: &mut Report) -> Result<Vec<u8>, String> {
    let mut g = Glb { data: Vec::new(), views: Vec::new(), accessors: Vec::new() };
    let ids = chosen(space, only);
    let mut nodes: Vec<Value> = Vec::new();
    let mut node_of: BTreeMap<u32, usize> = BTreeMap::new();
    for &id in &ids {
        let o = space.object(id)?;
        let mut node = json!({ "name": o.name });
        trs_json(&mut node, &o.local());
        node_of.insert(id, nodes.len());
        nodes.push(node);
    }
    let push_child = |nodes: &mut Vec<Value>, parent: usize, child: usize| {
        let list = &mut nodes[parent]["children"];
        if list.is_null() {
            *list = json!([]);
        }
        if let Some(a) = list.as_array_mut() {
            a.push(json!(child));
        }
    };
    let mut roots = Vec::new();
    for &id in &ids {
        let parent = space.object(id)?.parent;
        match node_of.get(&parent) {
            Some(&p) => push_child(&mut nodes, p, node_of[&id]),
            None => {
                // What is left out above still places it.
                trs_json(&mut nodes[node_of[&id]], &space.world(id));
                roots.push(node_of[&id]);
            }
        }
    }
    // Bones, in the pose they are in.
    let mut skins: Vec<Value> = Vec::new();
    let mut bone_nodes: BTreeMap<u32, Vec<usize>> = BTreeMap::new();
    for &id in &ids {
        let o = space.object(id)?;
        let Some(s) = &o.skel else { continue };
        let world = crate::rig::bone_world(space, id);
        let first = nodes.len();
        for (i, b) in s.bones.iter().enumerate() {
            let parent = usize::try_from(b.parent).ok().filter(|&p| p < i);
            let local = parent.map_or(world[i], |p| world[p].inverse().then_of(&world[i]));
            let mut node = json!({ "name": b.name });
            trs_json(&mut node, &local);
            nodes.push(node);
        }
        for (i, b) in s.bones.iter().enumerate() {
            let parent = usize::try_from(b.parent).ok().filter(|&p| p < i);
            let above = parent.map_or(node_of[&id], |p| first + p);
            push_child(&mut nodes, above, first + i);
        }
        report.bones += s.bones.len();
        bone_nodes.insert(id, (first..first + s.bones.len()).collect());
    }
    let mut materials: Vec<Value> = Vec::new();
    let mut material_at: BTreeMap<u32, usize> = BTreeMap::new();
    let mut textures: Vec<Value> = Vec::new();
    let mut images: Vec<Value> = Vec::new();
    let mut picture_at: BTreeMap<u32, usize> = BTreeMap::new();
    let mut meshes: Vec<Value> = Vec::new();
    let mut unlit = false;
    for &id in &ids {
        let o = space.object(id)?;
        if o.mesh == 0 {
            continue;
        }
        let eval = crate::eval::evaluated(space, id)?;
        let mut slots = Vec::new();
        for &mat in &eval.mats {
            let at = match material_at.get(&mat) {
                Some(&i) => i,
                None => {
                    let m = space.state.materials.get(&mat).cloned().unwrap_or_default();
                    let c = linear(m.color);
                    let mut v = json!({
                        "name": m.name,
                        "doubleSided": m.two_sided,
                        "pbrMetallicRoughness": {
                            "baseColorFactor": [c[0], c[1], c[2], m.alpha],
                            "metallicFactor": 0.0,
                            "roughnessFactor": 1.0,
                        },
                    });
                    if m.alpha < 0.999 {
                        v["alphaMode"] = json!("BLEND");
                    }
                    if m.mode == ShadeMode::Flat {
                        v["extensions"] = json!({ "KHR_materials_unlit": {} });
                        unlit = true;
                    }
                    if let Some(p) = space.pictures.get(&m.picture) {
                        let t = match picture_at.get(&m.picture) {
                            Some(&t) => t,
                            None => {
                                let view = g.view(&png_of(p)?);
                                images.push(json!({ "bufferView": view, "mimeType": "image/png" }));
                                textures.push(json!({ "source": images.len() - 1 }));
                                picture_at.insert(m.picture, textures.len() - 1);
                                textures.len() - 1
                            }
                        };
                        v["pbrMetallicRoughness"]["baseColorTexture"] = json!({ "index": t });
                        if p.px.iter().any(|&p| p >> 24 != 255) && m.alpha >= 0.999 {
                            v["alphaMode"] = json!("MASK");
                        }
                    }
                    materials.push(v);
                    material_at.insert(mat, materials.len() - 1);
                    materials.len() - 1
                }
            };
            slots.push(at);
        }
        let mut mesh = (*eval.mesh).clone();
        let rig = bone_nodes.get(&o.skin_to).filter(|_| !mesh.skin.is_empty());
        if rig.is_none() {
            mesh.skin.clear();
        }
        let prims = primitives(&mut g, &mesh, &slots);
        if prims.is_empty() {
            continue;
        }
        report.meshes += 1;
        report.triangles += mesh.triangle_count();
        let mut out = json!({ "name": o.name, "primitives": prims });
        if !mesh.morphs.is_empty() {
            let weights = crate::rig::shape_weights(space, id);
            let names: Vec<&String> = mesh.morphs.iter().map(|m| &m.name).collect();
            out["extras"] = json!({ "targetNames": names });
            out["weights"] = json!(
                names.iter().map(|n| weights.get(*n).copied().unwrap_or(0.0)).collect::<Vec<_>>()
            );
            report.shapes += names.len();
        }
        let node = node_of[&id];
        nodes[node]["mesh"] = json!(meshes.len());
        meshes.push(out);
        if let Some(joints) = rig
            && let Some(s) = space.object(o.skin_to)?.skel.as_deref()
        {
            let into = space.world(o.skin_to).inverse().then_of(&space.world(id));
            let inverse: Vec<u8> = crate::rig::rest_world(s)
                .iter()
                .flat_map(|r| {
                    let m = r.inverse().then_of(&into);
                    let mut c = [0.0f32; 16];
                    for row in 0..3 {
                        for col in 0..3 {
                            c[col * 4 + row] = m.m[row][col] as f32;
                        }
                        c[12 + row] = m.t[row] as f32;
                    }
                    c[15] = 1.0;
                    c.map(f32::to_le_bytes)
                })
                .flatten()
                .collect();
            let accessor = g.accessor(&inverse, joints.len(), 5126, "MAT4");
            nodes[node]["skin"] = json!(skins.len());
            skins.push(json!({ "joints": joints, "inverseBindMatrices": accessor }));
        }
    }
    // Animations.
    let mut animations: BTreeMap<String, (Vec<Value>, Vec<Value>)> = BTreeMap::new();
    for &id in &ids {
        let o = space.object(id)?;
        for clip in o.clips.iter() {
            let (samplers, channels) = animations.entry(clip.name.clone()).or_default();
            for t in &clip.tracks {
                let node = match t.bone {
                    Some(b) => bone_nodes.get(&id).and_then(|l| l.get(b as usize)).copied(),
                    None => node_of.get(&id).copied(),
                };
                let Some(node) = node else { continue };
                if t.times.is_empty() {
                    continue;
                }
                let times: Vec<[f32; 1]> = t.times.iter().map(|&v| [v]).collect();
                let input = g.floats(&times);
                let vec3 = || -> Vec<[f32; 3]> {
                    t.values.chunks_exact(3).map(|v| [v[0], v[1], v[2]]).collect()
                };
                let (output, path) = match &t.channel {
                    Channel::Move => (g.floats(&vec3()), "translation"),
                    Channel::Size => (g.floats(&vec3()), "scale"),
                    Channel::Turn => {
                        let v: Vec<[f32; 4]> =
                            t.values.chunks_exact(4).map(|v| [v[0], v[1], v[2], v[3]]).collect();
                        (g.floats(&v), "rotation")
                    }
                    Channel::Shape(_) => {
                        let v: Vec<[f32; 1]> = t.values.iter().map(|&v| [v]).collect();
                        (g.floats(&v), "weights")
                    }
                };
                channels.push(
                    json!({ "sampler": samplers.len(), "target": { "node": node, "path": path } }),
                );
                samplers.push(json!({ "input": input, "output": output }));
            }
        }
    }
    let animations: Vec<Value> = animations
        .into_iter()
        .filter(|(_, (_, c))| !c.is_empty())
        .map(|(name, (samplers, channels))| {
            json!({ "name": name, "samplers": samplers, "channels": channels })
        })
        .collect();
    report.clips = animations.len();
    if space.state.objects.values().any(|o| !o.mods.is_empty()) {
        report.notes.push("modifiers were written as the shapes they make".into());
    }
    if meshes.is_empty() {
        return Err("there is nothing to write".into());
    }
    report.objects = ids.len();
    report.materials = materials.len();
    report.pictures = images.len();
    while g.data.len() % 4 > 0 {
        g.data.push(0);
    }
    let mut doc = json!({
        "asset": { "version": "2.0", "generator": "WiderPro" },
        "scene": 0,
        "scenes": [{ "nodes": roots }],
        "nodes": nodes,
        "meshes": meshes,
        "materials": materials,
        "accessors": g.accessors,
        "bufferViews": g.views,
        "buffers": [{ "byteLength": g.data.len() }],
    });
    for (key, list) in
        [("textures", textures), ("images", images), ("skins", skins), ("animations", animations)]
    {
        if !list.is_empty() {
            doc[key] = json!(list);
        }
    }
    if unlit {
        doc["extensionsUsed"] = json!(["KHR_materials_unlit"]);
    }
    let mut text = serde_json::to_vec(&doc).map_err(|e| e.to_string())?;
    while text.len() % 4 > 0 {
        text.push(b' ');
    }
    let total = 12 + 8 + text.len() + 8 + g.data.len();
    let mut out = Vec::with_capacity(total);
    let word = |out: &mut Vec<u8>, v: usize| out.extend_from_slice(&(v as u32).to_le_bytes());
    out.extend_from_slice(b"glTF");
    word(&mut out, 2);
    word(&mut out, total);
    word(&mut out, text.len());
    out.extend_from_slice(b"JSON");
    out.extend(text);
    word(&mut out, g.data.len());
    out.extend_from_slice(b"BIN\0");
    out.extend(g.data);
    Ok(out)
}

fn obj(space: &Space, path: &Path, only: bool, report: &mut Report) -> Result<(), String> {
    let stem = path.file_stem().and_then(|s| s.to_str()).ok_or("the file name is not readable")?;
    let stem = stem.replace(char::is_whitespace, "_");
    let folder = path.parent().unwrap_or(Path::new("."));
    let mut text = format!("mtllib {stem}.mtl\n");
    let mut mtl = String::new();
    let mut named: BTreeMap<u32, String> = BTreeMap::new();
    let (mut points, mut uvs, mut normals) = (1usize, 1usize, 1usize);
    for id in chosen(space, only) {
        let o = space.object(id)?;
        if o.mesh == 0 || !space.shown(id) {
            continue;
        }
        let posed = crate::eval::posed(space, id)?;
        let m = &posed.eval.mesh;
        let mut world = (**m).clone();
        world.morphs.clear();
        world.pos = posed.pos.iter().map(|&p| f32s(p)).collect();
        let mirrored = posed.world.det() < 0.0;
        if mirrored {
            world.flip_all();
        }
        let _ = writeln!(text, "o {}", o.name.replace(char::is_whitespace, "_"));
        for p in &world.pos {
            let _ = writeln!(text, "v {} {} {}", p[0], p[1], p[2]);
        }
        let n = corner_normals(&world);
        for n in &n {
            let _ = writeln!(text, "vn {} {} {}", n[0], n[1], n[2]);
        }
        if let Some(set) = world.uvs.first() {
            for t in set {
                let _ = writeln!(text, "vt {} {}", t[0], t[1]);
            }
        }
        let mut last = None;
        for f in 0..world.faces() {
            let mat = posed.eval.mats.get(world.fmat[f] as usize).copied().unwrap_or(o.mat);
            if last != Some(mat) {
                last = Some(mat);
                let name = match named.get(&mat) {
                    Some(n) => n.clone(),
                    None => {
                        let material = space.state.materials.get(&mat).cloned().unwrap_or_default();
                        let name = format!("m{mat}");
                        let c = crate::render::rgb(material.color);
                        let _ = writeln!(
                            mtl,
                            "newmtl {name}\nKd {} {} {}\nd {}",
                            c[0], c[1], c[2], material.alpha
                        );
                        if let Some(p) = space.pictures.get(&material.picture) {
                            let file = format!("{stem}_{mat}.png");
                            std::fs::write(folder.join(&file), png_of(p)?)
                                .map_err(|e| e.to_string())?;
                            let _ = writeln!(mtl, "map_Kd {file}");
                            report.pictures += 1;
                        }
                        named.insert(mat, name.clone());
                        name
                    }
                };
                let _ = writeln!(text, "usemtl {name}");
            }
            text.push('f');
            for c in world.range(f) {
                let v = world.corner[c] as usize + points;
                let _ = match world.uvs.first() {
                    Some(_) => write!(text, " {v}/{}/{}", uvs + c, normals + c),
                    None => write!(text, " {v}//{}", normals + c),
                };
            }
            text.push('\n');
        }
        points += world.pos.len();
        normals += world.corner.len();
        if !world.uvs.is_empty() {
            uvs += world.corner.len();
        }
        report.objects += 1;
        report.meshes += 1;
        report.triangles += world.triangle_count();
    }
    if report.meshes == 0 {
        return Err("there is nothing to write".into());
    }
    report.materials = named.len();
    report.notes.push("OBJ keeps shapes and colours, not bones or animation".into());
    std::fs::write(path, text).map_err(|e| e.to_string())?;
    std::fs::write(folder.join(format!("{stem}.mtl")), mtl).map_err(|e| e.to_string())
}

fn stl(space: &Space, only: bool, report: &mut Report) -> Result<Vec<u8>, String> {
    let mut out = vec![0u8; 84];
    let mut count = 0u32;
    let mut tris = Vec::new();
    for id in chosen(space, only) {
        if space.object(id)?.mesh == 0 || !space.shown(id) {
            continue;
        }
        let posed = crate::eval::posed(space, id)?;
        let m = &posed.eval.mesh;
        let mirrored = posed.world.det() < 0.0;
        for f in 0..m.faces() {
            tris.clear();
            m.triangulate(f, &mut tris);
            let v = m.verts_of(f);
            for t in &tris {
                let mut p = t.map(|i| posed.pos[v[i as usize] as usize]);
                if mirrored {
                    p.swap(1, 2);
                }
                let n = norm(cross(sub(p[1], p[0]), sub(p[2], p[0])));
                for q in [n, p[0], p[1], p[2]] {
                    out.extend(f32s(q).iter().flat_map(|v| v.to_le_bytes()));
                }
                out.extend([0, 0]);
                count += 1;
            }
        }
        report.objects += 1;
        report.meshes += 1;
    }
    if count == 0 {
        return Err("there is nothing to write".into());
    }
    report.triangles = count as usize;
    out[80..84].copy_from_slice(&count.to_le_bytes());
    report.notes.push("STL keeps shapes only; y is up, units are metres".into());
    Ok(out)
}

/// Writes `.glb`, `.obj` or `.stl`. `options`: `selected=1` writes only the
/// current object and what hangs on it.
pub fn export(space: &Space, path: &Path, options: &str) -> Result<Report, String> {
    let args = crate::args::Args::new(options);
    let only = args.b("selected", false)?;
    args.finish()?;
    let extension =
        path.extension().and_then(|e| e.to_str()).unwrap_or_default().to_ascii_lowercase();
    let mut report = Report::default();
    match extension.as_str() {
        "glb" => {
            let data = glb(space, only, &mut report)?;
            std::fs::write(path, data).map_err(|e| e.to_string())?;
        }
        "obj" => obj(space, path, only, &mut report)?,
        "stl" => {
            let data = stl(space, only, &mut report)?;
            std::fs::write(path, data).map_err(|e| e.to_string())?;
        }
        _ => return Err("models are written as GLB, OBJ or STL".into()),
    }
    Ok(report)
}
