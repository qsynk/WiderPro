//! Adding, removing and arranging whole objects.

use super::{current, object_ref};
use crate::args::{Args, colour, number, points2, unquote, vec3};
use crate::math::*;
use crate::mesh::Mesh;
use crate::model::{Material, Object, Selection, Space};
use crate::prim;

/// The mesh of a ready-made shape and the name it is given.
fn shape(a: &Args, kind: &str) -> Result<(Option<Mesh>, &'static str), String> {
    let seg = |d: u32| a.n("seg", d);
    let size = |key: &str, d: f64| -> Result<f64, String> { Ok(a.f(key, d)?.clamp(1e-4, 1e4)) };
    Ok(match kind {
        "cube" => {
            let s = size("size", 1.0)?;
            (Some(prim::cube([size("w", s)?, size("h", s)?, size("d", s)?])), "Cube")
        }
        "plane" => {
            let s = size("size", 2.0)?;
            let cuts = a.n("cuts", 1)?;
            (Some(prim::plane([size("w", s)?, size("d", s)?], [cuts, cuts])), "Plane")
        }
        "cyl" => {
            let r = size("r", 0.5)?;
            (Some(prim::cylinder(r, r, size("h", 1.0)?, seg(24)?)), "Cylinder")
        }
        "cone" => {
            let top = a.f("top", 0.0)?.max(0.0);
            (Some(prim::cylinder(size("r", 0.5)?, top, size("h", 1.0)?, seg(24)?)), "Cone")
        }
        "sph" => {
            (Some(prim::sphere(size("r", 0.5)?, seg(32)?.min(1000), a.n("rings", 16)?)), "Sphere")
        }
        "ico" => (Some(prim::ico_sphere(size("r", 0.5)?, a.n("level", 2)?)), "Ico sphere"),
        "torus" => (
            Some(prim::torus(
                size("r", 0.5)?,
                size("tube", 0.15)?,
                seg(32)?.min(500),
                a.n("sides", 12)?,
            )),
            "Torus",
        ),
        "capsule" => (
            Some(prim::capsule(size("r", 0.25)?, size("h", 1.2)?, seg(24)?, a.n("rings", 6)?)),
            "Capsule",
        ),
        "stairs" => (
            Some(prim::stairs(
                size("w", 1.0)?,
                size("h", 1.0)?,
                size("d", 1.5)?,
                a.n("steps", 6)?,
            )?),
            "Stairs",
        ),
        "arch" => (
            Some(prim::arch(
                size("w", 2.0)?,
                size("h", 2.4)?,
                size("d", 0.3)?,
                size("open", 1.2)?,
                a.f("spring", 1.4)?,
                seg(16)?,
            )?),
            "Arch",
        ),
        "pipe" => {
            let path = a
                .get("pts")
                .unwrap_or("0,0,0;0,1,0;1,1,0")
                .split(';')
                .filter(|p| !p.is_empty())
                .map(vec3)
                .collect::<Result<Vec<_>, _>>()?;
            (Some(prim::pipe(&path, size("r", 0.08)?, a.n("sides", 12)?)?), "Pipe")
        }
        "outline" => {
            let pts = points2(a.get("pts").ok_or("an outline needs pts=")?)?;
            let holes = a
                .get("holes")
                .map(|h| h.split('|').map(points2).collect::<Result<Vec<_>, _>>())
                .transpose()?
                .unwrap_or_default();
            let mesh = prim::extrude_outline(
                &pts,
                &holes,
                a.f("depth", 0.2)?,
                a.f("bevel", 0.0)?,
                a.n("seg", 2)?,
            )?;
            (Some(mesh), "Shape")
        }
        "lathe" => {
            let profile = points2(a.get("pts").ok_or("a lathe needs pts=")?)?;
            if !(2..=4000).contains(&profile.len()) {
                return Err("a lathe needs 2 to 4000 points of distance,height".into());
            }
            let smooth = vec![true; profile.len()];
            let mut mesh = prim::lathe(&profile, seg(32)?.min(128), &smooth, true);
            prim::sharpen_corners(&mut mesh, &profile, 40.0);
            (Some(mesh), "Turned")
        }
        "empty" => (None, "Group"),
        _ => return Err(format!("unknown shape: {kind}")),
    })
}

fn place(o: &mut Object, a: &Args) -> Result<(), String> {
    o.pos = a.v("pos", a.v("at", o.pos)?)?;
    o.rot = a.v("rot", o.rot)?;
    o.scl = match a.get("scl") {
        Some(s) if !s.contains(',') => [number(s)?; 3],
        Some(s) => vec3(s)?,
        None => o.scl,
    };
    Ok(())
}

/// A material of this colour, made if there is none yet.
fn material_of(space: &mut Space, rgb: u32) -> u32 {
    let name = format!("#{rgb:06x}");
    if let Some((&id, _)) = space.state.materials.iter().find(|(_, m)| m.name == name) {
        return id;
    }
    let id = space.new_id();
    space.state.materials.insert(id, Material { name, color: rgb, ..Material::default() });
    id
}

/// Puts a new object into the space and makes it the current one.
pub fn add(space: &mut Space, mut o: Object, mesh: Option<Mesh>, a: &Args) -> Result<u32, String> {
    place(&mut o, a)?;
    if let Some(n) = a.get("name") {
        o.name = n.replace('/', "-");
    }
    o.name = space.free_name(&o.name);
    if let Some(p) = a.get("parent") {
        o.parent = object_ref(space, p)?;
    }
    o.mat = match (a.get("color"), a.get("mat")) {
        (Some(c), _) => material_of(space, colour(c)?),
        (None, Some(m)) => super::scene::material_ref(space, m)?,
        (None, None) => space.state.materials.keys().next().copied().unwrap_or(0),
    };
    if let Some(mut mesh) = mesh {
        mesh.check()?;
        mesh.compact();
        o.mesh = space.add_mesh(mesh);
    }
    let id = space.add_object(o)?;
    space.state.sel = Selection { obj: id, ..Selection::default() };
    Ok(id)
}

pub fn apply(space: &mut Space, a: &Args) -> Result<(), String> {
    if a.need(0, "obj")? == "xf" {
        let id = object_ref(space, a.need(1, "the object")?)?;
        return place(space.object_mut(id)?, a);
    }
    let what = a.need(1, "what to do")?;
    // The object named by word 2, or the current one.
    let target = |space: &Space| match a.word(2) {
        Some(s) => object_ref(space, s),
        None => current(space),
    };
    match what {
        "+" => {
            let kind = a.need(2, "the shape")?;
            if kind == "mannequin" || kind == "hand" {
                return crate::mannequin::put(space, kind, a);
            }
            let (mesh, name) = shape(a, kind)?;
            let o = Object { name: name.into(), ..Object::default() };
            add(space, o, mesh, a)?;
        }
        "-" => {
            let id = target(space)?;
            space.remove_object(id)?;
        }
        "sel" => {
            let id = target(space)?;
            space.state.sel = Selection { obj: id, ..Selection::default() };
        }
        "name" => {
            let id = object_ref(space, a.need(2, "the object")?)?;
            let name = unquote(a.need(3, "the name")?).replace('/', "-");
            space.object_mut(id)?.name = name;
        }
        "parent" => {
            let id = object_ref(space, a.need(2, "the object")?)?;
            let to = a.need(3, "the parent")?;
            let parent = if to == "0" { 0 } else { object_ref(space, to)? };
            if parent != 0 && space.is_below(parent, id) {
                return Err("an object cannot hang below itself".into());
            }
            // It stays where it is in the world.
            let world = space.world(id);
            let local = space.world(parent).inverse().then_of(&world);
            let o = space.object_mut(id)?;
            o.parent = parent;
            set_local(o, &local);
        }
        "hide" | "show" => {
            let id = target(space)?;
            space.object_mut(id)?.visible = what == "show";
        }
        // Whether ink lines are drawn on it.
        "lines" => {
            let on = a.word(3).is_none_or(|w| w != "0" && w != "off");
            let id = target(space)?;
            space.object_mut(id)?.lines = on;
        }
        "lock" | "unlock" => {
            let id = target(space)?;
            space.object_mut(id)?.locked = what == "lock";
        }
        "dup" => {
            let id = target(space)?;
            let below: Vec<u32> =
                space.state.objects.keys().copied().filter(|&o| space.is_below(o, id)).collect();
            let mut map = std::collections::BTreeMap::new();
            for &old in &below {
                let mut o = space.object(old)?.clone();
                // The mesh is shared until one of the two is changed.
                o.name = space.free_name(&o.name);
                let new = space.add_object(o)?;
                map.insert(old, new);
            }
            for &new in map.values() {
                let o = space.object_mut(new)?;
                o.parent = map.get(&o.parent).copied().unwrap_or(o.parent);
                o.skin_to = map.get(&o.skin_to).copied().unwrap_or(o.skin_to);
            }
            let top = map[&id];
            let o = space.object_mut(top)?;
            let mut p = o.clone();
            place(&mut p, a)?;
            *o = p;
            space.state.sel = Selection { obj: top, ..Selection::default() };
        }
        "join" => {
            let first = object_ref(space, a.need(2, "the object")?)?;
            let back = space.world(first).inverse();
            let mut mesh = space.mesh_of(first)?.clone();
            let mut slots = vec![space.object(first)?.mat];
            slots.extend(&space.object(first)?.slots);
            for word in a.words.iter().skip(3) {
                let id = object_ref(space, word)?;
                if id == first {
                    continue;
                }
                let mut other = space.mesh_of(id)?.clone();
                let o = space.object(id)?;
                for slot in &mut other.fmat {
                    let material = o.material(*slot);
                    let at = slots.iter().position(|&s| s == material).unwrap_or_else(|| {
                        slots.push(material);
                        slots.len() - 1
                    });
                    *slot = at as u16;
                }
                mesh.append(&other, &back.then_of(&space.world(id)));
                space.remove_object(id)?;
            }
            mesh.check()?;
            *space.mesh_mut(first)? = mesh;
            let o = space.object_mut(first)?;
            o.mat = slots[0];
            o.slots = slots[1..].to_vec();
            space.state.sel = Selection { obj: first, ..Selection::default() };
        }
        "apply" => {
            // Bakes modifiers, turn and size into the mesh.
            let id = target(space)?;
            let eval = crate::eval::evaluated(space, id)?;
            let o = space.object(id)?;
            let xf = Xf::trs([0.0; 3], Quat::euler(o.rot), o.scl);
            let mut mesh = (*eval.mesh).clone();
            mesh.transform(&xf);
            let m = space.add_mesh(mesh);
            let o = space.object_mut(id)?;
            o.mesh = m;
            o.mat = eval.mats[0];
            o.slots = eval.mats[1..].to_vec();
            o.mods.clear();
            o.mods_off.clear();
            o.rot = [0.0; 3];
            o.scl = [1.0; 3];
            space.drop_unused_meshes();
            space.state.sel.clear();
        }
        "ground" => {
            // Stands the object on the ground, as it is posed, with what
            // hangs on it.
            let id = target(space)?;
            let world = space.world(id);
            let below: Vec<u32> = space
                .state
                .objects
                .iter()
                .filter(|&(&o, x)| x.mesh != 0 && (o == id || space.is_below(o, id)))
                .map(|(&o, _)| o)
                .collect();
            let mut low = f64::MAX;
            for o in below {
                low = crate::eval::posed(space, o)?.pos.iter().map(|p| p[1]).fold(low, f64::min);
            }
            if low < f64::MAX {
                let mut place = world;
                place.t[1] -= low;
                let parent = space.object(id)?.parent;
                let local = space.world(parent).inverse().then_of(&place);
                space.object_mut(id)?.pos = local.t;
            }
        }
        _ => return Err(format!("unknown: obj {what}")),
    }
    Ok(())
}

/// Position, turn and size from a transform (shear is lost).
pub fn set_local(o: &mut Object, xf: &Xf) {
    o.pos = xf.t;
    o.rot = xf.rotation().to_euler();
    let col = |j: usize| len([xf.m[0][j], xf.m[1][j], xf.m[2][j]]);
    o.scl = [col(0), col(1), col(2)];
    if xf.det() < 0.0 {
        o.scl[2] = -o.scl[2];
    }
}
