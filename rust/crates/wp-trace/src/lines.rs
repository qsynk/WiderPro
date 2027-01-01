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
            // With two neighbours it may be the end of a diagonal two pixels
            // wide, which would vanish from its end on: slim() sees to those.
            table[b as usize] = (3..=6).contains(&b.count_ones())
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
    slim(g);
    Some(())
}

/// What is left can still be two pixels wide, mostly on diagonals: a ladder,
/// whose rungs would all become lines of their own. Takes away the inner
/// corners of its steps, one direction after the other. An end has no such
/// corner, so that no line gets shorter.
fn slim(g: &mut Grid<'_>) {
    let mut spare = [false; 256];
    for (b, out) in spare.iter_mut().enumerate() {
        let free = |k: usize| b >> (k % 8) & 1 == 0;
        // Separate pieces of line around the pixel (eight neighbours count).
        let pieces =
            (0..8).step_by(2).filter(|&k| free(k) && !(free(k + 1) && free(k + 2))).count();
        *out = pieces == 1;
    }
    // North and east, south and west, north and west, south and east.
    for corner in [0x05u8, 0x50, 0x41, 0x14] {
        for i in g.stride..g.mask.len() - g.stride {
            if g.mask[i] == 0 {
                continue;
            }
            let b = neighbours(g, i);
            if b & corner == corner && spare[b as usize] {
                g.mask[i] = 0;
            }
        }
    }
}

fn edges(g: &Grid<'_>, i: usize) -> u8 {
    let b = neighbours(g, i);
    // No diagonal shortcut around an occupied square corner.
    b & !(((b << 1) | b.rotate_right(1)) & 0xaa)
}

/// The width of the line at a pixel of its middle.
fn width(g: &Grid<'_>, d: &[u16], i: usize) -> f32 {
    // A ridge between pixels has a second equally deep sample across its
    // normal. Recover the missing fraction of a pixel.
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
    (2. * d[i] as f32 / 3. - 1. + correction as f32 / 3.).max(1.)
}

/// Pixels between two ends or crossings, both included; or a ring.
struct Chain {
    px: Vec<u32>,
    ring: bool,
}

fn chains(g: &Grid<'_>) -> Option<Vec<Chain>> {
    let mut used = vec![0u8; g.mask.len()];
    let mut out = Vec::new();
    let mut budget = 8_000_000usize;
    // First from every end and crossing; what is left then are rings.
    for rings in [false, true] {
        for start in g.stride..g.mask.len() - g.stride {
            if g.mask[start] == 0 {
                continue;
            }
            let all = edges(g, start);
            if rings != (all.count_ones() == 2) {
                continue;
            }
            if all == 0 {
                out.push(Chain { px: vec![start as u32], ring: false });
            }
            loop {
                let free = all & !used[start];
                if free == 0 {
                    break;
                }
                let mut dir = free.trailing_zeros() as usize;
                let mut i = start;
                let mut px = vec![start as u32];
                let mut ring = false;
                loop {
                    used[i] |= 1 << dir;
                    i = g.around(i)[dir];
                    used[i] |= 1 << ((dir + 4) % 8);
                    if rings && i == start {
                        ring = true;
                        break;
                    }
                    px.push(i as u32);
                    let on = edges(g, i);
                    let free = on & !used[i];
                    if on.count_ones() != 2 || free == 0 {
                        break;
                    }
                    dir = free.trailing_zeros() as usize;
                }
                budget = budget.checked_sub(px.len())?;
                out.push(Chain { px, ring });
            }
            if out.len() > 1_000_000 {
                return None;
            }
        }
    }
    Some(out)
}

fn root(parent: &mut [usize], mut k: usize) -> usize {
    while parent[k] != k {
        parent[k] = parent[parent[k]];
        k = parent[k];
    }
    k
}

/// Puts the chains together to lines as a hand has drawn them: at a crossing
/// each goes on in its own direction.
fn assemble(g: &Grid<'_>, d: &[u16], chains: &[Chain]) -> Option<Vec<Stroke>> {
    let at = |i: u32| {
        let i = i as usize;
        ((i % g.stride) as f32 - 0.5, (i / g.stride) as f32 - 0.5)
    };
    let wide = |i: u32| width(g, d, i as usize);
    let crossing = |i: u32| edges(g, i as usize).count_ones() > 2;
    let end = |c: &Chain, last: bool| if last { c.px[c.px.len() - 1] } else { c.px[0] };

    let mut nodes: Vec<u32> = chains
        .iter()
        .filter(|c| !c.ring)
        .flat_map(|c| [end(c, false), end(c, true)])
        .filter(|&i| crossing(i))
        .collect();
    nodes.sort_unstable();
    nodes.dedup();
    let node = |i: u32| nodes.binary_search(&i).ok();

    // Thick lines meet in several crossings with short bridges in between:
    // they are one place.
    let mut parent: Vec<usize> = (0..nodes.len()).collect();
    let mut gone = vec![false; chains.len()];
    for (k, c) in chains.iter().enumerate() {
        let (Some(a), Some(b)) = (node(end(c, false)), node(end(c, true))) else { continue };
        let reach = wide(nodes[a]).max(wide(nodes[b]));
        if !c.ring && (c.px.len() as f32 - 1.) <= (reach * 0.9).max(2.) {
            gone[k] = true;
            let (a, b) = (root(&mut parent, a), root(&mut parent, b));
            parent[a.max(b)] = a.min(b);
        }
    }
    let mut meeting = vec![Vec::<(usize, bool)>::new(); nodes.len()];
    for (k, c) in chains.iter().enumerate() {
        if gone[k] || c.ring {
            continue;
        }
        for last in [false, true] {
            if let Some(n) = node(end(c, last)) {
                let n = root(&mut parent, n);
                meeting[n].push((k, last));
            }
        }
    }
    // Little hairs, where the outline of a thick line is not even.
    for ends in &mut meeting {
        let hair = |&(k, last): &(usize, bool)| {
            let c = &chains[k];
            !crossing(end(c, !last)) && c.px.len() as f32 <= wide(end(c, last)) * 0.6 + 1.
        };
        if ends.iter().all(hair) {
            // A dot: its longest hair stays.
            let keep = ends.iter().map(|e| e.0).max_by_key(|&k| (chains[k].px.len(), k));
            ends.retain(|e| {
                gone[e.0] |= Some(e.0) != keep;
                Some(e.0) == keep
            });
        } else {
            ends.retain(|e| {
                let drop = hair(e);
                gone[e.0] |= drop;
                !drop
            });
        }
    }

    // Who goes on where. Partners are 2 * chain + (1 for its last pixel).
    let mut partner = vec![usize::MAX; chains.len() * 2];
    for ends in &meeting {
        let away = |&(k, last): &(usize, bool)| {
            let px = &chains[k].px;
            let n = px.len();
            let half = wide(px[n / 2]) * 0.5;
            let pick = |t: f32| {
                let t = (t as usize).min(n - 1);
                at(px[if last { n - 1 - t } else { t }])
            };
            let (a, b) = (pick(half), pick(half * 3. + 6.));
            let (x, y) =
                if a == b { (b.0 - pick(0.).0, b.1 - pick(0.).1) } else { (b.0 - a.0, b.1 - a.1) };
            let long = x.hypot(y).max(1e-3);
            (x / long, y / long)
        };
        let ways: Vec<_> = ends.iter().map(away).collect();
        let mut pairs = Vec::new();
        for i in 0..ends.len().min(64) {
            for j in i + 1..ends.len().min(64) {
                let bend = ways[i].0 * ways[j].0 + ways[i].1 * ways[j].1;
                if bend < -0.6 || ends.len() == 2 {
                    pairs.push((bend, i, j));
                }
            }
        }
        pairs.sort_by(|a, b| a.0.total_cmp(&b.0).then((a.1, a.2).cmp(&(b.1, b.2))));
        for (_, i, j) in pairs {
            let id = |e: (usize, bool)| e.0 * 2 + usize::from(e.1);
            let (a, b) = (id(ends[i]), id(ends[j]));
            if a != b && partner[a] == usize::MAX && partner[b] == usize::MAX {
                partner[a] = b;
                partner[b] = a;
            }
        }
    }

    let mut strokes = Vec::new();
    let mut budget = 2_000_000usize;
    for first in 0..chains.len() {
        if gone[first] {
            continue;
        }
        // Back to where this line begins, or around once.
        let mut entry = first * 2;
        let mut closed = chains[first].ring;
        while !closed && partner[entry] != usize::MAX {
            entry = partner[entry] ^ 1;
            closed = entry == first * 2;
        }
        let start = entry;
        let colour = g.colour(chains[start / 2].px[chains[start / 2].px.len() / 2] as usize);
        let mut points: Vec<Point> = Vec::new();
        loop {
            let c = &chains[entry / 2];
            gone[entry / 2] = true;
            let n = c.px.len();
            let pixel = |k: usize| c.px[if entry & 1 == 1 { n - 1 - k } else { k }];
            // The middle line is bent where another one joins it: leave that out.
            let calm = |i: u32| (wide(i) * 0.5) as usize;
            let (mut from, mut to) = (0, n);
            if !c.ring && n > 2 {
                if crossing(pixel(0)) {
                    from = calm(pixel(n / 2)).min((n - 1) / 2);
                }
                if crossing(pixel(n - 1)) {
                    to = n - calm(pixel(n / 2)).min((n - 1) / 2);
                }
            }
            let put = |i: u32, w: f32| {
                let (x, y) = at(i);
                Point { x, y, width: w }
            };
            // An end at another line reaches its middle.
            if from > 0 && partner[entry] == usize::MAX {
                points.push(put(pixel(0), wide(pixel(from))));
            }
            points.extend((from..to).map(|k| put(pixel(k), wide(pixel(k)))));
            if to < n && partner[entry ^ 1] == usize::MAX {
                points.push(put(pixel(n - 1), wide(pixel(to - 1))));
            }
            let next = partner[entry ^ 1];
            if c.ring || next == usize::MAX || next == start {
                break;
            }
            entry = next;
        }
        if !closed && points.len() > 1 {
            // Thinning takes a little from the ends.
            for _ in 0..2 {
                points.reverse();
                blunt(&mut points);
                let last = points[points.len() - 1];
                let i = c_index(g, last.x, last.y);
                if i.is_some_and(|i| !crossing(i as u32)) {
                    lengthen(g, d, &mut points);
                }
            }
        }
        budget = budget.checked_sub(points.len())?;
        closed &= points.len() > 2;
        strokes.push(Stroke { points, closed, colour, corners: false });
        if strokes.len() > 100_000 {
            return None;
        }
    }
    Some(strokes)
}

fn c_index(g: &Grid<'_>, x: f32, y: f32) -> Option<usize> {
    let i = (y.floor() + 1.) * g.stride as f32;
    let i = i as usize + (x.floor() + 1.) as usize;
    (x >= 0. && y >= 0. && x < (g.stride - 2) as f32 && i < g.mask.len() - g.stride).then_some(i)
}

/// Takes away the last bit of a blunt end, where the middle line runs into one
/// of its corners and gets thin at once. The tip of a tapered line, which gets
/// thin slowly, stays.
fn blunt(points: &mut Vec<Point>) {
    let n = points.len();
    let last = points[n - 1];
    let away = |p: &Point| (p.x - last.x).hypot(p.y - last.y);
    for i in (1..n).rev() {
        let (p, s) = (points[i], away(&points[i]));
        if s > 200. {
            return;
        }
        // Does the end lie within the width of this place?
        if p.width * 0.73 + 0.7 < s {
            continue;
        }
        let most = points[..i]
            .iter()
            .rev()
            .take_while(|q| away(q) < s + p.width)
            .fold(p.width, |w, q| w.max(q.width));
        if p.width >= most * 0.92 {
            points.truncate(i + 1);
            return;
        }
    }
}

/// Lets a line end where the middle of its round end was.
fn lengthen(g: &Grid<'_>, d: &[u16], points: &mut Vec<Point>) {
    let n = points.len();
    let last = points[n - 1];
    let back = points[n - 1 - (last.width as usize + 4).min(n - 1)];
    let half = back.width * 0.5;
    let (x, y) = (last.x - back.x, last.y - back.y);
    let long = x.hypot(y);
    if long < 1. {
        return;
    }
    let (x, y) = (x / long, y / long);
    let mut ink = 0.;
    while ink < half * 2. + 6. {
        let t = ink + 0.5;
        match c_index(g, last.x + x * t, last.y + y * t) {
            Some(i) if d[i] > 0 => ink = t,
            _ => break,
        }
    }
    let more = ink - half;
    if more > 0.5 {
        let steps = more.ceil() as usize;
        points.extend((1..=steps).map(|k| {
            let t = more * k as f32 / steps as f32;
            Point {
                x: last.x + x * t,
                y: last.y + y * t,
                width: back.width.min(last.width.max(1.)),
            }
        }));
    }
}

pub(super) fn skeleton(mut g: Grid<'_>) -> Option<Vec<Stroke>> {
    let d = distance(&g);
    thin(&mut g, &d)?;
    let mut strokes = assemble(&g, &d, &chains(&g)?)?;
    if g.opt.gap > 0 {
        join(&mut strokes, g.opt.gap as f32)
    }
    for line in &mut strokes {
        finish(line, g.opt)
    }
    Some(strokes)
}

/// Takes the steps of the pixels out of a line, and points that it does not need.
fn finish(line: &mut Stroke, opt: crate::Options) {
    let p = &mut line.points;
    let n = p.len();
    if n < 3 {
        line.closed = false;
        return;
    }
    let closed = line.closed;
    let other = |i: usize, by: isize| {
        let k = i as isize + by;
        if closed { k.rem_euclid(n as isize) as usize } else { k.clamp(0, n as isize - 1) as usize }
    };
    // Real corners stay: a clear turn between the next few pixels on both sides.
    let mut turn = vec![0f32; n];
    for i in 0..n {
        let s = (p[i].width * 0.5).clamp(4., 12.) as isize;
        let (a, b) = (p[other(i, -s)], p[other(i, s)]);
        let (ux, uy) = (p[i].x - a.x, p[i].y - a.y);
        let (vx, vy) = (b.x - p[i].x, b.y - p[i].y);
        let long = ux.hypot(uy) * vx.hypot(vy);
        if long > 9. {
            turn[i] = (0.68 - (ux * vx + uy * vy) / long).max(0.);
        }
    }
    let corner: Vec<bool> = (0..n)
        .map(|i| {
            let s = (p[i].width * 0.5).clamp(4., 12.) as isize;
            turn[i] > 0.
                && (-s..=s).all(|k| {
                    let j = other(i, k);
                    turn[j] < turn[i] || (turn[j] == turn[i] && j >= i)
                })
        })
        .collect();
    line.corners = corner.iter().any(|&c| c);
    let t = 0.5 * opt.smooth;
    for _ in 0..(2. + opt.smooth * 10.) as usize {
        let mut before = p[other(0, -1)];
        let first = p[0];
        for i in 0..n {
            let now = p[i];
            let after = if closed && i == n - 1 { first } else { p[other(i, 1)] };
            let inner = closed || (i > 0 && i < n - 1);
            if inner && !corner[i] {
                p[i].x += t * ((before.x + after.x) * 0.5 - now.x);
                p[i].y += t * ((before.y + after.y) * 0.5 - now.y);
            }
            p[i].width += t * ((before.width + after.width) * 0.5 - now.width);
            before = now;
        }
    }
    if closed {
        p.push(p[0])
    }
    // Curves are drawn through the points; a line with corners is drawn straight
    // from one to the next, and needs more of them.
    simplify(p, if line.corners { opt.tolerance * 0.4 } else { opt.tolerance });
    if closed {
        p.pop();
        line.closed = p.len() >= 3
    }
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
    even_out(p, &mut keep);
    let mut i = 0;
    p.retain(|_| {
        i += 1;
        keep[i - 1]
    })
}

/// A curve through points folds where a very short piece meets a very long one.
/// Keeps more points there, each piece at most three times as long as the next.
fn even_out(p: &[Point], keep: &mut [bool]) {
    let mut along = Vec::with_capacity(p.len());
    let mut s = 0f32;
    for (i, a) in p.iter().enumerate() {
        if i > 0 {
            s += (a.x - p[i - 1].x).hypot(a.y - p[i - 1].y);
        }
        along.push(s);
    }
    for reverse in [false, true] {
        let n = p.len();
        let at = |k: usize| if reverse { n - 1 - k } else { k };
        let long = |a: usize, b: usize| (along[at(a)] - along[at(b)]).abs();
        let (mut before, mut last) = (None, 0);
        let mut k = 1;
        while k < n {
            if !keep[at(k)] {
                k += 1;
                continue;
            }
            if let Some(b) = before {
                let reach = long(b, last).max(2.) * 3.;
                if long(last, k) > reach * 1.5 {
                    // The dense line has a pixel in every step.
                    k = last + 1 + (last + 1..k).position(|j| long(last, j) >= reach).unwrap_or(0);
                    keep[at(k)] = true;
                }
            }
            before = Some(last);
            last = k;
            k += 1;
        }
    }
}
