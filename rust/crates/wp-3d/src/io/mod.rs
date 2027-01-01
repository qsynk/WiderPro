//! Model files in and out. Units become metres, the up axis becomes y, and a
//! report says what was left out.

mod export;
mod fbx;
mod gltf_in;
mod plain;

pub use export::export;

use crate::math::*;
use crate::mesh::{Mesh, SHARP, edge};
use crate::model::{Material, Object, Picture, Selection, Space};
use std::collections::{BTreeMap, BTreeSet};
use std::path::Path;

/// The largest model file that is read.
pub const MAX_FILE: u64 = 512 << 20;
const MAX_PICTURE_FILE: u64 = 64 << 20;
/// Larger textures are made smaller.
const MAX_TEXTURE: u32 = 4096;

/// Told how far the work is (0 to 1); false cancels.
pub type Progress<'a> = dyn FnMut(f64) -> bool + 'a;

#[derive(Debug, Default, serde::Serialize)]
pub struct Report {
    pub objects: usize,
    pub meshes: usize,
    pub triangles: usize,
    pub materials: usize,
    pub pictures: usize,
    pub bones: usize,
    pub clips: usize,
    pub shapes: usize,
    /// What was changed or left out, in plain words.
    pub notes: Vec<String>,
    /// The group that holds everything that came in.
    pub root: u32,
}

/// What one import has made so far.
pub(crate) struct Import<'a, 'p> {
    pub space: &'a mut Space,
    pub report: Report,
    progress: &'a mut Progress<'p>,
    notes: BTreeSet<String>,
}

impl Import<'_, '_> {
    pub fn step(&mut self, done: f64) -> Result<(), String> {
        if (self.progress)(done) { Ok(()) } else { Err("cancelled".into()) }
    }
    pub fn note(&mut self, text: impl Into<String>) {
        self.notes.insert(text.into());
    }
    pub fn material(&mut self, m: Material) -> u32 {
        let id = self.space.new_id();
        self.space.state.materials.insert(id, m);
        self.report.materials += 1;
        id
    }
    /// A picture from the bytes of a PNG or JPEG file; none when unreadable.
    pub fn picture(&mut self, bytes: &[u8]) -> Option<Picture> {
        match decode_picture(bytes) {
            Ok(p) => Some(p),
            Err(e) => {
                self.note(format!("a texture was left out: {e}"));
                None
            }
        }
    }
    pub fn add_picture(&mut self, p: Picture) -> u32 {
        let id = self.space.new_id();
        self.space.pictures.insert(id, p.into());
        self.report.pictures += 1;
        id
    }
    /// Adds an object with a mesh whose face slots index `materials`.
    pub fn object(
        &mut self,
        mut o: Object,
        mut mesh: Option<Mesh>,
        materials: &[u32],
    ) -> Result<u32, String> {
        o.name = self.space.free_name(&o.name.replace(['/', '\n'], "-"));
        o.mat = materials
            .first()
            .copied()
            .unwrap_or_else(|| self.space.state.materials.keys().next().copied().unwrap_or(0));
        o.slots = materials.get(1..).unwrap_or_default().to_vec();
        if let Some(m) = mesh.as_mut().filter(|m| m.faces() > 0) {
            m.compact();
            m.check()?;
            self.report.meshes += 1;
            self.report.triangles += m.triangle_count();
            o.mesh = self.space.add_mesh(mesh.take().unwrap_or_default());
        }
        self.report.objects += 1;
        self.space.add_object(o)
    }
}

pub fn decode_picture(bytes: &[u8]) -> Result<Picture, String> {
    let (w, h, rgba) = if bytes.starts_with(&[0x89, b'P', b'N', b'G']) {
        let mut decoder = png::Decoder::new(std::io::Cursor::new(bytes));
        decoder.set_transformations(png::Transformations::normalize_to_color8());
        let mut reader = decoder.read_info().map_err(|e| e.to_string())?;
        let info = reader.info();
        if info.width > 16384 || info.height > 16384 {
            return Err("the picture is too large".into());
        }
        let mut data = vec![0; reader.output_buffer_size().ok_or("the picture is too large")?];
        let frame = reader.next_frame(&mut data).map_err(|e| e.to_string())?;
        data.truncate(frame.buffer_size());
        let rgba: Vec<u8> = match frame.color_type {
            png::ColorType::Rgba => data,
            png::ColorType::Rgb => {
                data.chunks_exact(3).flat_map(|c| [c[0], c[1], c[2], 255]).collect()
            }
            png::ColorType::Grayscale => data.iter().flat_map(|&g| [g, g, g, 255]).collect(),
            png::ColorType::GrayscaleAlpha => {
                data.chunks_exact(2).flat_map(|c| [c[0], c[0], c[0], c[1]]).collect()
            }
            png::ColorType::Indexed => return Err("unexpected picture kind".into()),
        };
        (frame.width, frame.height, rgba)
    } else if bytes.starts_with(&[0xff, 0xd8]) {
        use zune_jpeg::zune_core::{bytestream::ZCursor, colorspace::ColorSpace};
        let options = zune_jpeg::zune_core::options::DecoderOptions::default()
            .jpeg_set_out_colorspace(ColorSpace::RGBA)
            .set_max_width(16384)
            .set_max_height(16384);
        let mut decoder = zune_jpeg::JpegDecoder::new_with_options(ZCursor::new(bytes), options);
        let data = decoder.decode().map_err(|e| format!("{e:?}"))?;
        let info = decoder.info().ok_or("no picture in the file")?;
        (u32::from(info.width), u32::from(info.height), data)
    } else {
        return Err("only PNG and JPEG pictures are read".into());
    };
    if w == 0 || h == 0 || rgba.len() < w as usize * h as usize * 4 {
        return Err("the picture is cut short".into());
    }
    let step = w.max(h).div_ceil(MAX_TEXTURE);
    let (nw, nh) = ((w / step).max(1), (h / step).max(1));
    let mut px = Vec::with_capacity(nw as usize * nh as usize);
    for y in 0..nh {
        for x in 0..nw {
            let i = ((y * step) as usize * w as usize + (x * step) as usize) * 4;
            let [r, g, b, a] = [0, 1, 2, 3].map(|k| u32::from(rgba[i + k]));
            let m = |c: u32| (c * a + 127) / 255;
            px.push((a << 24) | (m(r) << 16) | (m(g) << 8) | m(b));
        }
    }
    Ok(Picture { w: nw, h: nh, px })
}

/// Reads a file named inside a model, but only a picture or material file at
/// or below the model's own folder.
pub(crate) fn side_file(folder: &Path, name: &str) -> Option<Vec<u8>> {
    let name = name.replace('\\', "/");
    let relative = Path::new(&name);
    let safe = relative
        .components()
        .all(|c| matches!(c, std::path::Component::Normal(_) | std::path::Component::CurDir));
    let candidates =
        [safe.then(|| folder.join(relative)), relative.file_name().map(|n| folder.join(n))];
    candidates.into_iter().flatten().find_map(|p| {
        let meta = std::fs::metadata(&p).ok()?;
        (meta.is_file() && meta.len() <= MAX_PICTURE_FILE).then(|| std::fs::read(&p).ok())?
    })
}

/// Colours in model files are often linear light.
pub(crate) fn srgb(linear: f64) -> u32 {
    let v = linear.clamp(0.0, 1.0);
    let s = if v <= 0.003_130_8 { v * 12.92 } else { 1.055 * libm::pow(v, 1.0 / 2.4) - 0.055 };
    (s * 255.0 + 0.5) as u32
}
pub(crate) fn srgb_rgb(c: [f64; 3]) -> u32 {
    (srgb(c[0]) << 16) | (srgb(c[1]) << 8) | srgb(c[2])
}

/// Makes the points of split triangles one again, and marks the edges where
/// the file had the surface broken. `normals`: per corner.
pub(crate) fn tidy(mesh: &mut Mesh, normals: &[V3]) {
    // Shading: a face whose corners all agree with it is flat.
    for f in 0..mesh.faces() {
        let flat = mesh.normal(f);
        let r = mesh.range(f);
        mesh.fsmooth[f] = !normals.is_empty() && r.clone().any(|c| dot(normals[c], flat) < 0.9995);
    }
    // Points that are the same in place, weights and shapes become one.
    let mut shape: Vec<Vec<[u32; 3]>> = vec![Vec::new(); mesh.pos.len()];
    for m in &mesh.morphs {
        for &(v, d) in &m.deltas {
            shape[v as usize].push(d.map(f32::to_bits));
        }
    }
    let mut first: BTreeMap<Vec<u32>, u32> = BTreeMap::new();
    let to: Vec<u32> = (0..mesh.pos.len())
        .map(|i| {
            let mut key: Vec<u32> = mesh.pos[i].map(|v| (v + 0.0).to_bits()).to_vec();
            if let Some(w) = mesh.skin.get(i) {
                key.extend(w.iter().flat_map(|&(b, k)| [u32::from(b), k.to_bits()]));
            }
            key.extend(shape[i].iter().flatten());
            *first.entry(key).or_insert(i as u32)
        })
        .collect();
    // Where two faces disagree about the normal at a shared edge, it is sharp.
    let mut seen: BTreeMap<(u32, u32), [V3; 2]> = BTreeMap::new();
    let mut sharp = Vec::new();
    if !normals.is_empty() {
        for f in 0..mesh.faces() {
            let r = mesh.range(f);
            for c in r.clone() {
                let d = if c + 1 == r.end { r.start } else { c + 1 };
                let (a, b) = (to[mesh.corner[c] as usize], to[mesh.corner[d] as usize]);
                let n = if a < b { [normals[c], normals[d]] } else { [normals[d], normals[c]] };
                match seen.get(&edge(a, b)) {
                    Some(m) if (0..2).any(|i| dot(n[i], m[i]) < 0.98) => sharp.push(edge(a, b)),
                    Some(_) => {}
                    None => {
                        seen.insert(edge(a, b), n);
                    }
                }
            }
        }
    }
    for k in sharp {
        *mesh.marks.entry(k).or_default() |= SHARP;
    }
    // Morph points that merge keep one movement.
    for m in &mut mesh.morphs {
        m.deltas.retain(|d| to[d.0 as usize] == d.0);
    }
    mesh.remap(&to);
}

/// Reads a model file into the space, under a new group. `options`:
/// `scale=<factor>`, `up=y|z` (STL and PLY), `ground=1` (stand it on the
/// ground).
pub fn import(
    space: &mut Space,
    path: &Path,
    options: &str,
    progress: &mut Progress,
) -> Result<Report, String> {
    let meta = std::fs::metadata(path).map_err(|e| format!("the file cannot be read: {e}"))?;
    if meta.len() > MAX_FILE {
        return Err("the file is too large".into());
    }
    let args = crate::args::Args::new(options);
    let scale = args.f("scale", 1.0)?.clamp(1e-6, 1e6);
    let up_z = args.get("up").map(|u| u == "z");
    let ground = args.b("ground", false)?;
    args.finish()?;
    let extension =
        path.extension().and_then(|e| e.to_str()).unwrap_or_default().to_ascii_lowercase();
    let name = path.file_stem().and_then(|n| n.to_str()).unwrap_or("Model").to_string();

    let mut next = space.clone();
    let mut im =
        Import { space: &mut next, report: Report::default(), progress, notes: BTreeSet::new() };
    im.step(0.0)?;
    let root = im.object(Object { name, ..Object::default() }, None, &[])?;
    im.report.objects -= 1;
    // A damaged file must not end the program.
    let read =
        std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| match extension.as_str() {
            "glb" | "gltf" | "vrm" => gltf_in::read(&mut im, path, root),
            "fbx" | "obj" => fbx::read(&mut im, path, root),
            "stl" => plain::stl(&mut im, path, root, up_z.unwrap_or(true)),
            "ply" => plain::ply(&mut im, path, root, up_z.unwrap_or(false)),
            _ => {
                Err("this kind of file is not read: use GLB, glTF, VRM, FBX, OBJ, STL or PLY"
                    .into())
            }
        }));
    read.unwrap_or_else(|_| Err("the file is damaged".into()))?;
    let Import { mut report, notes, .. } = im;
    if report.triangles == 0 {
        return Err("there are no faces in the file".into());
    }
    if scale != 1.0 {
        next.object_mut(root)?.scl = [scale; 3];
    }
    if ground {
        crate::ops::apply(&mut next, &format!("sel obj {root}"))?;
        let lowest = crate::render::collect(&next)?
            .iter()
            .filter(|i| next.is_below(i.object, root))
            .map(|i| i.geo.bounds.0[1])
            .fold(f64::MAX, f64::min);
        if lowest < f64::MAX {
            next.object_mut(root)?.pos[1] -= lowest;
        }
    }
    next.state.sel = Selection { obj: root, ..Selection::default() };
    next.touch();
    *space = next;
    report.notes = notes.into_iter().collect();
    report.root = root;
    let _ = progress(1.0);
    Ok(report)
}
