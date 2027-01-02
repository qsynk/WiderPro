//! Ink lines: which edges to draw, which parts of them are seen, and the
//! paths they make.

use super::{Item, Lens};
use crate::math::*;
use crate::model::Space;
use rayon::prelude::*;
use std::collections::BTreeMap;

pub const SILHOUETTE: u8 = 0;
pub const CREASE: u8 = 1;
pub const OPEN: u8 = 2;
pub const INTERSECTION: u8 = 3;
pub const MATERIAL_EDGE: u8 = 4;

/// A visible stroke on the picture.
#[derive(Clone, Debug, PartialEq)]
pub struct Line {
    pub points: Vec<[f32; 2]>,
    /// Width in pixels at each point.
    pub widths: Vec<f32>,
    pub kind: u8,
    pub object: u32,
}

#[derive(Clone, Copy)]
struct Segment {
    a: V3,
    b: V3,
    kind: u8,
    object: u32,
}

fn edges_of(space: &Space, item: &Item, lens: &Lens, out: &mut Vec<Segment>) {
    let style = &space.state.env.line;
    let geo = &item.geo;
    let sharp = cos(rad(style.crease)) as f32;
    let front = |f: u32| {
        let (n, p) = geo.faces[f as usize];
        let to = if lens.ortho { mul(lens.ahead, -1.0) } else { sub(lens.eye, f64s(p)) };
        dot(f64s(n), to) > 0.0
    };
    let found: Vec<Segment> = geo
        .edges
        .par_iter()
        .with_min_len(4096)
        .filter_map(|e| {
            let (ff, gf) = (front(e.f[0]), front(e.f[1]));
            let border = e.flags & super::geo::BORDER != 0;
            // Nothing of a closed shape is seen from behind (but it is drawn
            // when hidden lines are).
            if geo.closed && !ff && !gf && !style.hidden {
                return None;
            }
            let kind = if border {
                style.border.then_some(OPEN)
            } else if ff != gf && style.silhouette {
                Some(SILHOUETTE)
            } else if e.flags & super::geo::MATERIAL != 0 && style.material {
                Some(MATERIAL_EDGE)
            } else if style.creases && (e.flags & super::geo::MARKED != 0 || e.bend < sharp) {
                Some(CREASE)
            } else {
                None
            }?;
            Some(Segment {
                a: f64s(geo.pos[e.v[0] as usize]),
                b: f64s(geo.pos[e.v[1] as usize]),
                kind,
                object: item.object,
            })
        })
        .collect();
    out.extend(found);
}

/// The segment where two triangles cross, if they do.
fn crossing(p: [V3; 3], q: [V3; 3]) -> Option<(V3, V3)> {
    let normal = |t: [V3; 3]| norm(cross(sub(t[1], t[0]), sub(t[2], t[0])));
    let (np, nq) = (normal(p), normal(q));
    let dir = cross(np, nq);
    if len(dir) < 1e-6 {
        return None;
    }
    // Where each triangle meets the plane of the other.
    let cut = |t: [V3; 3], n: V3, on: V3| -> Option<[V3; 2]> {
        let d = t.map(|v| dot(sub(v, on), n));
        let mut pts = Vec::with_capacity(2);
        for i in 0..3 {
            let j = (i + 1) % 3;
            if (d[i] > 1e-7 && d[j] <= 1e-7) || (d[i] <= 1e-7 && d[j] > 1e-7) {
                pts.push(lerp(t[i], t[j], d[i] / (d[i] - d[j])));
            }
        }
        (pts.len() == 2).then(|| [pts[0], pts[1]])
    };
    let a = cut(p, nq, q[0])?;
    let b = cut(q, np, p[0])?;
    let u = norm(dir);
    let along = |v: V3| dot(v, u);
    let sorted = |s: [V3; 2]| if along(s[0]) <= along(s[1]) { s } else { [s[1], s[0]] };
    let (a, b) = (sorted(a), sorted(b));
    let lo = if along(a[0]) >= along(b[0]) { a[0] } else { b[0] };
    let hi = if along(a[1]) <= along(b[1]) { a[1] } else { b[1] };
    (along(hi) - along(lo) > 1e-6).then_some((lo, hi))
}

const MAX_CROSS_TESTS: usize = 3_000_000;

/// Where objects pass through each other.
fn intersections(items: &[Item], out: &mut Vec<Segment>) {
    let mut budget = MAX_CROSS_TESTS;
    for (i, a) in items.iter().enumerate() {
        for b in items.iter().skip(i + 1) {
            if !a.lines || !b.lines {
                continue;
            }
            let lo: V3 = std::array::from_fn(|k| a.geo.bounds.0[k].max(b.geo.bounds.0[k]));
            let hi: V3 = std::array::from_fn(|k| a.geo.bounds.1[k].min(b.geo.bounds.1[k]));
            if (0..3).any(|k| lo[k] > hi[k] + 1e-6) {
                continue;
            }
            // Only triangles in the box both share, sorted along x.
            let within = |item: &Item| {
                let mut list: Vec<(f64, f64, [V3; 3])> = item
                    .geo
                    .tris
                    .iter()
                    .filter_map(|t| {
                        let v = t.v.map(|i| f64s(item.geo.pos[i as usize]));
                        let (l, h) = crate::mesh::bounds(v.into_iter())?;
                        (0..3)
                            .all(|k| l[k] <= hi[k] + 1e-6 && h[k] >= lo[k] - 1e-6)
                            .then_some((l[0], h[0], v))
                    })
                    .collect();
                list.sort_by(|a, b| a.0.total_cmp(&b.0));
                list
            };
            let (left, right) = (within(a), within(b));
            let widest = right.iter().map(|t| t.1 - t.0).fold(0.0, f64::max);
            for (l, h, p) in &left {
                let from = right.partition_point(|t| t.0 < l - widest - 1e-6);
                for (ql, qh, q) in &right[from..] {
                    if *ql > *h + 1e-6 {
                        break;
                    }
                    if *qh < *l - 1e-6 {
                        continue;
                    }
                    if budget == 0 {
                        return;
                    }
                    budget -= 1;
                    if let Some((x, y)) = crossing(*p, *q) {
                        out.push(Segment { a: x, b: y, kind: INTERSECTION, object: a.object });
                    }
                }
            }
        }
    }
}

/// The visible runs of a segment on the screen, with distances. With `hidden`
/// also the rest of it.
type Runs = Vec<[(V2, f64); 2]>;

fn visible(s: &Segment, lens: &Lens, far: &[f32], hidden: bool) -> (Runs, Runs) {
    let (mut a, mut b) = (lens.view(s.a), lens.view(s.b));
    if a[2] < lens.near && b[2] < lens.near {
        return (Vec::new(), Vec::new());
    }
    if a[2] < lens.near {
        a = lerp(a, b, (lens.near - a[2]) / (b[2] - a[2]));
    }
    if b[2] < lens.near {
        b = lerp(b, a, (lens.near - b[2]) / (a[2] - b[2]));
    }
    let (p, q) = (lens.screen(a), lens.screen(b));
    let (w, h) = (lens.width as f64, lens.height as f64);
    // The part inside the picture (with a margin).
    let (mut t0, mut t1) = (0.0f64, 1.0f64);
    for (from, to, limit) in [(p[0], q[0], w), (p[1], q[1], h)] {
        let d = to - from;
        if d.abs() < 1e-12 {
            if from < -8.0 || from > limit + 8.0 {
                return (Vec::new(), Vec::new());
            }
        } else {
            let (u, v) = ((-8.0 - from) / d, (limit + 8.0 - from) / d);
            t0 = t0.max(u.min(v));
            t1 = t1.min(u.max(v));
        }
    }
    if t0 >= t1 {
        return (Vec::new(), Vec::new());
    }
    let length = (q[0] - p[0]).hypot(q[1] - p[1]) * (t1 - t0);
    let steps = ((length / 1.5).ceil() as usize).clamp(1, 20_000);
    // Along the screen, 1/distance changes evenly.
    let at = |t: f64| {
        let point = [p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t];
        let d = if lens.ortho {
            a[2] + (b[2] - a[2]) * t
        } else {
            1.0 / (1.0 / a[2] + (1.0 / b[2] - 1.0 / a[2]) * t)
        };
        (point, d)
    };
    let seen = |t: f64| {
        let (pt, d) = at(t);
        let (x, y) = (pt[0].floor() as i64, pt[1].floor() as i64);
        // Seen if nothing nearer covers all of the neighbourhood.
        let mut open = f64::NEG_INFINITY;
        for dy in -1..=1 {
            for dx in -1..=1 {
                let (x, y) = (x + dx, y + dy);
                if x >= 0 && y >= 0 && x < lens.width as i64 && y < lens.height as i64 {
                    open = open.max(f64::from(far[y as usize * lens.width + x as usize]));
                }
            }
        }
        d <= open * 1.004 + 0.004
    };
    let mut runs = Vec::new();
    let mut start: Option<f64> = None;
    let mut last = t0;
    for i in 0..=steps {
        let t = t0 + (t1 - t0) * i as f64 / steps as f64;
        if seen(t) {
            start.get_or_insert(t);
            last = t;
        } else if let Some(s) = start.take()
            && last > s
        {
            runs.push([at(s), at(last)]);
        }
    }
    if let Some(s) = start
        && last > s
    {
        runs.push([at(s), at(last)]);
    }
    let mut behind = Vec::new();
    if hidden {
        // Dashes of a fixed length on the picture, where it is not seen.
        let (dash, gap) = (7.0, 5.0);
        let pieces = ((length / 2.0).ceil() as usize).clamp(1, 10_000);
        let along = |t: f64| (t - t0) / (t1 - t0) * length;
        let mut open: Option<f64> = None;
        for i in 0..=pieces {
            let t = t0 + (t1 - t0) * i as f64 / pieces as f64;
            if along(t) % (dash + gap) < dash && !seen(t) {
                open.get_or_insert(t);
                last = t;
            } else if let Some(s) = open.take()
                && last > s
            {
                behind.push([at(s), at(last)]);
            }
        }
        if let Some(s) = open
            && last > s
        {
            behind.push([at(s), at(last)]);
        }
    }
    (runs, behind)
}

/// A small fixed noise for wobble and breaks.
fn noise(x: f64, seed: u64) -> f64 {
    let i = x.floor();
    let f = x - i;
    let at = |i: i64| {
        let mut h = (i as u64).wrapping_mul(0x9e37_79b9_7f4a_7c15) ^ seed;
        h = (h ^ (h >> 31)).wrapping_mul(0xbf58_476d_1ce4_e5b9);
        h ^= h >> 29;
        (h >> 11) as f64 / (1u64 << 53) as f64
    };
    let (a, b) = (at(i as i64), at(i as i64 + 1));
    a + (b - a) * f * f * (3.0 - 2.0 * f)
}

/// A path and the widths along it.
type Run = (Vec<[f32; 2]>, Vec<f32>);

/// Joins runs that meet end to end into longer paths.
fn chain(runs: Vec<Run>) -> Vec<Run> {
    let key = |p: [f32; 2]| ((p[0] * 2.0).round() as i32, (p[1] * 2.0).round() as i32);
    let mut ends: BTreeMap<(i32, i32), Vec<usize>> = BTreeMap::new();
    for (i, r) in runs.iter().enumerate() {
        ends.entry(key(r.0[0])).or_default().push(i);
        ends.entry(key(r.0[r.0.len() - 1])).or_default().push(i);
    }
    let mut used = vec![false; runs.len()];
    let mut out = Vec::new();
    for start in 0..runs.len() {
        if used[start] {
            continue;
        }
        used[start] = true;
        let (mut points, mut widths) = runs[start].clone();
        // Forwards, then the same from the other end.
        for _ in 0..2 {
            loop {
                let tip = points[points.len() - 1];
                let Some(next) =
                    ends.get(&key(tip)).and_then(|l| l.iter().copied().find(|&i| !used[i]))
                else {
                    break;
                };
                used[next] = true;
                let (mut p, mut w) = runs[next].clone();
                if key(p[0]) != key(tip) {
                    p.reverse();
                    w.reverse();
                }
                points.extend(p.into_iter().skip(1));
                widths.extend(w.into_iter().skip(1));
            }
            points.reverse();
            widths.reverse();
        }
        out.push((points, widths));
    }
    out
}

/// Wobbles a path and leaves short breaks in it.
fn roughen(line: Line, jitter: f64, breaks: f64, out: &mut Vec<Line>) {
    let seed = u64::from(line.object) << 8 | u64::from(line.kind);
    let mut fine: Vec<([f32; 2], f32)> = Vec::new();
    for i in 0..line.points.len() - 1 {
        let (a, b) = (line.points[i], line.points[i + 1]);
        let l = (b[0] - a[0]).hypot(b[1] - a[1]);
        let n = (l / 4.0).ceil().max(1.0) as usize;
        for k in 0..n {
            let t = k as f32 / n as f32;
            let w = line.widths[i] + (line.widths[i + 1] - line.widths[i]) * t;
            fine.push(([a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t], w));
        }
    }
    fine.push((line.points[line.points.len() - 1], line.widths[line.widths.len() - 1]));
    let mut part = Line { points: Vec::new(), widths: Vec::new(), ..line };
    for (p, w) in fine {
        // From the place on the picture, so that the same edge wobbles alike.
        let (x, y) = (f64::from(p[0]), f64::from(p[1]));
        let gap = breaks > 0.0 && noise((x + y * 1.7) / 14.0, seed ^ 77) < breaks * 0.6;
        if gap {
            if part.points.len() > 1 {
                out.push(part.clone());
            }
            part.points.clear();
            part.widths.clear();
            continue;
        }
        let dx = (noise(x / 23.0 + y / 31.0, seed) - 0.5) * 2.0 * jitter;
        let dy = (noise(y / 23.0 - x / 37.0, seed ^ 5) - 0.5) * 2.0 * jitter;
        part.points.push([p[0] + dx as f32, p[1] + dy as f32]);
        part.widths.push(w);
    }
    if part.points.len() > 1 {
        out.push(part);
    }
}

/// All visible lines. `far`: per pixel the farthest distance seen there.
pub fn find(space: &Space, items: &[Item], lens: &Lens, far: &[f32], scale: f64) -> Vec<Line> {
    let style = &space.state.env.line;
    let mut segments = Vec::new();
    for item in items.iter().filter(|i| i.lines) {
        let object_lines = item
            .geo
            .tris
            .first()
            .is_none_or(|t| space.state.materials.get(&t.mat).is_none_or(|m| m.line));
        if object_lines {
            edges_of(space, item, lens, &mut segments);
        }
    }
    if style.intersect {
        intersections(items, &mut segments);
    }
    let runs: Vec<(Runs, Runs)> = segments
        .par_iter()
        .with_min_len(256)
        .map(|s| visible(s, lens, far, style.hidden))
        .collect();
    // Grouped by object and kind, so that paths join only with their own.
    let mut groups: BTreeMap<(u32, u8), Vec<Run>> = BTreeMap::new();
    let reference = len(sub(space.state.camera.target, space.state.camera.eye)).max(0.1);
    let width = |d: f64| {
        let k = if lens.ortho {
            1.0
        } else {
            libm::pow(reference / d.max(lens.near), style.thin).clamp(0.35, 2.0)
        };
        (style.width * scale * k) as f32
    };
    let mut dashes = Vec::new();
    for (s, (runs, behind)) in segments.iter().zip(runs) {
        for r in behind {
            dashes.push(Line {
                points: r.iter().map(|p| [p.0[0] as f32, p.0[1] as f32]).collect(),
                widths: r.iter().map(|p| width(p.1) * 0.6).collect(),
                kind: s.kind,
                object: s.object,
            });
        }
        // The outline a little heavier than the lines inside, as drawn.
        let weight = if s.kind == SILHOUETTE || s.kind == OPEN { 1.15 } else { 0.85 };
        for r in runs {
            let points =
                vec![[r[0].0[0] as f32, r[0].0[1] as f32], [r[1].0[0] as f32, r[1].0[1] as f32]];
            let widths = vec![width(r[0].1) * weight, width(r[1].1) * weight];
            groups.entry((s.object, s.kind)).or_default().push((points, widths));
        }
    }
    let mut out = dashes;
    for ((object, kind), runs) in groups {
        for (points, widths) in chain(runs) {
            let line = Line { points, widths, kind, object };
            if style.jitter > 0.0 || style.breaks > 0.0 {
                roughen(line, style.jitter * scale, style.breaks, &mut out);
            } else {
                out.push(line);
            }
        }
    }
    out
}

/// How much of each pixel the lines cover, with soft edges and round ends.
pub fn coverage(lines: &[Line], w: usize, h: usize) -> Vec<f32> {
    const BAND: usize = 64;
    let mut bands: Vec<Vec<(usize, usize)>> = vec![Vec::new(); h.div_ceil(BAND)];
    for (l, line) in lines.iter().enumerate() {
        for i in 0..line.points.len().saturating_sub(1) {
            let r = line.widths[i].max(line.widths[i + 1]) * 0.5 + 1.0;
            let (a, b) = (line.points[i][1], line.points[i + 1][1]);
            let top = (a.min(b) - r).max(0.0) as usize / BAND;
            let low = (a.max(b) + r).max(0.0) as usize / BAND;
            for band in bands.iter_mut().take(low + 1).skip(top) {
                band.push((l, i));
            }
        }
    }
    let mut out = vec![0.0f32; w * h];
    out.par_chunks_mut(w * BAND).enumerate().for_each(|(band, rows)| {
        let top = (band * BAND) as f32;
        let height = rows.len() / w;
        for &(l, i) in &bands[band] {
            let line = &lines[l];
            let (a, b) = (line.points[i], line.points[i + 1]);
            let (ra, rb) = (line.widths[i] * 0.5, line.widths[i + 1] * 0.5);
            let reach = ra.max(rb) + 1.0;
            let (dx, dy) = (b[0] - a[0], b[1] - a[1]);
            let l2 = (dx * dx + dy * dy).max(1e-9);
            let y0 = (a[1].min(b[1]) - reach - top).max(0.0) as usize;
            let y1 = ((a[1].max(b[1]) + reach - top).ceil().max(0.0) as usize).min(height);
            for y in y0..y1 {
                let py = y as f32 + top + 0.5;
                // Only the columns near the segment in this row.
                let (mut from, mut to) = (a[0].min(b[0]), a[0].max(b[0]));
                if dy.abs() > 1e-3 {
                    let x_at = |py: f32| a[0] + dx * ((py - a[1]) / dy).clamp(0.0, 1.0);
                    let (u, v) = (x_at(py - reach), x_at(py + reach));
                    from = u.min(v);
                    to = u.max(v);
                }
                let x0 = (from - reach).max(0.0) as usize;
                let x1 = ((to + reach).ceil().max(0.0) as usize).min(w);
                for x in x0..x1.max(x0) {
                    let px = x as f32 + 0.5;
                    let t = (((px - a[0]) * dx + (py - a[1]) * dy) / l2).clamp(0.0, 1.0);
                    let d = (px - a[0] - dx * t).hypot(py - a[1] - dy * t);
                    let r = ra + (rb - ra) * t;
                    let c = (r + 0.5 - d).clamp(0.0, 1.0) * (2.0 * r).min(1.0);
                    let slot = &mut rows[y * w + x];
                    *slot = slot.max(c);
                }
            }
        }
    });
    out
}
