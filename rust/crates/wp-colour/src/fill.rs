//! Classify once, bridge short breaks in the barrier, then visit horizontal runs.
use rayon::prelude::*;

#[derive(Default, Clone, Copy)]
pub struct Fill {
    pub tolerance: u8,
    pub gap: usize,
    pub darkest: bool,
    pub similar: bool,
    pub outside: bool,
}

fn matches(a: u32, b: u32, t: u8) -> bool {
    a.to_le_bytes().into_iter().zip(b.to_le_bytes()).all(|(x, y)| x.abs_diff(y) <= t)
}

fn bridge(mask: &mut [u8], w: usize, gap: usize) {
    // Read only the original barrier (zero). Temporary marks cannot
    // bridge another gap, including at perpendicular intersections.
    for row in mask.chunks_exact_mut(w) {
        let mut prev = None;
        for i in 0..w {
            if row[i] != 0 {
                continue;
            }
            if let Some(j) = prev {
                if i - j <= gap + 1 {
                    row[j + 1..i].fill(2)
                }
            }
            prev = Some(i);
        }
    }
    let mut prev = vec![None::<usize>; w];
    for i in 0..mask.len() {
        if mask[i] != 0 {
            continue;
        }
        let x = i % w;
        if let Some(j) = prev[x] {
            if i - j <= (gap + 1) * w {
                for k in (j + w..i).step_by(w) {
                    mask[k] = 2
                }
            }
        }
        prev[x] = Some(i)
    }
}

fn flood(mask: &mut [u8], w: usize, seed: usize) {
    if mask[seed] != 1 {
        return;
    }
    let mut stack = vec![seed];
    while let Some(p) = stack.pop() {
        if mask[p] != 1 {
            continue;
        }
        let line = p / w * w;
        let mut l = p;
        let mut r = p + 1;
        while l > line && mask[l - 1] == 1 {
            l -= 1
        }
        while r < line + w && mask[r] == 1 {
            r += 1
        }
        mask[l..r].fill(255);
        for y in
            [line.checked_sub(w), (line + w < mask.len()).then_some(line + w)].into_iter().flatten()
        {
            let mut previous = false;
            for (x, &v) in mask[y + l - line..y + r - line].iter().enumerate() {
                if v == 1 && !previous {
                    stack.push(y + l - line + x)
                }
                previous = v == 1;
            }
        }
    }
}

fn darkness(p: u32) -> u32 {
    let [b, g, r, a] = p.to_le_bytes().map(u32::from);
    (10 * a).saturating_sub(3 * r + 6 * g + b)
}
fn tuck(mask: &mut [u8], pixels: &[u32], w: usize) {
    for i in 0..mask.len() {
        if mask[i] != 255 {
            continue;
        }
        for step in [1isize, -1, w as isize, -(w as isize)] {
            let mut k = i;
            while let Some(n) = k.checked_add_signed(step) {
                if n >= mask.len()
                    || (step.unsigned_abs() == 1 && k / w != n / w)
                    || mask[n] != 0
                    || darkness(pixels[n]) <= darkness(pixels[k])
                {
                    break;
                }
                mask[n] = 254;
                k = n;
            }
        }
    }
}

/// A byte per pixel, 255 selected, 2 for helper lines, 0 otherwise.
pub fn region(pixels: &[u32], w: usize, seed: usize, opt: Fill) -> Option<Vec<u8>> {
    if w == 0
        || seed >= pixels.len()
        || pixels.len() > super::LIMIT
        || pixels.len() % w != 0
        || opt.gap > 256
    {
        return None;
    }
    let target = pixels[seed];
    let mut mask = vec![0; pixels.len()];
    mask.par_chunks_mut(65536).zip(pixels.par_chunks(65536)).for_each(|(row, src)| {
        for (v, &p) in row.iter_mut().zip(src) {
            *v = u8::from(matches(p, target, opt.tolerance))
        }
    });
    if opt.gap != 0 && !opt.similar {
        bridge(&mut mask, w, opt.gap)
    }
    if opt.similar {
        for m in &mut mask {
            *m *= 255
        }
    } else if opt.outside {
        for i in 0..w {
            flood(&mut mask, w, i);
            flood(&mut mask, w, pixels.len() - 1 - i)
        }
        for i in (0..pixels.len()).step_by(w) {
            flood(&mut mask, w, i);
            flood(&mut mask, w, i + w - 1)
        }
    } else {
        flood(&mut mask, w, seed)
    }
    if opt.darkest {
        tuck(&mut mask, pixels, w)
    }
    for m in &mut mask {
        if *m == 1 {
            *m = 0
        } else if *m == 254 {
            *m = 255
        }
    }
    Some(mask)
}
