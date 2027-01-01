//! One number for the whole scene, the same on every system.

use crate::model::Space;

pub struct Fnv(pub u64);

impl Default for Fnv {
    fn default() -> Self {
        Fnv(0xcbf2_9ce4_8422_2325)
    }
}

impl Fnv {
    pub fn bytes(&mut self, b: &[u8]) {
        for &x in b {
            self.0 = (self.0 ^ u64::from(x)).wrapping_mul(0x100_0000_01b3);
        }
    }
    pub fn u32(&mut self, v: u32) {
        self.bytes(&v.to_le_bytes());
    }
}

impl Space {
    /// Covers meshes, pictures and every setting.
    pub fn hash(&self) -> u64 {
        let mut h = Fnv::default();
        for (id, m) in &self.meshes {
            h.u32(*id);
            h.bytes(&crate::save::mesh_bytes(m));
        }
        for (id, p) in &self.pictures {
            h.u32(*id);
            h.u32(p.w);
            h.u32(p.h);
            for px in &p.px {
                h.u32(*px);
            }
        }
        h.bytes(&crate::save::state_json(self));
        h.0
    }
}
