//! What an object looks like after its modifiers, shapes and bones, kept from
//! one picture to the next.

use crate::math::*;
use crate::mesh::Mesh;
use crate::model::{Modifier, Space};
use std::collections::BTreeMap;
use std::sync::{Arc, Mutex};

const MAX_DEPTH: usize = 8;

/// A mesh with its modifiers applied. `fmat` indexes `mats`.
pub struct Evaluated {
    pub mesh: Arc<Mesh>,
    /// Material ids.
    pub mats: Vec<u32>,
}

/// What a modified mesh was made from.
/// The modifiers that are switched on.
fn on(o: &crate::model::Object) -> Vec<Modifier> {
    o.mods
        .iter()
        .enumerate()
        .filter(|(i, _)| !o.mods_off.contains(i))
        .map(|(_, m)| m.clone())
        .collect()
}

#[derive(Clone)]
struct Inputs {
    mesh: Arc<Mesh>,
    mats: Vec<u32>,
    mods: Vec<Modifier>,
    others: Vec<(Arc<Evaluated>, Xf)>,
}

impl Inputs {
    fn same(&self, o: &Inputs) -> bool {
        Arc::ptr_eq(&self.mesh, &o.mesh)
            && self.mats == o.mats
            && self.mods == o.mods
            && self.others.len() == o.others.len()
            && self.others.iter().zip(&o.others).all(|(a, b)| Arc::ptr_eq(&a.0, &b.0) && a.1 == b.1)
    }
}

/// Shared by all clones of a space: entries check their own inputs.
#[derive(Default)]
pub struct Cache {
    modified: Mutex<BTreeMap<u32, (Inputs, Arc<Evaluated>)>>,
    pub geometry: Mutex<BTreeMap<u32, crate::render::Cached>>,
    pub shadow: Mutex<Option<crate::render::KeptShadow>>,
}

pub fn modified(space: &Space, id: u32) -> Result<Arc<Mesh>, String> {
    Ok(evaluated(space, id)?.mesh.clone())
}

pub fn evaluated(space: &Space, id: u32) -> Result<Arc<Evaluated>, String> {
    at_depth(space, id, 0)
}

fn at_depth(space: &Space, id: u32, depth: usize) -> Result<Arc<Evaluated>, String> {
    if depth > MAX_DEPTH {
        return Err("shapes combine each other in a circle".into());
    }
    let o = space.object(id)?;
    let mesh = space.meshes.get(&o.mesh).ok_or(format!("object {id} has no mesh"))?;
    let mut mats = vec![o.mat];
    mats.extend(&o.slots);
    let mut others = Vec::new();
    for m in &on(o) {
        // A tool shape that is gone leaves the mesh as it is.
        if let Modifier::Boolean { with, .. } = *m
            && space.state.objects.contains_key(&with)
        {
            let other = at_depth(space, with, depth + 1)?;
            others.push((other, space.world(id).inverse().then_of(&space.world(with))));
        }
    }
    let inputs = Inputs { mesh: mesh.clone(), mats, mods: on(o), others };
    if let Ok(cache) = space.cache.modified.lock()
        && let Some((known, out)) = cache.get(&id)
        && known.same(&inputs)
    {
        return Ok(out.clone());
    }
    let mut mats = inputs.mats.clone();
    let mut result = inputs.mesh.clone();
    let mut next_other = inputs.others.iter();
    for modifier in &inputs.mods {
        if let Modifier::Boolean { op, with } = *modifier {
            if !space.state.objects.contains_key(&with) {
                continue;
            }
            let Some((other, xf)) = next_other.next() else { continue };
            let base = mats.len() as u16;
            // A tool shape that was given no colour cuts faces in the colour of
            // what it cuts.
            let usual = space.state.materials.keys().next().copied();
            let own = mats[0];
            mats.extend(other.mats.iter().map(|&m| if Some(m) == usual { own } else { m }));
            let mesh = crate::csg::boolean(&result, &other.mesh, xf, op, base)?;
            result = Arc::new(mesh);
        } else {
            let mesh = crate::modify::apply((*result).clone(), modifier)?;
            mesh.check()?;
            result = Arc::new(mesh);
        }
    }
    let out = Arc::new(Evaluated { mesh: result, mats });
    if let Ok(mut cache) = space.cache.modified.lock() {
        cache.retain(|k, _| space.state.objects.contains_key(k));
        cache.insert(id, (inputs, out.clone()));
    }
    Ok(out)
}

/// The mesh of an object as it stands in the world: modifiers, shapes, bones
/// and place applied.
pub struct Posed {
    pub eval: Arc<Evaluated>,
    /// World positions, one per point of the mesh.
    pub pos: Vec<V3>,
    pub world: Xf,
}

/// The transforms that move points weighted to each bone of the skeleton that
/// deforms object `id`, in the object's own space.
pub fn skin_matrices(space: &Space, id: u32) -> Option<Vec<Xf>> {
    let o = space.object(id).ok()?;
    let rig = space.state.objects.get(&o.skin_to)?;
    rig.skel.as_ref()?;
    let posed = crate::rig::bone_world(space, o.skin_to);
    let rest = crate::rig::rest_world(rig.skel.as_deref()?);
    // Into the skeleton's space and back.
    let into = space.world(o.skin_to).inverse().then_of(&space.world(id));
    let back = into.inverse();
    Some(
        posed
            .iter()
            .zip(&rest)
            .map(|(p, r)| back.then_of(&p.then_of(&r.inverse()).then_of(&into)))
            .collect(),
    )
}

pub fn posed(space: &Space, id: u32) -> Result<Posed, String> {
    let eval = evaluated(space, id)?;
    let mesh = &eval.mesh;
    let mut local: Vec<V3> = mesh.pos.iter().map(|&p| f64s(p)).collect();
    let weights = crate::rig::shape_weights(space, id);
    for m in &mesh.morphs {
        let w = weights.get(&m.name).copied().unwrap_or(0.0);
        if w != 0.0 {
            for &(v, d) in &m.deltas {
                local[v as usize] = add(local[v as usize], mul(f64s(d), w));
            }
        }
    }
    let world = space.world(id);
    let bones = (!mesh.skin.is_empty()).then(|| skin_matrices(space, id)).flatten();
    let place = |(i, p): (usize, &V3)| {
        let mut p = *p;
        if let Some(bones) = &bones {
            let mut sum = [0.0; 3];
            let mut total = 0.0;
            for &(b, w) in &mesh.skin[i] {
                if w > 0.0
                    && let Some(x) = bones.get(b as usize)
                {
                    sum = add(sum, mul(x.point(p), f64::from(w)));
                    total += f64::from(w);
                }
            }
            if total > 0.0 {
                p = mul(sum, 1.0 / total);
            }
        }
        world.point(p)
    };
    use rayon::prelude::*;
    let pos = local.par_iter().enumerate().with_min_len(4096).map(place).collect();
    Ok(Posed { eval, pos, world })
}

/// After loading: cuts parent chains that run in a circle and links to what is
/// not there, and brings numbers that index lists back into range.
pub fn check_references(s: &mut Space) {
    let ids: Vec<u32> = s.state.objects.keys().copied().collect();
    let highest = ids.iter().copied().chain(s.meshes.keys().copied()).max().unwrap_or(0);
    s.state.next = s.state.next.max(highest + 1);
    for id in ids {
        let exists = |p: u32| s.state.objects.contains_key(&p);
        let Some(o) = s.state.objects.get(&id) else { continue };
        let lost_parent = o.parent != 0 && !exists(o.parent);
        let circle = s.is_below(o.parent, id) && o.parent != 0;
        let lost_rig = o.skin_to != 0 && !exists(o.skin_to);
        // Points that follow bones which are not there do not move.
        if let Ok(o) = s.object_mut(id) {
            if lost_parent || circle {
                o.parent = 0;
            }
            if lost_rig {
                o.skin_to = 0;
            }
        }
    }
    if !s.state.objects.contains_key(&s.state.sel.obj) {
        s.state.sel = Default::default();
    }
}
