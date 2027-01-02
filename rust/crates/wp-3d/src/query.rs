//! Questions about a space, answered as JSON.

use crate::model::{Modifier, Space};
use serde_json::{Value, json};

fn object(space: &Space, id: u32) -> Value {
    let Ok(o) = space.object(id) else { return Value::Null };
    let mut v = json!({
        "id": id,
        "name": o.name,
        "parent": o.parent,
        "visible": o.visible,
        "locked": o.locked,
        "lines": o.lines,
        "pos": o.pos,
        "rot": o.rot,
        "scl": o.scl,
        "material": o.mat,
        "slots": o.slots,
        "modifiers": o.mods.iter().enumerate().map(|(i, m): (usize, &Modifier)| {
            json!({ "kind": m.name(), "on": !o.mods_off.contains(&i),
                    "settings": serde_json::to_value(m).unwrap_or_default() })
        }).collect::<Vec<_>>(),
        "type": if o.skel.is_some() { "figure" } else if o.mesh != 0 { "mesh" } else { "group" },
    });
    if let Ok(m) = crate::eval::modified(space, id) {
        v["points"] = json!(m.pos.len());
        v["faces"] = json!(m.faces());
        v["triangles"] = json!(m.triangle_count());
        let world = space.world(id);
        let corners = m.pos.iter().map(|&p| world.point(crate::math::f64s(p)));
        if let Some((lo, hi)) = crate::mesh::bounds(corners) {
            v["box"] = json!([lo, hi]);
        }
        v["shapes"] = json!(m.morphs.iter().map(|x| &x.name).collect::<Vec<_>>());
    }
    if let Some(s) = &o.skel {
        v["bones"] = json!(
            s.bones
                .iter()
                .enumerate()
                .map(|(i, b)| {
                    let pose = o.pose.get(&(i as u32)).copied().unwrap_or_default();
                    json!({ "name": b.name, "human": b.human, "parent": b.parent,
                            "pose": pose.rot.to_euler() })
                })
                .collect::<Vec<_>>()
        );
        v["expressions"] = json!(s.expressions.keys().collect::<Vec<_>>());
        v["expression_shapes"] = json!(s.expressions);
    }
    let weights = crate::rig::shape_weights(space, id);
    if !weights.is_empty() {
        v["weights"] = json!(weights);
    }
    if let Some(p) = &o.playing {
        v["playing"] = serde_json::to_value(p).unwrap_or_default();
    }
    if !o.clips.is_empty() {
        v["clips"] = json!(
            o.clips
                .iter()
                .map(|c| json!({ "name": c.name, "length": c.length }))
                .collect::<Vec<_>>()
        );
    }
    if !o.figure.is_empty() {
        v["figure"] = json!(o.figure);
    }
    v
}

fn outline(space: &Space) -> Value {
    let s = &space.state;
    json!({
        "objects": s.objects.keys().map(|&id| object(space, id)).collect::<Vec<_>>(),
        "materials": s.materials.iter().map(|(id, m)| {
            let mut v = serde_json::to_value(m).unwrap_or_default();
            v["id"] = json!(id);
            v
        }).collect::<Vec<_>>(),
        "lights": s.lights.iter().map(|(id, l)| {
            let mut v = serde_json::to_value(l).unwrap_or_default();
            v["id"] = json!(id);
            v
        }).collect::<Vec<_>>(),
        "pictures": space.pictures.iter()
            .map(|(id, p)| json!({ "id": id, "width": p.w, "height": p.h }))
            .collect::<Vec<_>>(),
        "camera": s.camera,
        "env": s.env,
        "selection": s.sel,
        "poses": s.poses.keys().collect::<Vec<_>>(),
    })
}

/// Where every bone of a figure is now, in the world, with its pose.
fn bones(space: &Space, id: u32) -> Value {
    let Ok(o) = space.object(id) else { return Value::Null };
    let Some(s) = &o.skel else { return json!({ "bones": [] }) };
    let world = space.world(id);
    let list: Vec<Value> = crate::rig::bone_world(space, id)
        .iter()
        .zip(&s.bones)
        .enumerate()
        .map(|(i, (place, b))| {
            let pose = o.pose.get(&(i as u32)).copied().unwrap_or_default();
            json!({ "name": b.name, "human": b.human, "parent": b.parent,
                    "head": world.point(place.t), "tail": world.point(place.point(b.tail)),
                    "pose": pose.rot.to_euler(), "move": pose.pos })
        })
        .collect();
    json!({ "id": id, "name": o.name, "bones": list })
}

/// `outline`, `bones <id or name>`, `object <id or name>`, `mesh <id or name>` or `selection`.
pub fn query(space: &Space, what: &str) -> Result<String, String> {
    let (word, rest) = what.split_once(' ').unwrap_or((what, ""));
    let v = match word {
        "outline" => outline(space),
        "bones" => bones(space, crate::ops::object_ref(space, rest)?),
        "object" => object(space, crate::ops::object_ref(space, rest)?),
        // Points and faces of the mesh as it is edited (without modifiers).
        "mesh" => {
            let id = crate::ops::object_ref(space, rest)?;
            let m = space.mesh_of(id)?;
            if m.corner.len() > 300_000 {
                return Err("the mesh is too large to list".into());
            }
            json!({
                "points": m.pos,
                "faces": (0..m.faces()).map(|f| m.verts_of(f)).collect::<Vec<_>>(),
            })
        }
        "selection" => serde_json::to_value(&space.state.sel).unwrap_or_default(),
        _ => return Err(format!("unknown question: {what}")),
    };
    Ok(v.to_string())
}
