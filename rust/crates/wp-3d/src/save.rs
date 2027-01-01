//! Saving: the settings as one small part, each mesh and picture as a part of
//! its own, so that a change of pose does not write the meshes again.

use crate::mesh::{MAX_CORNERS, MAX_VERTS, Mesh, Morph, Weights};
use crate::model::{MAX_PICTURE_SIDE, Picture, Space, State};
use std::collections::BTreeMap;
use std::io::{Read, Write};
use std::sync::Arc;

const VERSION: u32 = 1;
/// The largest unpacked part that is read.
const MAX_PART: u64 = 600 << 20;

struct Out(Vec<u8>);

impl Out {
    fn u32(&mut self, v: u32) {
        self.0.extend_from_slice(&v.to_le_bytes());
    }
    fn f32(&mut self, v: f32) {
        self.u32(v.to_bits());
    }
    fn text(&mut self, s: &str) {
        self.u32(s.len() as u32);
        self.0.extend_from_slice(s.as_bytes());
    }
}

struct In<'a>(&'a [u8]);

impl<'a> In<'a> {
    fn take(&mut self, n: usize) -> Result<&'a [u8], String> {
        if n > self.0.len() {
            return Err("the 3D data is cut short".into());
        }
        let (a, b) = self.0.split_at(n);
        self.0 = b;
        Ok(a)
    }
    fn u32(&mut self) -> Result<u32, String> {
        let b = self.take(4)?;
        Ok(u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
    }
    fn f32(&mut self) -> Result<f32, String> {
        Ok(f32::from_bits(self.u32()?))
    }
    /// A count of things of at least `size` bytes each, which must still fit.
    fn count(&mut self, size: usize) -> Result<usize, String> {
        let n = self.u32()? as usize;
        if n.checked_mul(size).is_none_or(|b| b > self.0.len()) {
            return Err("the 3D data is damaged".into());
        }
        Ok(n)
    }
    fn text(&mut self) -> Result<String, String> {
        let n = self.count(1)?;
        Ok(String::from_utf8_lossy(self.take(n)?).into_owned())
    }
}

pub fn mesh_bytes(m: &Mesh) -> Vec<u8> {
    let mut o = Out(Vec::with_capacity(m.pos.len() * 12 + m.corner.len() * 4 + 64));
    o.u32(m.pos.len() as u32);
    for v in m.pos.iter().flatten() {
        o.f32(*v);
    }
    o.u32(m.faces() as u32);
    for f in 0..m.faces() {
        o.u32(m.verts_of(f).len() as u32);
    }
    o.u32(m.corner.len() as u32);
    for v in &m.corner {
        o.u32(*v);
    }
    o.u32(m.uvs.len() as u32);
    for s in &m.uvs {
        for v in s.iter().flatten() {
            o.f32(*v);
        }
    }
    for (mat, smooth) in m.fmat.iter().zip(&m.fsmooth) {
        o.u32(u32::from(*mat) | (u32::from(*smooth) << 16));
    }
    o.u32(m.marks.len() as u32);
    for (&(a, b), &k) in &m.marks {
        o.u32(a);
        o.u32(b);
        o.u32(u32::from(k));
    }
    o.u32(m.skin.len() as u32);
    for w in &m.skin {
        for &(b, k) in w {
            o.u32(u32::from(b));
            o.f32(k);
        }
    }
    o.u32(m.morphs.len() as u32);
    for x in &m.morphs {
        o.text(&x.name);
        o.u32(x.deltas.len() as u32);
        for (v, d) in &x.deltas {
            o.u32(*v);
            for c in d {
                o.f32(*c);
            }
        }
    }
    o.0
}

pub fn mesh_from(bytes: &[u8]) -> Result<Mesh, String> {
    let mut i = In(bytes);
    let mut m = Mesh::default();
    let points = i.count(12)?;
    if points > MAX_VERTS {
        return Err("the mesh is too large".into());
    }
    for _ in 0..points {
        m.pos.push([i.f32()?, i.f32()?, i.f32()?]);
    }
    let faces = i.count(4)?;
    m.starts.push(0);
    let mut total = 0u64;
    for _ in 0..faces {
        total += u64::from(i.u32()?);
        if total > MAX_CORNERS as u64 {
            return Err("the mesh is too large".into());
        }
        m.starts.push(total as u32);
    }
    let corners = i.count(4)?;
    for _ in 0..corners {
        m.corner.push(i.u32()?);
    }
    let sets = i.u32()? as usize;
    if sets > 4 {
        return Err("too many texture coordinate sets".into());
    }
    for _ in 0..sets {
        let mut s = Vec::with_capacity(corners.min(i.0.len() / 8));
        for _ in 0..corners {
            s.push([i.f32()?, i.f32()?]);
        }
        m.uvs.push(s);
    }
    for _ in 0..faces {
        let v = i.u32()?;
        m.fmat.push(v as u16);
        m.fsmooth.push(v & 0x1_0000 != 0);
    }
    for _ in 0..i.count(12)? {
        let (a, b, k) = (i.u32()?, i.u32()?, i.u32()?);
        m.marks.insert((a, b), k as u8);
    }
    for _ in 0..i.count(32)? {
        let mut w = Weights::default();
        for x in &mut w {
            *x = (i.u32()? as u16, i.f32()?);
        }
        m.skin.push(w);
    }
    for _ in 0..i.count(8)? {
        let name = i.text()?;
        let mut deltas = Vec::new();
        for _ in 0..i.count(16)? {
            deltas.push((i.u32()?, [i.f32()?, i.f32()?, i.f32()?]));
        }
        m.morphs.push(Morph { name, deltas });
    }
    m.check()?;
    Ok(m)
}

fn picture_bytes(p: &Picture) -> Vec<u8> {
    let mut o = Out(Vec::with_capacity(p.px.len() * 4 + 8));
    o.u32(p.w);
    o.u32(p.h);
    for px in &p.px {
        o.u32(*px);
    }
    o.0
}

fn picture_from(bytes: &[u8]) -> Result<Picture, String> {
    let mut i = In(bytes);
    let (w, h) = (i.u32()?, i.u32()?);
    if w == 0 || h == 0 || w > MAX_PICTURE_SIDE || h > MAX_PICTURE_SIDE {
        return Err("a picture is too large".into());
    }
    let mut px = Vec::new();
    for c in i.take(w as usize * h as usize * 4)?.chunks_exact(4) {
        px.push(u32::from_le_bytes([c[0], c[1], c[2], c[3]]));
    }
    Ok(Picture { w, h, px })
}

/// The settings and which parts there are.
#[derive(serde::Serialize, serde::Deserialize)]
struct Document {
    version: u32,
    state: State,
}

pub fn state_json(s: &Space) -> Vec<u8> {
    serde_json::to_vec(&Document { version: VERSION, state: s.state.clone() }).unwrap_or_default()
}

fn pack(data: &[u8]) -> Vec<u8> {
    zstd::bulk::compress(data, 3).unwrap_or_default()
}

fn unpack(data: &[u8]) -> Result<Vec<u8>, String> {
    let bad = |_| "the 3D data cannot be unpacked".to_string();
    let reader = zstd::stream::read::Decoder::new(data).map_err(bad)?;
    let mut out = Vec::new();
    reader.take(MAX_PART + 1).read_to_end(&mut out).map_err(bad)?;
    if out.len() as u64 > MAX_PART {
        return Err("the 3D data is too large".into());
    }
    Ok(out)
}

/// A mesh or picture as it is saved.
pub struct Part {
    /// From the contents: equal parts have equal names.
    pub name: u64,
    pub data: Vec<u8>,
}

/// What one part holds, before packing: kind 1 mesh, 2 picture; then its id.
fn part_raw(kind: u8, id: u32, body: Vec<u8>) -> Vec<u8> {
    let mut o = Out(vec![kind]);
    o.u32(id);
    o.0.extend(body);
    o.0
}

/// The contents of every part, not yet packed, with its name.
fn raw_parts(s: &Space) -> impl Iterator<Item = (u64, Vec<u8>)> + '_ {
    let named = |raw: Vec<u8>| {
        let mut h = crate::hash::Fnv::default();
        h.bytes(&raw);
        (h.0, raw)
    };
    let meshes = s.meshes.iter().map(move |(&id, m)| named(part_raw(1, id, mesh_bytes(m))));
    let pictures = s.pictures.iter().map(move |(&id, p)| named(part_raw(2, id, picture_bytes(p))));
    meshes.chain(pictures)
}

pub fn part_names(s: &Space) -> Vec<u64> {
    raw_parts(s).map(|p| p.0).collect()
}

/// The part of that name, packed.
pub fn part(s: &Space, index: usize) -> Option<Part> {
    raw_parts(s).nth(index).map(|(name, raw)| Part { name, data: pack(&raw) })
}

/// The settings alone, packed.
pub fn state(s: &Space) -> Vec<u8> {
    pack(&state_json(s))
}

pub fn load_parts(state: &[u8], parts: &[&[u8]]) -> Result<Space, String> {
    let json = unpack(state)?;
    let doc: Document =
        serde_json::from_slice(&json).map_err(|e| format!("the 3D data is damaged: {e}"))?;
    if doc.version > VERSION {
        return Err("this 3D layer comes from a newer version of the program".into());
    }
    let mut s = Space { state: doc.state, ..Space::new() };
    let mut meshes = BTreeMap::new();
    let mut pictures = BTreeMap::new();
    for p in parts {
        let raw = unpack(p)?;
        let mut i = In(&raw);
        let kind = i.take(1)?[0];
        let id = i.u32()?;
        match kind {
            1 => {
                meshes.insert(id, Arc::new(mesh_from(i.0)?));
            }
            2 => {
                pictures.insert(id, Arc::new(picture_from(i.0)?));
            }
            _ => {}
        }
    }
    s.meshes = meshes;
    s.pictures = pictures;
    // Nothing may point at what is not there.
    let ids: Vec<u32> = s.state.objects.keys().copied().collect();
    for id in ids {
        let has_mesh = s.meshes.contains_key(&s.object(id)?.mesh);
        let o = s.object_mut(id)?;
        if !has_mesh {
            o.mesh = 0;
        }
        o.mods.truncate(16);
    }
    crate::eval::check_references(&mut s);
    s.touch();
    Ok(s)
}

const MAGIC: &[u8; 4] = b"WP3D";

/// Everything in one piece.
pub fn save(s: &Space) -> Vec<u8> {
    let mut out = Vec::new();
    out.extend_from_slice(MAGIC);
    let mut add = |data: &[u8]| {
        let _ = out.write_all(&(data.len() as u64).to_le_bytes());
        out.extend_from_slice(data);
    };
    add(&state(s));
    for (_, raw) in raw_parts(s) {
        add(&pack(&raw));
    }
    out
}

pub fn load(data: &[u8]) -> Result<Space, String> {
    let mut i = In(data);
    if i.take(4)? != MAGIC {
        return Err("this is not 3D data".into());
    }
    let mut pieces: Vec<&[u8]> = Vec::new();
    while !i.0.is_empty() {
        let b = i.take(8)?;
        let n = u64::from_le_bytes([b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]]);
        pieces.push(i.take(usize::try_from(n).map_err(|_| "the 3D data is damaged")?)?);
    }
    let Some((state, parts)) = pieces.split_first() else {
        return Err("the 3D data is cut short".into());
    };
    load_parts(state, parts)
}
