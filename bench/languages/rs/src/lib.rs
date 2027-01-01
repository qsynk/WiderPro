//! The same three kernels as wpk/lib.blood.
use std::slice::{from_raw_parts, from_raw_parts_mut};
use std::sync::Mutex;

fn argb(sa: u32, sr: u32, sg: u32, sb: u32, inv: u64) -> u32 {
    let f = |v: u32| ((v as u64 * inv) >> 24) as u32;
    (f(sa) << 24) | (f(sr) << 16) | (f(sg) << 8) | f(sb)
}

fn blur_line(line: &mut [u32], tmp: &mut [u32], r: usize, inv: u64) {
    let w = line.len();
    tmp.copy_from_slice(line);
    let (mut sa, mut sr, mut sg, mut sb) = (0u32, 0u32, 0u32, 0u32);
    for k in 0..2 * r + 1 {
        let c = tmp[if k < r { 0 } else { (k - r).min(w - 1) }];
        sa += c >> 24;
        sr += (c >> 16) & 255;
        sg += (c >> 8) & 255;
        sb += c & 255;
    }
    for x in 0..w {
        line[x] = argb(sa, sr, sg, sb, inv);
        let o = tmp[x.saturating_sub(r)];
        let n = tmp[(x + r + 1).min(w - 1)];
        sa = sa.wrapping_add((n >> 24).wrapping_sub(o >> 24));
        sr = sr.wrapping_add(((n >> 16) & 255).wrapping_sub((o >> 16) & 255));
        sg = sg.wrapping_add(((n >> 8) & 255).wrapping_sub((o >> 8) & 255));
        sb = sb.wrapping_add((n & 255).wrapping_sub(o & 255));
    }
}

fn blur_h(rows: &mut [u32], w: usize, r: usize, inv: u64) {
    let mut tmp = vec![0u32; w];
    for line in rows.chunks_exact_mut(w) {
        blur_line(line, &mut tmp, r, inv);
    }
}

fn blur_v(out: &mut [u32], src: &[u32], w: usize, h: usize, y0: usize, r: usize, inv: u64) {
    let mut sum = vec![0u32; w * 4];
    for k in 0..2 * r + 1 {
        let at = y0 + k;
        let y = if at < r { 0 } else { (at - r).min(h - 1) };
        for (s, &c) in sum.chunks_exact_mut(4).zip(&src[y * w..(y + 1) * w]) {
            s[0] += c >> 24;
            s[1] += (c >> 16) & 255;
            s[2] += (c >> 8) & 255;
            s[3] += c & 255;
        }
    }
    for (j, dst) in out.chunks_exact_mut(w).enumerate() {
        let y = y0 + j;
        for (d, s) in dst.iter_mut().zip(sum.chunks_exact(4)) {
            *d = argb(s[0], s[1], s[2], s[3], inv);
        }
        let oy = y.saturating_sub(r);
        let ny = (y + r + 1).min(h - 1);
        let old = &src[oy * w..(oy + 1) * w];
        let new = &src[ny * w..(ny + 1) * w];
        for ((s, &o), &n) in sum.chunks_exact_mut(4).zip(old).zip(new) {
            s[0] = s[0].wrapping_add((n >> 24).wrapping_sub(o >> 24));
            s[1] = s[1].wrapping_add(((n >> 16) & 255).wrapping_sub((o >> 16) & 255));
            s[2] = s[2].wrapping_add(((n >> 8) & 255).wrapping_sub((o >> 8) & 255));
            s[3] = s[3].wrapping_add((n & 255).wrapping_sub(o & 255));
        }
    }
}

/// Runs `f(index, chunk)` over the chunks on `threads` new threads.
fn par_chunks(px: &mut [u32], len: usize, threads: u32, f: impl Fn(usize, &mut [u32]) + Sync) {
    let jobs = Mutex::new(px.chunks_mut(len).enumerate());
    std::thread::scope(|s| {
        for _ in 0..threads {
            s.spawn(|| loop {
                let job = jobs.lock().unwrap().next();
                let Some((i, chunk)) = job else { break };
                f(i, chunk);
            });
        }
    });
}

fn band_rows(h: usize, threads: u32) -> usize {
    h.div_ceil(threads as usize * 4)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn rk_blur(px: *mut u32, len: usize, w: u32, h: u32, radius: u32, passes: u32, threads: u32) {
    let (w, h, r) = (w as usize, h as usize, radius as usize);
    if w == 0 || h == 0 || r == 0 || len < w * h {
        return;
    }
    let inv = (1u64 << 24) / (2 * r + 1) as u64 + 1;
    let px = unsafe { from_raw_parts_mut(px, w * h) };
    for _ in 0..passes {
        if threads <= 1 {
            blur_h(px, w, r, inv);
            let src = px.to_vec();
            blur_v(px, &src, w, h, 0, r, inv);
        } else {
            let rows = band_rows(h, threads);
            par_chunks(px, rows * w, threads, |_, c| blur_h(c, w, r, inv));
            let src = px.to_vec();
            par_chunks(px, rows * w, threads, |i, c| blur_v(c, &src, w, h, i * rows, r, inv));
        }
    }
}

fn diff(before: &[u32], after: &[u32], out: &mut [u32]) -> u64 {
    let n = before.len().min(after.len());
    if out.len() < n * 2 {
        return 0;
    }
    let (before, after) = (&before[..n], &after[..n]);
    let d = |i: usize| before[i] ^ after[i];
    let (mut i, mut at) = (0, 0);
    while i < n {
        let v = d(i);
        let mut j = i + 1;
        while j < n && d(j) == v {
            j += 1;
        }
        if j - i >= 3 {
            out[at] = 0x8000_0000 | (j - i) as u32;
            out[at + 1] = v;
            at += 2;
            i = j;
        } else {
            let mut k = i;
            while k < n {
                if k + 2 < n && d(k) == d(k + 1) && d(k) == d(k + 2) {
                    break;
                }
                k += 1;
            }
            out[at] = (k - i) as u32;
            at += 1;
            while i < k {
                out[at] = d(i);
                at += 1;
                i += 1;
            }
        }
    }
    at as u64
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn rk_diff(before: *const u32, bn: usize, after: *const u32, an: usize, out: *mut u32, on: usize) -> u64 {
    unsafe { diff(from_raw_parts(before, bn), from_raw_parts(after, an), from_raw_parts_mut(out, on)) }
}

fn div255(v: u32) -> u32 {
    (v + 127) / 255
}

fn ceil_u(v: f32) -> usize {
    let t = v as usize;
    if (t as f32) < v { t + 1 } else { t }
}

fn fill_band(px: &mut [u32], w: usize, top: usize, xy: &[f32], start: &[u32], colour: &[u32]) {
    let bottom = top + px.len() / w;
    let mut cover = vec![0.0f32; w];
    let mut xs: Vec<f32> = Vec::with_capacity(64);
    let wf = w as f32;
    for (s, &col) in colour.iter().enumerate() {
        let (a, b) = (start[s] as usize, start[s + 1] as usize);
        if b - a < 3 {
            continue;
        }
        let pts = &xy[a * 2..b * 2];
        let (mut minx, mut maxx, mut miny, mut maxy) = (pts[0], pts[0], pts[1], pts[1]);
        for p in pts.chunks_exact(2).skip(1) {
            let (x, y) = (p[0], p[1]);
            if x < minx { minx = x }
            if x > maxx { maxx = x }
            if y < miny { miny = y }
            if y > maxy { maxy = y }
        }
        if maxx <= 0.0 || maxy <= 0.0 {
            continue;
        }
        let y0 = (if miny > 0.0 { miny as usize } else { 0 }).max(top);
        let y1 = ceil_u(maxy).min(bottom);
        let x0 = if minx > 0.0 { minx as usize } else { 0 };
        let x1 = ceil_u(maxx).min(w);
        if y0 >= y1 || x0 >= x1 {
            continue;
        }
        let n = b - a;
        for y in y0..y1 {
            cover[x0..x1].fill(0.0);
            for k in 0..4 {
                let sy = y as f32 + (k as f32 + 0.5) * 0.25;
                xs.clear();
                for i in 0..n {
                    let j = if i + 1 == n { 0 } else { i + 1 };
                    let (yi, yj) = (pts[i * 2 + 1], pts[j * 2 + 1]);
                    if (yi <= sy) != (yj <= sy) {
                        let (xi, xj) = (pts[i * 2], pts[j * 2]);
                        let at = xi + (xj - xi) * (sy - yi) / (yj - yi);
                        xs.push(at);
                        let mut p = xs.len() - 1;
                        while p > 0 && xs[p - 1] > at {
                            xs[p] = xs[p - 1];
                            p -= 1;
                        }
                        xs[p] = at;
                    }
                }
                for pair in xs.chunks_exact(2) {
                    let l = if pair[0] > 0.0 { pair[0] } else { 0.0 };
                    let r = if pair[1] < wf { pair[1] } else { wf };
                    if r > l {
                        let (il, ir) = (l as usize, r as usize);
                        if il == ir {
                            cover[il] += (r - l) * 0.25;
                        } else {
                            cover[il] += ((il + 1) as f32 - l) * 0.25;
                            for c in &mut cover[il + 1..ir] {
                                *c += 0.25;
                            }
                            if ir < w {
                                cover[ir] += (r - ir as f32) * 0.25;
                            }
                        }
                    }
                }
            }
            let base = (y - top) * w;
            for (d, &cv) in px[base + x0..base + x1].iter_mut().zip(&cover[x0..x1]) {
                let mut c = cv;
                if c <= 0.0 {
                    continue;
                }
                if c > 1.0 {
                    c = 1.0;
                }
                let al = (c * 255.0 + 0.5) as u32;
                let sa = div255((col >> 24) * al);
                let sr = div255(((col >> 16) & 255) * al);
                let sg = div255(((col >> 8) & 255) * al);
                let sb = div255((col & 255) * al);
                let inv = 255 - sa;
                let v = *d;
                let na = sa + div255((v >> 24) * inv);
                let nr = sr + div255(((v >> 16) & 255) * inv);
                let ng = sg + div255(((v >> 8) & 255) * inv);
                let nb = sb + div255((v & 255) * inv);
                *d = (na << 24) | (nr << 16) | (ng << 8) | nb;
            }
        }
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn rk_fill(px: *mut u32, len: usize, w: u32, h: u32, xy: *const f32, nxy: usize, start: *const u32, ns: usize, colour: *const u32, nc: usize, threads: u32) {
    let (w, h) = (w as usize, h as usize);
    if w == 0 || h == 0 || len < w * h || ns <= nc {
        return;
    }
    let (px, xy, start, colour) = unsafe {
        (from_raw_parts_mut(px, w * h), from_raw_parts(xy, nxy), from_raw_parts(start, ns), from_raw_parts(colour, nc))
    };
    if threads <= 1 {
        fill_band(px, w, 0, xy, start, colour);
    } else {
        let rows = band_rows(h, threads);
        par_chunks(px, rows * w, threads, |i, c| fill_band(c, w, i * rows, xy, start, colour));
    }
}

/// For the border test: a panic must stop here.
#[unsafe(no_mangle)]
pub extern "C" fn rk_panics() -> u32 {
    std::panic::catch_unwind(|| -> u32 { panic!("rust side panic") }).unwrap_or(7)
}
