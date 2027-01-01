//! STL and PLY: triangles and polygons without much else.

use super::{Import, tidy};
use crate::mesh::{Face, MAX_CORNERS, MAX_VERTS, Mesh};
use crate::model::Object;
use std::path::Path;

/// Puts one mesh under the root, z-up turned to y-up when asked.
fn finish(im: &mut Import, mut mesh: Mesh, root: u32, z_up: bool) -> Result<(), String> {
    if z_up {
        for p in &mut mesh.pos {
            *p = [p[0], p[2], -p[1]];
        }
        im.note("turned so that the file's z axis is up");
    }
    if mesh.pos.iter().flatten().any(|v| !v.is_finite()) {
        return Err("the file has numbers that are none".into());
    }
    if let Some((lo, hi)) = mesh.bounds()
        && (0..3).map(|i| hi[i] - lo[i]).fold(0.0, f64::max) > 50.0
    {
        for p in &mut mesh.pos {
            *p = p.map(|v| v * 0.001);
        }
        im.note("read as millimetres, being very large");
    }
    tidy(&mut mesh, &[]);
    let o = Object { name: "Mesh".into(), parent: root, ..Object::default() };
    im.object(o, Some(mesh), &[])?;
    Ok(())
}

fn add_triangle(mesh: &mut Mesh, p: [[f32; 3]; 3]) -> Result<(), String> {
    if mesh.pos.len() + 3 > MAX_VERTS {
        return Err("too many triangles".into());
    }
    let n = mesh.pos.len() as u32;
    mesh.pos.extend(p);
    mesh.push(&Face::plain(vec![n, n + 1, n + 2]));
    Ok(())
}

pub fn stl(im: &mut Import, path: &Path, root: u32, z_up: bool) -> Result<(), String> {
    let data = std::fs::read(path).map_err(|e| e.to_string())?;
    let mut mesh = Mesh { starts: vec![0], ..Mesh::default() };
    let binary_count = data
        .get(80..84)
        .map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]) as usize)
        .filter(|&n| n.checked_mul(50).is_some_and(|l| l + 84 == data.len()));
    if let Some(count) = binary_count {
        for (i, t) in data[84..].chunks_exact(50).enumerate().take(count) {
            if i % 20_000 == 0 {
                im.step(0.1 + 0.6 * i as f64 / count as f64)?;
            }
            let at = |o: usize| f32::from_le_bytes([t[o], t[o + 1], t[o + 2], t[o + 3]]);
            let p = [12, 24, 36].map(|o| [at(o), at(o + 4), at(o + 8)]);
            add_triangle(&mut mesh, p)?;
        }
    } else {
        let text = String::from_utf8_lossy(&data);
        let mut corner = Vec::new();
        for line in text.lines() {
            let mut words = line.split_whitespace();
            if words.next() == Some("vertex") {
                let v: Vec<f32> = words.filter_map(|w| w.parse().ok()).collect();
                let [x, y, z] = v[..] else { return Err("damaged STL file".into()) };
                corner.push([x, y, z]);
                if corner.len() == 3 {
                    add_triangle(&mut mesh, [corner[0], corner[1], corner[2]])?;
                    corner.clear();
                }
            }
        }
    }
    finish(im, mesh, root, z_up)
}

#[derive(Clone, Copy, PartialEq)]
enum Kind {
    I8,
    U8,
    I16,
    U16,
    I32,
    U32,
    F32,
    F64,
}

impl Kind {
    fn of(s: &str) -> Result<Kind, String> {
        Ok(match s {
            "char" | "int8" => Kind::I8,
            "uchar" | "uint8" => Kind::U8,
            "short" | "int16" => Kind::I16,
            "ushort" | "uint16" => Kind::U16,
            "int" | "int32" => Kind::I32,
            "uint" | "uint32" => Kind::U32,
            "float" | "float32" => Kind::F32,
            "double" | "float64" => Kind::F64,
            _ => return Err(format!("unknown number kind {s} in PLY")),
        })
    }
    fn size(self) -> usize {
        match self {
            Kind::I8 | Kind::U8 => 1,
            Kind::I16 | Kind::U16 => 2,
            Kind::I32 | Kind::U32 | Kind::F32 => 4,
            Kind::F64 => 8,
        }
    }
}

struct Property {
    name: String,
    /// The kind of the count, for lists.
    list: Option<Kind>,
    kind: Kind,
}

struct Element {
    name: String,
    count: usize,
    properties: Vec<Property>,
}

enum Source<'a> {
    Text(std::str::SplitAsciiWhitespace<'a>),
    Bytes(&'a [u8], bool),
}

impl Source<'_> {
    fn number(&mut self, k: Kind) -> Result<f64, String> {
        let short = || "the PLY file is cut short".to_string();
        match self {
            Source::Text(words) => words.next().and_then(|w| w.parse().ok()).ok_or_else(short),
            Source::Bytes(data, big) => {
                let n = k.size();
                if data.len() < n {
                    return Err(short());
                }
                let mut b = [0u8; 8];
                b[..n].copy_from_slice(&data[..n]);
                if *big {
                    b[..n].reverse();
                }
                *data = &data[n..];
                let four = [b[0], b[1], b[2], b[3]];
                Ok(match k {
                    Kind::I8 => f64::from(b[0] as i8),
                    Kind::U8 => f64::from(b[0]),
                    Kind::I16 => f64::from(i16::from_le_bytes([b[0], b[1]])),
                    Kind::U16 => f64::from(u16::from_le_bytes([b[0], b[1]])),
                    Kind::I32 => f64::from(i32::from_le_bytes(four)),
                    Kind::U32 => f64::from(u32::from_le_bytes(four)),
                    Kind::F32 => f64::from(f32::from_le_bytes(four)),
                    Kind::F64 => f64::from_le_bytes(b),
                })
            }
        }
    }
}

pub fn ply(im: &mut Import, path: &Path, root: u32, z_up: bool) -> Result<(), String> {
    let data = std::fs::read(path).map_err(|e| e.to_string())?;
    let end = data.windows(10).position(|w| w == b"end_header").ok_or("this is not a PLY file")?;
    let body = data[end..].iter().position(|&b| b == b'\n').map_or(data.len(), |i| end + i + 1);
    let header = String::from_utf8_lossy(&data[..end]);
    let mut lines = header.lines();
    if lines.next().map(str::trim) != Some("ply") {
        return Err("this is not a PLY file".into());
    }
    let mut format = "";
    let mut elements: Vec<Element> = Vec::new();
    for line in lines {
        let w: Vec<&str> = line.split_whitespace().collect();
        match w.as_slice() {
            ["format", f, ..] => format = f,
            ["element", name, n] => elements.push(Element {
                name: (*name).into(),
                count: n.parse().map_err(|_| "damaged PLY header")?,
                properties: Vec::new(),
            }),
            ["property", "list", count, kind, name] => {
                let e = elements.last_mut().ok_or("damaged PLY header")?;
                let list = Some(Kind::of(count)?);
                e.properties.push(Property { name: (*name).into(), list, kind: Kind::of(kind)? });
            }
            ["property", kind, name] => {
                let e = elements.last_mut().ok_or("damaged PLY header")?;
                let kind = Kind::of(kind)?;
                e.properties.push(Property { name: (*name).into(), list: None, kind });
            }
            _ => {}
        }
    }
    let text;
    let mut source = match format {
        "ascii" => {
            text = String::from_utf8_lossy(&data[body..]);
            Source::Text(text.split_ascii_whitespace())
        }
        "binary_little_endian" => Source::Bytes(&data[body..], false),
        "binary_big_endian" => Source::Bytes(&data[body..], true),
        _ => return Err("unknown PLY format".into()),
    };
    let mut mesh = Mesh { starts: vec![0], ..Mesh::default() };
    for e in &elements {
        if e.count > MAX_CORNERS || e.count > data.len() {
            return Err("the PLY file is damaged".into());
        }
        for i in 0..e.count {
            if i % 50_000 == 0 {
                im.step(0.1 + 0.6 * i as f64 / e.count as f64)?;
            }
            let mut point = [0.0f32; 3];
            let mut face: Vec<u32> = Vec::new();
            for p in &e.properties {
                match p.list {
                    Some(count) => {
                        let n = source.number(count)?;
                        if !(0.0..=20_000.0).contains(&n) {
                            return Err("the PLY file is damaged".into());
                        }
                        for _ in 0..n as usize {
                            let v = source.number(p.kind)?;
                            if p.name.starts_with("vertex_ind") {
                                face.push(v as u32);
                            }
                        }
                    }
                    None => {
                        let v = source.number(p.kind)?;
                        match p.name.as_str() {
                            "x" => point[0] = v as f32,
                            "y" => point[1] = v as f32,
                            "z" => point[2] = v as f32,
                            "red" | "diffuse_red" => im.note("colours of points are left out"),
                            _ => {}
                        }
                    }
                }
            }
            if e.name == "vertex" {
                if mesh.pos.len() >= MAX_VERTS {
                    return Err("too many points".into());
                }
                mesh.pos.push(point);
            } else if e.name == "face" && face.len() >= 3 {
                if face.iter().any(|&v| v as usize >= mesh.pos.len())
                    || mesh.corner.len() + face.len() > MAX_CORNERS
                {
                    return Err("the PLY file is damaged".into());
                }
                mesh.push(&Face::plain(face));
            }
        }
    }
    finish(im, mesh, root, z_up)
}
