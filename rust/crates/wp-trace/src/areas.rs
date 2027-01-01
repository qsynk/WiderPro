use super::{Fill, Grid, Point};
use std::collections::BTreeMap;

fn mix(a: Point, b: Point, t: f32) -> Point {
    Point { x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t, width: 0. }
}

// At a two-colour bend both sides use exactly the same rounding, reversed.
// Pin junctions of three or four regions and long, deliberate corners.
fn curve(g: &Grid<'_>, corners: &[(Point, bool)]) -> Vec<Point> {
    let n = corners.len();
    let mut ring = Vec::new();
    for i in 0..n {
        let a = corners[(i + n - 1) % n].0;
        let (p, pin) = corners[i];
        let b = corners[(i + 1) % n].0;
        let length = |q: Point| (q.x - p.x).abs() + (q.y - p.y).abs();
        let l = length(a);
        let r = length(b);
        let t =
            if pin || l.min(r) > 1. + g.opt.tolerance || n <= 4 { 0. } else { g.opt.smooth * 0.5 };
        let from = mix(p, a, t);
        let to = mix(p, b, t);
        if let Some(&last) = ring.last() {
            ring.extend([last, from])
        }
        ring.push(from);
        if t > 0. {
            ring.extend([mix(from, p, 0.67), mix(to, p, 0.67), to])
        }
    }
    ring.extend([ring[ring.len() - 1], ring[0], ring[0]]);
    ring
}

pub(super) fn outline(g: &Grid<'_>) -> Option<Vec<Fill>> {
    let s = g.stride;
    let mut used = vec![0u8; g.mask.len()];
    let mut fills = BTreeMap::<u32, Vec<Vec<Point>>>::new();
    let mut remaining = 1_500_000usize;
    for start in s..g.mask.len() - s {
        let colour = g.colour(start);
        if colour == 0 {
            continue;
        }
        // Walk exposed pixel sides clockwise with the region on the right.
        for side in 0..4 {
            if used[start] & (1 << side) != 0 || g.colour(g.around(start)[side * 2]) == colour {
                continue;
            }
            let mut corners = Vec::new();
            let (mut i, mut dir) = (start, side);
            loop {
                if used[i] & (1 << dir) != 0 {
                    return None;
                }
                used[i] |= 1 << dir;
                let a = g.around(i);
                let ahead = a[(dir * 2 + 2) % 8];
                let diagonal = a[dir * 2 + 1];
                let outside = g.colour(a[dir * 2]);
                let front = g.colour(ahead);
                let other = g.colour(diagonal);
                let pin = [front, other].iter().any(|&c| c != colour && c != outside);
                let (next, turn) = if front != colour {
                    (i, 1)
                } else if other == colour {
                    (diagonal, 3)
                } else {
                    (ahead, 0)
                };
                if turn != 0 || pin {
                    remaining = remaining.checked_sub(1)?;
                    let x = i % s - 1 + usize::from(dir < 2);
                    let y = i / s - 1 + usize::from(dir == 1 || dir == 2);
                    corners.push((Point { x: x as f32, y: y as f32, width: 0. }, pin));
                }
                dir = (dir + turn) % 4;
                i = next;
                if i == start && dir == side {
                    break;
                }
            }
            fills.entry(colour).or_default().push(curve(g, &corners));
            if fills.len() > 4096 {
                return None;
            }
        }
    }
    Some(fills.into_iter().map(|(colour, rings)| Fill { colour, rings }).collect())
}
