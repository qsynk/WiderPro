//! The scene: objects, meshes, materials, lights, camera. Every part is shared
//! and copied when written, so a clone of the whole space costs little.

use crate::math::*;
use crate::mesh::Mesh;
use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet};
use std::sync::Arc;
use std::sync::atomic::{AtomicU64, Ordering};

pub const MAX_OBJECTS: usize = 10_000;

/// A colour as 0xRRGGBB.
pub type Rgb = u32;

#[derive(Clone, Copy, Debug, Default, PartialEq, Serialize, Deserialize)]
pub enum ShadeMode {
    /// Light and shadow in steps, as drawn.
    #[default]
    Toon,
    /// The base colour alone.
    Flat,
    /// Soft light.
    Smooth,
    /// Drawn metal: a bright band of sky, a dark one of the horizon, a glint.
    Metal,
    /// Drawn glass: seen through, brighter at the rim, with two streaks.
    Glass,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Material {
    pub name: String,
    pub color: Rgb,
    pub alpha: f64,
    /// Colour of the shaded side; none: made from `color`.
    pub shade: Option<Rgb>,
    pub mode: ShadeMode,
    /// Tones from shade to light, 1 to 4 steps.
    pub steps: u8,
    /// How soft the border between tones is, 0 to 1.
    pub soft: f64,
    /// Where the shade begins: -1 (hardly any) to 1 (nearly all).
    pub bias: f64,
    /// Whether ink lines are drawn on it.
    pub line: bool,
    /// A picture as its texture; 0: none.
    pub picture: u32,
    pub two_sided: bool,
    /// Shines with its own colour: no shade, no shadow.
    pub emit: bool,
}

impl Default for Material {
    fn default() -> Self {
        Material {
            name: "Material".into(),
            color: 0xd9d6d0,
            alpha: 1.0,
            shade: None,
            mode: ShadeMode::Toon,
            steps: 2,
            soft: 0.04,
            bias: 0.0,
            line: true,
            picture: 0,
            two_sided: true,
            emit: false,
        }
    }
}

#[derive(Clone, Debug, PartialEq)]
pub struct Picture {
    pub w: u32,
    pub h: u32,
    /// 0xAARRGGBB, colours already multiplied by alpha.
    pub px: Vec<u32>,
}

pub const MAX_PICTURE_SIDE: u32 = 8192;

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Light {
    pub name: String,
    pub sun: bool,
    /// Sun: the direction it comes from, degrees about Y and above the ground.
    pub az: f64,
    pub el: f64,
    /// Point light: where it is and how far it reaches.
    pub pos: V3,
    pub range: f64,
    pub color: Rgb,
    pub strength: f64,
    pub shadow: bool,
    /// A lamp aimed at `aim`: the whole angle of its cone in degrees; 0: none.
    pub cone: f64,
    pub aim: V3,
    /// The glow of a window: width and height in metres of a lit rectangle at
    /// `pos` that faces `az`, `el`; 0: none.
    pub window: V2,
    /// The objects it lights; empty: all. Not for the sun.
    pub only: Vec<u32>,
    /// The colour of the side turned away from it.
    pub dark: Option<Rgb>,
}

impl Default for Light {
    fn default() -> Self {
        Light {
            name: "Sun".into(),
            sun: true,
            az: 35.0,
            el: 45.0,
            pos: [0.0, 2.5, 0.0],
            range: 10.0,
            color: 0xffffff,
            strength: 1.0,
            shadow: true,
            cone: 0.0,
            aim: [0.0; 3],
            window: [0.0; 2],
            only: Vec::new(),
            dark: None,
        }
    }
}

impl Light {
    /// The direction towards a sun.
    pub fn towards(&self) -> V3 {
        let (a, e) = (rad(self.az), rad(self.el));
        [sin(a) * cos(e), sin(e), cos(a) * cos(e)]
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Camera {
    pub eye: V3,
    pub target: V3,
    pub roll: f64,
    /// Focal length in mm on a frame 24 mm high.
    pub lens: f64,
    /// Above 0: no perspective, this many metres from top to bottom.
    pub ortho: f64,
    /// Moves the picture without turning the camera, in frame heights: upright
    /// lines stay upright.
    pub shift: V2,
    /// Keeps the camera level and reaches the target by shifting.
    pub upright: bool,
}

impl Default for Camera {
    fn default() -> Self {
        Camera {
            eye: [3.2, 2.4, 4.5],
            target: [0.0, 0.5, 0.0],
            roll: 0.0,
            lens: 45.0,
            ortho: 0.0,
            shift: [0.0, 0.0],
            upright: false,
        }
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct LineStyle {
    pub on: bool,
    /// Pixels of the page.
    pub width: f64,
    pub color: Rgb,
    /// Edges sharper than this many degrees are drawn.
    pub crease: f64,
    pub silhouette: bool,
    pub creases: bool,
    pub border: bool,
    pub intersect: bool,
    pub material: bool,
    /// 0: the same width everywhere; 1: in proportion to nearness.
    pub thin: f64,
    /// Wobble in pixels.
    pub jitter: f64,
    /// 0 to 1: how much of the lines is left out in short breaks.
    pub breaks: f64,
    /// Edges behind something are drawn too, dashed.
    pub hidden: bool,
}

impl Default for LineStyle {
    fn default() -> Self {
        LineStyle {
            on: true,
            width: 2.0,
            color: 0x1c1a22,
            crease: 40.0,
            silhouette: true,
            creases: true,
            border: true,
            intersect: true,
            material: true,
            thin: 0.35,
            jitter: 0.0,
            breaks: 0.0,
            hidden: false,
        }
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Env {
    /// Sky behind everything; without it the background is transparent.
    pub sky: bool,
    pub sky_top: Rgb,
    pub sky_low: Rgb,
    /// A grid on the ground, for working.
    pub grid: bool,
    /// Draws shadows onto an unseen ground at height 0.
    pub ground_shadow: bool,
    pub ambient: f64,
    pub shadow: bool,
    pub shadow_soft: f64,
    pub shadow_strength: f64,
    pub ao: bool,
    pub ao_strength: f64,
    /// Metres.
    pub ao_radius: f64,
    /// A line of light where a surface turns away from the eye: how strong
    /// (0: none), how wide (0 to 1) and its colour.
    pub rim: f64,
    pub rim_width: f64,
    pub rim_color: Rgb,
    /// The sun or the moon in the sky, where the sun's light comes from: its
    /// radius in degrees (0: none), colour, and whether it is a crescent.
    pub disc: f64,
    pub disc_color: Rgb,
    pub moon: bool,
    pub line: LineStyle,
}

impl Default for Env {
    fn default() -> Self {
        Env {
            sky: false,
            sky_top: 0x7fb2e8,
            sky_low: 0xe8f1fa,
            grid: false,
            ground_shadow: false,
            ambient: 0.35,
            shadow: true,
            shadow_soft: 0.25,
            shadow_strength: 1.0,
            ao: false,
            ao_strength: 0.6,
            ao_radius: 0.3,
            rim: 0.0,
            rim_width: 0.35,
            rim_color: 0xfff4d6,
            disc: 0.0,
            disc_color: 0xfff2c0,
            moon: false,
            line: LineStyle::default(),
        }
    }
}

/// A change to a mesh that can still be altered or taken away.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub enum Modifier {
    Mirror {
        axis: usize,
        merge: f64,
    },
    Array {
        count: u32,
        offset: V3,
    },
    Circle {
        count: u32,
        axis: usize,
        radius: f64,
    },
    Solidify {
        thickness: f64,
    },
    Bevel {
        width: f64,
        segments: u32,
        angle: f64,
    },
    Subdivide {
        levels: u32,
        simple: bool,
    },
    /// 0 union, 1 difference, 2 intersection with another object.
    Boolean {
        op: u8,
        with: u32,
    },
    Screw {
        axis: usize,
        angle: f64,
        steps: u32,
        height: f64,
    },
    Decimate {
        ratio: f64,
    },
    Bend {
        axis: usize,
        angle: f64,
    },
    Twist {
        axis: usize,
        angle: f64,
    },
    Taper {
        axis: usize,
        factor: f64,
    },
}

impl Modifier {
    pub fn name(&self) -> &'static str {
        use Modifier::*;
        match self {
            Mirror { .. } => "mir",
            Array { .. } => "arr",
            Circle { .. } => "circle",
            Solidify { .. } => "sol",
            Bevel { .. } => "bev",
            Subdivide { .. } => "sub",
            Boolean { .. } => "bool",
            Screw { .. } => "screw",
            Decimate { .. } => "dec",
            Bend { .. } => "bend",
            Twist { .. } => "twist",
            Taper { .. } => "taper",
        }
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Bone {
    pub name: String,
    /// Index of the parent; -1 for a root. Parents come before children.
    pub parent: i32,
    /// Rest position and turn, relative to the parent.
    pub pos: V3,
    pub rot: Quat,
    pub scl: V3,
    /// The part of a person it is ("hips", "leftUpperArm" ...), or empty.
    pub human: String,
    /// Least and greatest degrees about x, y, z.
    pub limit: Option<[V2; 3]>,
    /// Where the bone ends, in its own space (for drawing and picking).
    pub tail: V3,
}

impl Default for Bone {
    fn default() -> Self {
        Bone {
            name: "Bone".into(),
            parent: -1,
            pos: [0.0; 3],
            rot: Quat::ID,
            scl: [1.0; 3],
            human: String::new(),
            limit: None,
            tail: [0.0, 0.1, 0.0],
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
pub struct BonePose {
    /// Turn after the rest turn, in the bone's rest space.
    pub rot: Quat,
    /// Movement in the parent's space.
    pub pos: V3,
}

impl Default for BonePose {
    fn default() -> Self {
        BonePose { rot: Quat::ID, pos: [0.0; 3] }
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub enum Channel {
    Turn,
    Move,
    Size,
    /// The weights of shapes, by name.
    Shape(Vec<String>),
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Track {
    /// A bone, or none for the object itself.
    pub bone: Option<u32>,
    pub channel: Channel,
    pub times: Vec<f32>,
    /// 4 numbers per time for turns, 3 for moves and sizes, one per shape.
    /// Turns and moves are the bone's whole local value, as in the file.
    pub values: Vec<f32>,
}

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct Clip {
    pub name: String,
    pub length: f64,
    pub tracks: Vec<Track>,
}

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Skeleton {
    pub bones: Vec<Bone>,
    /// Named faces: shape name and weight, per expression.
    pub expressions: BTreeMap<String, Vec<(String, f64)>>,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Playing {
    pub name: String,
    pub time: f64,
    /// A second clip mixed in: name, time, weight.
    pub mix: Option<(String, f64, f64)>,
    /// Set when the clip runs with the timeline: `time` then follows the frame.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub run: Option<Run>,
}

/// How a clip runs on the timeline.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
pub struct Run {
    /// The frame it begins at.
    pub start: f64,
    pub speed: f64,
    pub looping: bool,
    /// The part of the clip that is played, seconds.
    pub from: f64,
    pub to: f64,
    /// Frames each picture is held for: 1, 2 or 3.
    pub step: u32,
    pub fps: f64,
}

impl Run {
    /// The moment of the clip that is shown at `frame`.
    pub fn time(&self, frame: f64) -> f64 {
        let step = f64::from(self.step.max(1));
        let held = ((frame - self.start) / step + 1e-6).floor().max(0.0) * step;
        let t = held / self.fps.max(1.0) * self.speed;
        let length = (self.to - self.from).max(0.0);
        if length <= 0.0 {
            return self.from;
        }
        // A loop comes back to the start; the end itself is not shown twice.
        let t = if self.looping { t - (t / length + 1e-9).floor() * length } else { t.min(length) };
        self.from + t.max(0.0)
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Object {
    pub name: String,
    pub parent: u32,
    pub pos: V3,
    /// Degrees about X, then Y, then Z.
    pub rot: V3,
    pub scl: V3,
    pub mesh: u32,
    /// The material of faces whose slot is not listed in `slots`.
    pub mat: u32,
    /// Material ids for the face slots 1.. of the mesh.
    pub slots: Vec<u32>,
    pub visible: bool,
    pub locked: bool,
    pub lines: bool,
    pub shadow: bool,
    pub mods: Vec<Modifier>,
    /// Places in `mods` of those switched off.
    pub mods_off: BTreeSet<usize>,
    pub skel: Option<Arc<Skeleton>>,
    pub clips: Arc<Vec<Clip>>,
    pub pose: BTreeMap<u32, BonePose>,
    /// The object whose bones move this mesh; 0: none.
    pub skin_to: u32,
    pub shapes: BTreeMap<String, f64>,
    pub playing: Option<Playing>,
    /// What a ready-made figure was made with, to make it again.
    pub figure: BTreeMap<String, f64>,
}

impl Default for Object {
    fn default() -> Self {
        Object {
            name: "Object".into(),
            parent: 0,
            pos: [0.0; 3],
            rot: [0.0; 3],
            scl: [1.0; 3],
            mesh: 0,
            mat: 0,
            slots: Vec::new(),
            visible: true,
            locked: false,
            lines: true,
            shadow: true,
            mods: Vec::new(),
            mods_off: BTreeSet::new(),
            skel: None,
            clips: Arc::default(),
            pose: BTreeMap::new(),
            skin_to: 0,
            shapes: BTreeMap::new(),
            playing: None,
            figure: BTreeMap::new(),
        }
    }
}

impl Object {
    pub fn local(&self) -> Xf {
        Xf::trs(self.pos, Quat::euler(self.rot), self.scl)
    }
    /// The material id of a face slot.
    pub fn material(&self, slot: u16) -> u32 {
        match slot {
            0 => self.mat,
            n => self.slots.get(n as usize - 1).copied().unwrap_or(self.mat),
        }
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub enum SelMode {
    #[default]
    Face,
    Edge,
    Vert,
}

/// The current object and the chosen parts of its mesh.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Selection {
    pub obj: u32,
    pub mode: SelMode,
    /// Faces or points.
    pub items: BTreeSet<u32>,
    pub edges: BTreeSet<(u32, u32)>,
}

impl Selection {
    pub fn clear(&mut self) {
        self.items.clear();
        self.edges.clear();
    }
}

/// Everything but the meshes and pictures.
#[derive(Clone, Debug, Default, Serialize, Deserialize)]
#[serde(default)]
pub struct State {
    pub objects: BTreeMap<u32, Arc<Object>>,
    pub materials: BTreeMap<u32, Material>,
    pub lights: BTreeMap<u32, Light>,
    pub camera: Camera,
    pub env: Env,
    pub sel: Selection,
    /// Saved poses of a whole skeleton, by name: (bone name, pose).
    pub poses: BTreeMap<String, Vec<(String, BonePose)>>,
    pub next: u32,
}

fn fresh_revision() -> u64 {
    static NEXT: AtomicU64 = AtomicU64::new(1);
    NEXT.fetch_add(1, Ordering::Relaxed)
}

/// A whole 3D scene.
#[derive(Clone)]
pub struct Space {
    pub state: State,
    pub meshes: BTreeMap<u32, Arc<Mesh>>,
    pub pictures: BTreeMap<u32, Arc<Picture>>,
    /// Different after every change, also across clones.
    pub revision: u64,
    pub cache: Arc<crate::eval::Cache>,
}

impl Default for Space {
    fn default() -> Self {
        let mut s = Space {
            state: State { next: 1, ..State::default() },
            meshes: BTreeMap::new(),
            pictures: BTreeMap::new(),
            revision: fresh_revision(),
            cache: Arc::default(),
        };
        let m = s.new_id();
        s.state.materials.insert(m, Material::default());
        let l = s.new_id();
        s.state.lights.insert(l, Light::default());
        s
    }
}

impl Space {
    pub fn new() -> Space {
        Space::default()
    }
    pub fn touch(&mut self) {
        self.revision = fresh_revision();
    }
    pub fn new_id(&mut self) -> u32 {
        let id = self.state.next.max(1);
        self.state.next = id + 1;
        id
    }
    pub fn object(&self, id: u32) -> Result<&Object, String> {
        self.state.objects.get(&id).map(Arc::as_ref).ok_or(format!("there is no object {id}"))
    }
    pub fn object_mut(&mut self, id: u32) -> Result<&mut Object, String> {
        self.state.objects.get_mut(&id).map(Arc::make_mut).ok_or(format!("there is no object {id}"))
    }
    pub fn mesh_of(&self, obj: u32) -> Result<&Mesh, String> {
        let m = self.object(obj)?.mesh;
        self.meshes.get(&m).map(Arc::as_ref).ok_or(format!("object {obj} has no mesh"))
    }
    pub fn mesh_mut(&mut self, obj: u32) -> Result<&mut Mesh, String> {
        let m = self.object(obj)?.mesh;
        self.meshes.get_mut(&m).map(Arc::make_mut).ok_or(format!("object {obj} has no mesh"))
    }
    pub fn add_mesh(&mut self, mesh: Mesh) -> u32 {
        let id = self.new_id();
        self.meshes.insert(id, Arc::new(mesh));
        id
    }
    pub fn add_object(&mut self, o: Object) -> Result<u32, String> {
        if self.state.objects.len() >= MAX_OBJECTS {
            return Err("too many objects".into());
        }
        let id = self.new_id();
        self.state.objects.insert(id, Arc::new(o));
        Ok(id)
    }
    /// A name like `name`, `name 2` ... that no object has.
    pub fn free_name(&self, name: &str) -> String {
        let taken = |n: &str| self.state.objects.values().any(|o| o.name == n);
        if !taken(name) {
            return name.into();
        }
        (2..).map(|i| format!("{name} {i}")).find(|n| !taken(n)).unwrap_or_else(|| name.into())
    }
    /// The object's place in the world. A broken parent chain ends.
    pub fn world(&self, id: u32) -> Xf {
        let mut xf = Xf::ID;
        let mut at = id;
        for _ in 0..64 {
            let Some(o) = self.state.objects.get(&at) else { break };
            xf = o.local().then_of(&xf);
            at = o.parent;
        }
        xf
    }
    pub fn is_below(&self, id: u32, above: u32) -> bool {
        let mut at = id;
        for _ in 0..64 {
            if at == above {
                return true;
            }
            match self.state.objects.get(&at) {
                Some(o) => at = o.parent,
                None => return false,
            }
        }
        true
    }
    pub fn shown(&self, id: u32) -> bool {
        let mut at = id;
        for _ in 0..64 {
            match self.state.objects.get(&at) {
                Some(o) if !o.visible => return false,
                Some(o) => at = o.parent,
                None => return true,
            }
        }
        true
    }
    /// Removes an object and what hangs on it, and meshes nobody uses.
    pub fn remove_object(&mut self, id: u32) -> Result<(), String> {
        self.object(id)?;
        let gone: Vec<u32> =
            self.state.objects.keys().copied().filter(|&o| self.is_below(o, id)).collect();
        for g in &gone {
            self.state.objects.remove(g);
        }
        if gone.contains(&self.state.sel.obj) {
            self.state.sel = Selection::default();
        }
        self.drop_unused_meshes();
        Ok(())
    }
    pub fn drop_unused_meshes(&mut self) {
        let used: BTreeSet<u32> = self.state.objects.values().map(|o| o.mesh).collect();
        self.meshes.retain(|k, _| used.contains(k));
    }
}
