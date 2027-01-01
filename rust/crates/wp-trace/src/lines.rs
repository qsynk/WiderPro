use super::{Grid, Point, Stroke};
use std::collections::BTreeMap;

// Two chamfer sweeps. Orthogonal steps cost 3 and diagonal steps cost 4.
fn distance(g: &Grid<'_>) -> Vec<u16> {
    let mut d = vec![0u16; g.mask.len()];
    for reverse in [false, true] {
        for k in g.stride..d.len() - g.stride {
            let i = if reverse { d.len() - 1 - k } else { k };
            let c = g.mask[i];
            if c == 0 {
                continue;
            }
            let mut best = if reverse { d[i] } else { u16::MAX };
            let a = g.around(i);
            for j in 0..4 {
                let n = a[(j + if reverse { 2 } else { 6 }) % 8];
                let v = if g.mask[n] == c { d[n] } else { 0 };
                best = best.min(v.saturating_add(3 + (j % 2) as u16));
            }
            d[i] = best;
        }
    }
    d
}

fn neighbours(g: &Grid<'_>, i: usize) -> u8 {
    let mut bits = 0;
    for (j, n) in g.around(i).into_iter().enumerate() {
        if g.mask[n] == g.mask[i] {
            bits |= 1 << j
        }
    }
    bits
}

// Peel opposite sides in alternating simultaneous passes. Revisit only
// pixels whose neighbourhood changed, plus survivors of the first pass.
fn thin(g: &mut Grid<'_>, d: &[u16]) -> Option<()> {
    let mut rules = [[false; 256]; 2];
    for (phase, table) in rules.iter_mut().enumerate() {
        for b in 0u8..=255 {
            let t = b.rotate_right(phase as u32 * 4);
            table[b as usize] = (2..=6).contains(&b.count_ones())
                && (b ^ b.rotate_left(1)).count_ones() == 2
                && t & 0x15 != 0x15
                && t & 0x54 != 0x54;
        }
    }
    let mut queued = vec![0u8; d.len()];
    let mut frontier = Vec::new();
    for (i, &v) in d.iter().enumerate() {
        if (3..=4).contains(&v) {
            if frontier.len() >= 4_000_000 {
                return None;
            }
            frontier.push(i as u32);
            queued[i] = 1;
        }
    }
    let mut remove = Vec::new();
    let mut next = Vec::new();
    let mut idle = 0;
    for table in rules.iter().cycle() {
        for &k in &frontier {
            let i = k as usize;
            let b = neighbours(g, i);
            // A final isolated 2 by 2 block would disappear in one pass.
            let square = b == 0x1c
                && neighbours(g, i + 1) == 0x70
                && neighbours(g, i + g.stride) == 0x07
                && neighbours(g, i + g.stride + 1) == 0xc1;
            if table[b as usize] && !square {
                remove.push(k)
            }
            queued[i] = 0;
        }
        if remove.is_empty() {
            idle += 1;
            if idle == 2 {
                break;
            }
        } else {
            idle = 0
        }
        for &k in &remove {
            g.mask[k as usize] = 0
        }
        for k in remove.drain(..) {
            for n in g.around(k as usize) {
                if g.mask[n] != 0 && queued[n] == 0 {
                    next.push(n as u32);
                    queued[n] = 1
                }
            }
        }
        // A point spared by the direction test may go on the other half-pass.
        for k in frontier.drain(..) {
            let i = k as usize;
            if g.mask[i] != 0
                && queued[i] == 0
                && rules.iter().any(|r| r[neighbours(g, i) as usize])
            {
                next.push(k);
                queued[i] = 1;
            }
        }
        std::mem::swap(&mut frontier, &mut next);
    }
    Some(())
}

fn edges(g: &Grid<'_>, i: usize) -> u8 {
    let b = neighbours(g, i);
    // No diagonal shortcut around an occupied square corner.
    b & !(((b << 1) | b.rotate_right(1)) & 0xaa)
}

pub(super) fn skeleton(mut g: Grid<'_>) -> Option<Vec<Stroke>> {
    let d = distance(&g);
    thin(&mut g, &d)?;
    let mut used = vec![0u8; d.len()];
    let mut strokes = Vec::new();
    let mut budget = 2_000_000usize;
    for endpoints in [true, false] {
        for start in g.stride..d.len() - g.stride {
            if g.mask[start] == 0 {
                continue;
            }
            let first = edges(&g, start);
            if endpoints != (first.count_ones() <= 1) {
                continue;
            }
            if first != 0 && first & !used[start] == 0 {
                continue;
            }
            let mut i = start;
            let mut incoming = 0;
            let mut points = Vec::new();
            let mut closed = false;
            loop {
                // A ridge between pixels has a second equally deep sample
                // across its normal. Recover the missing fraction of a pixel.
                let a = g.around(i);
                let mut correction = 0;
                for j in 0..4 {
                    let l = d[a[j]];
                    let r = d[a[j + 4]];
                    if l.max(r).saturating_add(3) <= d[i] {
                        correction = 0;
                        break;
                    }
                    if l.min(r) < d[i] && l.max(r) <= d[i] {
                        correction = correction.max(l.abs_diff(r).min(3));
                    }
                }
                let width = (2. * d[i] as f32 / 3. - 1. + correction as f32 / 3.).max(1.);
                points.push(Point {
                    x: (i % g.stride) as f32 - 0.5,
                    y: (i / g.stride) as f32 - 0.5,
                    width,
                });
                if points.len() > 1_000_000 {
                    return None;
                }
                let available = edges(&g, i) & !used[i];
                let Some(dir) = (0usize..8).filter(|j| available & (1 << j) != 0).min_by_key(|j| {
                    let turn = j.abs_diff(incoming);
                    turn.min(8 - turn)
                }) else {
                    break;
                };
                used[i] |= 1 << dir;
                i = g.around(i)[dir];
                incoming = dir;
                used[i] |= 1 << ((dir + 4) % 8);
                if i == start {
                    closed = true;
                    break;
                }
            }
            if !closed
                && edges(&g, i).count_ones() > 2
                && points.len() as f32 <= points.last()?.width * 0.6
            {
                continue;
            }
            budget = budget.checked_sub(points.len())?;
            strokes.push(Stroke { points, closed, colour: g.colour(start) });
            if strokes.len() > 100_000 {
                return None;
            }
        }
    }
    if g.opt.gap > 0 {
        join(&mut strokes, g.opt.gap as f32)
    }
    for line in &mut strokes {
        let p = &mut line.points;
        if line.closed {
            p.push(p[0])
        }
        // Symmetric local filter; leave sharp bends and endpoints in place.
        let mut prev = p[0];
        for i in 1..p.len() - 1 {
            let a = p[i];
            let b = p[i + 1];
            let t = g.opt.smooth * 0.4;
            if (a.x - prev.x) * (b.x - a.x) + (a.y - prev.y) * (b.y - a.y) > 0. {
                p[i].x += t * (prev.x + b.x - 2. * a.x);
                p[i].y += t * (prev.y + b.y - 2. * a.y);
            }
            p[i].width += t * (prev.width + b.width - 2. * a.width);
            prev = a;
        }
        simplify(p, g.opt.tolerance);
        if line.closed {
            p.pop();
            line.closed = p.len() >= 3
        }
    }
    Some(strokes)
}

fn join(strokes: &mut Vec<Stroke>, gap: f32) {
    let mut bins = BTreeMap::<(i32, i32), Vec<(usize, bool)>>::new();
    let cell = |a: Point| ((a.x / (gap + 1.)) as i32, (a.y / (gap + 1.)) as i32);
    for (i, s) in strokes.iter().enumerate() {
        if s.closed || s.points.len() < 2 {
            continue;
        }
        for end in [false, true] {
            let p = if end { s.points[s.points.len() - 1] } else { s.points[0] };
            bins.entry(cell(p)).or_default().push((i, end));
        }
    }
    for i in 0..strokes.len() {
        if strokes[i].closed || strokes[i].points.len() < 2 {
            continue;
        }
        for _ in 0..2 {
            strokes[i].points.reverse();
            loop {
                let p = &strokes[i].points;
                let a = p[p.len() - 1];
                let b = p[p.len() - 2];
                let (x, y) = cell(a);
                let mut best = (gap + 1.) * (gap + 1.);
                let mut hit = None;
                for u in x - 1..=x + 1 {
                    for v in y - 1..=y + 1 {
                        for &(j, end) in bins.get(&(u, v)).into_iter().flatten() {
                            if j <= i
                                || strokes[j].points.is_empty()
                                || strokes[i].colour != strokes[j].colour
                            {
                                continue;
                            }
                            let q = &strokes[j].points;
                            let c = q[if end { q.len() - 1 } else { 0 }];
                            let e = q[if end { q.len() - 2 } else { 1 }];
                            let dx = c.x - a.x;
                            let dy = c.y - a.y;
                            let dist = dx * dx + dy * dy;
                            if dist <= best
                                && (a.x - b.x) * dx + (a.y - b.y) * dy > 0.
                                && (e.x - c.x) * dx + (e.y - c.y) * dy > 0.
                            {
                                best = dist;
                                hit = Some((j, end))
                            }
                        }
                    }
                }
                let Some((j, end)) = hit else { break };
                let mut other = std::mem::take(&mut strokes[j].points);
                if end {
                    other.reverse()
                }
                strokes[i].points.append(&mut other);
            }
        }
        let p = &strokes[i].points;
        let a = p[0];
        let b = p[p.len() - 1];
        strokes[i].closed =
            p.len() > 4 && p.len() as f32 > gap * 2. && (a.x - b.x).hypot(a.y - b.y) <= gap + 1.;
    }
    strokes.retain(|s| !s.points.is_empty())
}

// Iterative chord fit in position and radius. A width extremum can be
// essential even on a perfectly straight centreline.
pub(super) fn simplify(p: &mut Vec<Point>, tol: f32) {
    if p.len() < 3 {
        return;
    }
    let mut keep = vec![false; p.len()];
    let last = p.len() - 1;
    keep[0] = true;
    keep[last] = true;
    let mut stack = vec![(0, last)];
    while let Some((lo, hi)) = stack.pop() {
        let a = p[lo];
        let b = p[hi];
        let x = b.x - a.x;
        let y = b.y - a.y;
        let mut max = tol * tol;
        let mut mid = 0;
        for (k, c) in p.iter().enumerate().take(hi).skip(lo + 1) {
            let u = c.x - a.x;
            let v = c.y - a.y;
            let t = ((x * u + y * v) / (x * x + y * y).max(0.001)).clamp(0., 1.);
            let r = (a.width + t * (b.width - a.width) - c.width) * 0.5;
            let err = (u - t * x) * (u - t * x) + (v - t * y) * (v - t * y) + r * r;
            if err > max {
                max = err;
                mid = k
            }
        }
        if mid != 0 {
            // Bound pathological unbalanced splits on long zigzags.
            if hi - lo > 256 && (mid - lo).min(hi - mid) < (hi - lo) / 16 {
                mid = (lo + hi) / 2;
            }
            keep[mid] = true;
            stack.push((lo, mid));
            stack.push((mid, hi))
        }
    }
    let mut i = 0;
    p.retain(|_| {
        i += 1;
        keep[i - 1]
    })
}
