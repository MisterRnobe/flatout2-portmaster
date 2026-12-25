//! FlatOut 2 00566C40. Oriented boxes, in the guest axis and contact order.
#![no_std]
#![feature(core_float_math)]

type V = [f32; 3];
type Matrix = [[f32; 4]; 4];
#[repr(C)]
pub struct Shape {
    center: V,
    half: V,
}
#[repr(C)]
pub struct Contact {
    point: V,
    normal: V,
    reserved: [u32; 6],
    depth: f32,
    tail: u32,
}
const _: () = assert!(size_of::<Contact>() == 56);

// Shared with the lifted rectangle clipper and angular contact reducer.
#[repr(C)]
pub struct Scratch {
    half: [f32; 2],
    quad: [[f32; 2]; 4],
    clipped: [[f32; 2]; 8],
    selected: [u32; 8],
}
type Clip = unsafe extern "C" fn(*mut Scratch) -> u32;
type Reduce = unsafe extern "C" fn(*mut Scratch, u32, u32, u32);

type Vertex = [f32; 2];

// 00566260 emits the previous vertex first and then the intersection.
// Strict comparisons and this ordering affect the later angular reduction.
#[inline(always)]
fn clip_side<const AXIS: usize, const LOWER: bool, const LAST: bool>(
    input: &[Vertex],
    output: &mut [Vertex; 8],
    bound: f32,
    edges: &mut u32,
) -> usize {
    let Some(&start) = input.last() else { return 0 };
    let inside = |v: Vertex| {
        if LOWER {
            v[AXIS] > bound
        } else {
            v[AXIS] < bound
        }
    };
    let mut prev = start;
    let mut was_in = inside(prev);
    let mut n = 0;
    let mut completed: usize = 0;
    for &next in input {
        let is_in = inside(next);
        if was_in {
            let Some(slot) = output.get_mut(n) else { break };
            *slot = prev;
            n += 1;
            if n >= 8 {
                break;
            }
        }
        if was_in != is_in {
            let other = 1 - AXIS;
            let t = (bound - prev[AXIS]) / (next[AXIS] - prev[AXIS]);
            let value = t * (next[other] - prev[other]) + prev[other];
            let Some(slot) = output.get_mut(n) else { break };
            *slot = if AXIS == 0 {
                [bound, value]
            } else {
                [value, bound]
            };
            n += 1;
            if n >= 8 {
                break;
            }
        }
        prev = next;
        was_in = is_in;
        completed += 1;
    }
    // The last side has a four-way unrolled loop, followed by a scalar tail.
    // On the eighth emission the guest returns before its loop backedge.
    *edges += if LAST {
        (completed / 4 + completed.saturating_sub(input.len() & !3)) as u32
    } else {
        completed as u32
    };
    n
}

#[no_mangle]
pub extern "C" fn clip_box_face(s: &mut Scratch, edges: &mut u32) -> u32 {
    let [x, y] = s.half;
    let mut tmp = [[0.; 2]; 8];
    let mut n = clip_side::<0, false, false>(&s.quad, &mut tmp, x, edges);
    if n < 8 {
        n = clip_side::<0, true, false>(&tmp[..n], &mut s.clipped, -x, edges);
        if n >= 8 {
            return 8;
        }
        n = clip_side::<1, false, false>(&s.clipped[..n], &mut tmp, y, edges);
        if n < 8 {
            return clip_side::<1, true, true>(&tmp[..n], &mut s.clipped, -y, edges) as u32;
        }
    }
    // At 0056676B the two unrolled copies run only for a temporary result.
    s.clipped = tmp;
    *edges += 2;
    8
}

extern "C" {
    fn atan2(y: f64, x: f64) -> f64;
}

// 00566840 accumulates consecutive edges first, closing the polygon last.
// Keep the signed area and the exact f32 evaluation order of the lift.
fn face_centroid(points: &[Vertex]) -> Vertex {
    let first = points[0];
    if points.len() == 2 {
        return [
            (first[0] + points[1][0]) * 0.5,
            (first[1] + points[1][1]) * 0.5,
        ];
    }
    let mut area = 0.;
    let mut center = [0.; 2];
    let mut a = first;
    for &b in points.iter().skip(1).chain(core::iter::once(&first)) {
        let w = a[0] * b[1] - b[0] * a[1];
        area += w;
        center[0] += (a[0] + b[0]) * w;
        center[1] += (a[1] + b[1]) * w;
        a = b;
    }
    let inv = 1. / (area * 3.);
    [center[0] * inv, center[1] * inv]
}

/// 00566840. Keep the deepest point first, then choose unused vertices
/// nearest to equal angular steps starting from that point.
#[no_mangle]
pub extern "C" fn select_face_contacts(
    s: &mut Scratch,
    count: u32,
    limit: u32,
    deepest: u32,
    edges: &mut u32,
) {
    use core::f32::consts::{PI, TAU};
    if count == 0 || count > 8 || limit == 0 || limit > count || deepest >= count || deepest >= 8 {
        return;
    }
    s.selected[0] = deepest;
    if count == 1 {
        return;
    }
    // One angle loop, plus the four-way unrolled polygon and candidate loops.
    let polygon = if count == 2 {
        0
    } else {
        unrolled_count(count as usize - 1)
    };
    *edges += polygon + count + (limit - 1) * (unrolled_count(count as usize) + 1);
    // A one-contact request cannot use any of the angles.
    if limit == 1 {
        return;
    }
    let points = &s.clipped[..count as usize];
    let [cx, cy] = face_centroid(points);
    let mut angles = [0.; 8];
    for (&[x, y], angle) in points.iter().zip(&mut angles) {
        // The guest uses double atan2 and rounds the result into its f32 window.
        *angle = unsafe { atan2((y - cy) as f64, (x - cx) as f64) } as f32;
    }
    let origin = angles[deepest as usize];
    let step = TAU / limit as f32;
    let mut used = 1u32 << deepest;
    for (offset, dst) in s.selected[1..]
        .iter_mut()
        .take(limit as usize - 1)
        .enumerate()
    {
        let i = offset + 1;
        let mut target = origin + i as f32 * step;
        if target > PI {
            target -= TAU;
        }
        let mut best = f32::INFINITY;
        let mut index = 0;
        for (j, &angle) in angles.iter().take(count as usize).enumerate() {
            if used & (1 << j) != 0 {
                continue;
            }
            let mut distance = (angle - target).abs();
            if distance > PI {
                distance = TAU - distance;
            }
            // The original replaces the winner on equal distance.
            if distance <= best {
                best = distance;
                index = j as u32;
            }
        }
        *dst = index;
        used |= 1 << index;
    }
}

fn add(a: V, b: V) -> V {
    [a[0] + b[0], a[1] + b[1], a[2] + b[2]]
}
fn sub(a: V, b: V) -> V {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
fn scale(a: V, t: f32) -> V {
    [a[0] * t, a[1] * t, a[2] * t]
}
fn neg(a: V) -> V {
    [-a[0], -a[1], -a[2]]
}
fn dot(a: V, b: V) -> f32 {
    (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]
}
fn reverse_dot(a: V, b: V) -> f32 {
    (a[2] * b[2] + a[1] * b[1]) + a[0] * b[0]
}
fn xyz(a: [f32; 4]) -> V {
    [a[0], a[1], a[2]]
}
struct Hull {
    axes: [V; 3],
    center: V,
    half: V,
}
impl Hull {
    fn new(m: &Matrix, s: &Shape) -> Self {
        let mut h = Self {
            axes: [xyz(m[0]), xyz(m[1]), xyz(m[2])],
            center: xyz(m[3]),
            half: s.half,
        };
        h.center = add(h.center, h.rotate(s.center));
        h
    }
    fn rotate(&self, p: V) -> V {
        add(
            add(scale(self.axes[0], p[0]), scale(self.axes[1], p[1])),
            scale(self.axes[2], p[2]),
        )
    }
    fn local(&self, p: V) -> V {
        [
            dot(self.axes[0], p),
            dot(self.axes[1], p),
            dot(self.axes[2], p),
        ]
    }
    fn support(&self, n: V, first: bool) -> V {
        let mut p = self.half;
        for i in 0..3 {
            let d = reverse_dot(n, self.axes[i]);
            if if first { d <= 0. } else { d >= 0. } {
                p[i] = -p[i];
            }
        }
        add(self.center, self.rotate(p))
    }
}
// 0052AC00 uses the double-precision x87 window, then stores float.
fn basis_dot(a: V, b: V) -> f32 {
    ((a[0] as f64 * b[0] as f64 + a[1] as f64 * b[1] as f64) + a[2] as f64 * b[2] as f64) as f32
}

struct Axis {
    code: usize,
    normal: V,
    depth: f32,
}
fn separating_axes(a: &Hull, b: &Hull, edges: &mut u32) -> Option<Axis> {
    let delta = sub(b.center, a.center);
    let p = a.local(delta);
    let q = b.local(delta);
    let mut r = [[0.; 3]; 3];
    for j in 0..3 {
        for i in 0..3 {
            r[j][i] = basis_dot(a.axes[i], b.axes[j]);
        }
    }
    let abs = r.map(|v| v.map(f32::abs));
    let mut best = f32::NEG_INFINITY;
    let mut code = 0;
    let mut flip = false;
    for i in 0..3 {
        let gap = p[i].abs() - (a.half[i] + dot(b.half, [abs[0][i], abs[1][i], abs[2][i]]));
        if gap > 0. {
            return None;
        }
        if gap > best {
            best = gap;
            code = i;
            flip = p[i] < 0.;
        }
    }
    for j in 0..3 {
        let gap = q[j].abs() - (b.half[j] + dot(a.half, abs[j]));
        if gap > 0. {
            return None;
        }
        if gap > best {
            best = gap;
            code = j + 3;
            flip = q[j] < 0.;
        }
    }
    // Bias against edge contacts. Keep the original addition order for
    // the four projected half-extents on each of the nine cross axes.
    let mut threshold = best * 0.99;
    let mut local = [0.; 3];
    let mut length = 1.;
    // The axis indices are compile-time constants, including the cases
    // whose projected half-extents have a different addition order.
    macro_rules! cross_axis {
        ($i:literal, $j:literal $(, $next_threshold:ident)?) => {{
            let i: usize = $i;
            let j: usize = $j;
            let u = (i + 1) % 3;
            let v = (i + 2) % 3;
            let (x, y) = sides(i);
            let (l, h) = sides(j);
            let d = r[j][u] * p[v] - r[j][v] * p[u];
            let ax = a.half[x] * abs[j][y];
            let ay = a.half[y] * abs[j][x];
            let bl = b.half[l] * abs[h][i];
            let bh = b.half[h] * abs[l][i];
            let radius = if i == 1 || (i == 2 && j == 1) {
                ((ax + bl) + ay) + bh
            } else {
                ((ax + ay) + bl) + bh
            };
            let gap = d.abs() - radius;
            if gap > 0. {
                return None;
            }
            let len = core::f32::math::sqrt(r[j][u] * r[j][u] + r[j][v] * r[j][v]);
            if len > 1e-19 && threshold * len < gap {
                best = gap / len;
                $($next_threshold = best;)?
                length = len;
                code = 8 + i * 4 + j;
                flip = d < 0.;
                local[i] = 0.;
                local[u] = -r[j][v];
                local[v] = r[j][u];
            }
        }};
    }
    cross_axis!(0, 0, threshold);
    cross_axis!(0, 1, threshold);
    cross_axis!(0, 2, threshold);
    cross_axis!(1, 0, threshold);
    cross_axis!(1, 1, threshold);
    cross_axis!(1, 2, threshold);
    cross_axis!(2, 0, threshold);
    cross_axis!(2, 1, threshold);
    // The final axis has no successor that needs the updated threshold.
    cross_axis!(2, 2);
    // The final axis can fall through instead of taking the backward jump.
    *edges += if code < 6 {
        2
    } else if code == 18 {
        0
    } else {
        1
    };
    let n = if code < 3 {
        a.axes[code]
    } else if code < 6 {
        b.axes[code - 3]
    } else {
        scale(a.rotate(local), 1. / length)
    };
    Some(Axis {
        code,
        normal: if flip { neg(n) } else { n },
        depth: -best,
    })
}
fn edge_point(a: &Hull, b: &Hull, hit: &Axis) -> V {
    let pa = a.support(hit.normal, true);
    let pb = b.support(hit.normal, false);
    let u = a.axes[((hit.code - 8) / 4).min(2)];
    let v = b.axes[(hit.code % 4).min(2)];
    let cos = dot(u, v);
    let denom = 1. - cos * cos;
    let (s, t) = if denom <= 0.0001 {
        (0., 0.)
    } else {
        let d = sub(pb, pa);
        let x = (d[2] * u[2] + d[0] * u[0]) + d[1] * u[1];
        let y = -dot(d, v);
        let inv = 1. / denom;
        ((y * cos + x) * inv, (x * cos + y) * inv)
    };
    scale(add(add(pa, scale(u, s)), add(pb, scale(v, t))), 0.5)
}
fn sides(i: usize) -> (usize, usize) {
    match i {
        0 => (1, 2),
        1 => (0, 2),
        _ => (0, 1),
    }
}
fn unrolled_count(n: usize) -> u32 {
    (n / 4 + n % 4) as u32
}

/// # Safety
/// Both transforms and local boxes must be valid and finite. Output holds
/// at least limit (1..=8) contacts, separate from scratch, inputs and the
/// guest edge count. Inputs must use orthonormal axes and positive half-sizes.
/// Scratch is initialized. Optional guest callbacks run synchronously
/// on that scratch for comparison with 00566260 and 00566840.
#[no_mangle]
pub unsafe extern "C" fn collide_oriented_boxes(
    ma: &Matrix,
    mb: &Matrix,
    sa: &Shape,
    sb: &Shape,
    out: *mut Contact,
    limit: u32,
    scratch: *mut Scratch,
    clip: Option<Clip>,
    reduce: Option<Reduce>,
    edges: &mut u32,
) -> u32 {
    let a = Hull::new(ma, sa);
    let b = Hull::new(mb, sb);
    *edges += 3;
    let Some(hit) = separating_axes(&a, &b, edges) else {
        return 0;
    };
    let normal = neg(hit.normal);
    if hit.code >= 8 {
        (*out).point = edge_point(&a, &b, &hit);
        (*out).normal = normal;
        (*out).depth = hit.depth;
        return 1;
    }
    let (reference, incident, n) = if hit.code < 3 {
        (&a, &b, hit.normal)
    } else {
        (&b, &a, normal)
    };
    let local = incident.local(n);
    let [x, y, z] = local.map(f32::abs);
    let face = if y > x {
        if y > z {
            1
        } else {
            2
        }
    } else if x > z {
        0
    } else {
        2
    };
    let (u, v) = sides(face);
    let i = hit.code % 3;
    let (j, k) = sides(i);
    let offset = if local[face] < 0. {
        incident.half[face]
    } else {
        -incident.half[face]
    };
    let center = add(
        sub(incident.center, reference.center),
        scale(incident.axes[face], offset),
    );
    let r = reference.axes[j];
    let s = reference.axes[k];
    let p = incident.axes[u];
    let q = incident.axes[v];
    let cx = reverse_dot(center, r);
    let cy = reverse_dot(center, s);
    let (xx, xy, yx, yy) = (
        reverse_dot(r, p),
        reverse_dot(r, q),
        reverse_dot(s, p),
        reverse_dot(s, q),
    );
    let (px, py) = (xx * incident.half[u], yx * incident.half[u]);
    let (qx, qy) = (xy * incident.half[v], yy * incident.half[v]);
    (*scratch).half = [reference.half[j], reference.half[k]];
    (*scratch).quad = [
        [cx - px - qx, cy - py - qy],
        [cx - px + qx, cy - py + qy],
        [qx + px + cx, qy + py + cy],
        [px + cx - qx, py + cy - qy],
    ];
    let count = match clip {
        Some(guest) => guest(scratch),
        None => clip_box_face(&mut *scratch, edges),
    } as usize;
    if count == 0 || count > 8 {
        return 0;
    }
    *edges += 16 + unrolled_count(count); // eight trivial constructors and destructors
    let inv = 1. / (xx * yy - yx * xy);
    let (xx, xy, yx, yy) = (xx * inv, xy * inv, yx * inv, yy * inv);
    let mut points = [[0.; 3]; 8];
    let mut depths = [0.; 8];
    let mut kept = 0;
    for idx in 0..count {
        let pair = (*scratch).clipped[idx];
        let (x, y) = (pair[0] - cx, pair[1] - cy);
        let point = add(
            add(center, scale(p, x * yy - xy * y)),
            scale(q, xx * y - x * yx),
        );
        let depth = reference.half[i] - reverse_dot(n, point);
        if depth >= 0. && kept < 8 {
            points[kept] = point;
            depths[kept] = depth;
            (*scratch).clipped[kept] = pair;
            kept += 1;
        }
    }
    let take = kept.min(limit as usize).min(8);
    if kept > take {
        let mut deepest = 0;
        for idx in 1..kept.min(8) {
            if depths[idx] > depths[deepest] {
                deepest = idx;
            }
        }
        *edges += unrolled_count(kept - 1);
        match reduce {
            Some(guest) => guest(scratch, kept as u32, limit, deepest as u32),
            None => select_face_contacts(&mut *scratch, kept as u32, limit, deepest as u32, edges),
        }
    }
    *edges += unrolled_count(take);
    for idx in 0..take {
        let src = if kept > take {
            (*scratch).selected[idx] as usize
        } else {
            idx
        };
        if src >= kept || src >= 8 {
            return 0;
        }
        let c = out.add(idx);
        (*c).point = add(reference.center, points[src]);
        (*c).normal = normal;
        (*c).depth = depths[src];
    }
    take as u32
}

/// 005691C0. Only a mixed pair uses the two child boxes. Two compound
/// bodies, like two simple bodies, collide using their parent boxes.
///
/// # Safety
/// Guest offsets a and b identify aligned bodies in ram, with transforms
/// at +0, flags at +0xb8 and a valid shape descriptor offset at +0xbc.
/// Each descriptor embeds a Shape at +8. For the sole compound body its
/// word at +4 addresses two consecutive Shapes. The same geometry and
/// disjointness rules as collide_oriented_boxes apply. Output has room
/// for eight contacts. Supported guest limits are 1, 2, 4 and 8.
#[no_mangle]
pub unsafe extern "C" fn collide_vehicle_pair(
    ram: *const u8,
    a: u32,
    b: u32,
    out: *mut Contact,
    limit: u32,
    scratch: *mut Scratch,
    edges: &mut u32,
) -> u32 {
    let a = ram.add(a as usize);
    let b = ram.add(b as usize);
    let descriptor = |body: *const u8| ram.add(*body.add(0xbc).cast::<u32>() as usize);
    let children = |desc: *const u8| ram.add(*desc.add(4).cast::<u32>() as usize).cast::<Shape>();
    let da = descriptor(a);
    let db = descriptor(b);
    let sa = da.add(8).cast::<Shape>();
    let sb = db.add(8).cast::<Shape>();
    let mut collide = |x: *const Shape, y: *const Shape, dst, budget| {
        collide_oriented_boxes(
            &*a.cast(),
            &*b.cast(),
            &*x,
            &*y,
            dst,
            budget,
            scratch,
            None,
            None,
            edges,
        )
    };
    let split_a = *a.add(0xb8) & 0x80 != 0;
    let split_b = *b.add(0xb8) & 0x80 != 0;
    if split_a == split_b {
        return collide(sa, sb, out, limit);
    }
    let budget = if limit == 8 { 4 } else { limit };
    let (x, y) = if split_a {
        (children(da), sb)
    } else {
        (sa, children(db))
    };
    let n = collide(x, y, out, budget);
    n + collide(
        x.add(split_a as usize),
        y.add(split_b as usize),
        out.add(n as usize),
        budget,
    )
}

type Register = unsafe extern "C" fn(u32, u32, u32, u32);
struct Guest(*mut u8);
impl Guest {
    // All offsets refer to the caller's single guest allocation.
    unsafe fn read<T: Copy>(&self, offset: u32) -> T {
        self.0.add(offset as usize).cast::<T>().read()
    }
    unsafe fn word(&self, offset: u32) -> u32 {
        self.read(offset)
    }
    unsafe fn put<T>(&self, offset: u32, value: T) {
        self.0.add(offset as usize).cast::<T>().write(value);
    }
    unsafe fn bodies(&self, pair: u32) -> (u32, u32) {
        let body = |slot| self.word((self.word(slot) & !1) + 0x6c);
        (body(pair + 4), body(pair + 16))
    }
    unsafe fn velocity(&self, body: u32, point: V) -> V {
        let [x, y, z] = sub(point, self.read(body + 0x30));
        let [a, b, c]: V = self.read(body + 0xe0);
        add(
            [b * z - c * y, c * x - a * z, a * y - b * x],
            self.read(body + 0xd0),
        )
    }
}

fn pair_budget(count: u32, reduced: bool) -> u32 {
    match (reduced, count) {
        (true, 0..=16) => 4,
        (true, 17..=32) => 2,
        (false, 0..=16) => 8,
        (false, 17..=48) => 4,
        (false, 49..=96) => 2,
        _ => 1,
    }
}

/// 005692B0, active vehicle pairs. Return zero before any mutation when
/// terrain, wakeup, impulse handling or game callbacks require the guest.
///
/// # Safety
/// ram contains a valid 32-bit world, circular body list, tagged pair
/// references and contact pool. All pair bodies satisfy collide_vehicle_pair.
/// tmp is eight initialized contacts at the guest frame's original offset.
/// scratch and edges are separate. register implements guest 0056A850
/// synchronously and must not change the body list or pair descriptors.
#[no_mangle]
pub unsafe extern "C" fn process_vehicle_contacts(
    ram: *mut u8,
    world: u32,
    tmp: *mut Contact,
    scratch: *mut Scratch,
    register: Register,
    edges: &mut u32,
) -> u32 {
    let g = Guest(ram);
    let list = world + 0x8dc;
    let first = g.word(list + 4);
    let mut node = first;
    while node != list {
        let body = g.word(node + 8);
        let flags = g.word(body + 0xb8);
        if flags & 0x40 != 0 || flags & 0x20002 == 2 || g.word(body + 0x154) != 0 {
            return 0;
        }
        node = g.word(node + 4);
    }
    if process_vehicle_pairs(ram, world, tmp, scratch, register, edges) == 0 {
        return 0;
    }
    g.put(world + 0x8f0, g.word(world + 0x8ec));
    node = first;
    while node != list {
        let body = g.word(node + 8);
        g.put(body + 0xb8, g.word(body + 0xb8) & !0x800);
        *edges += 2;
        node = g.word(node + 4);
    }
    1
}

/// Pair pass only. The caller resumes 005692B0 at 00569D75 for terrain
/// and body-list processing, or at the original pair loop on rejection.
///
/// # Safety
/// Same guest layout and callback requirements as process_vehicle_contacts.
#[no_mangle]
pub unsafe extern "C" fn process_vehicle_pairs(
    ram: *mut u8,
    world: u32,
    tmp: *mut Contact,
    scratch: *mut Scratch,
    register: Register,
    edges: &mut u32,
) -> u32 {
    let g = Guest(ram);
    let start = g.word(world + 0x904);
    let end = g.word(world + 0x908);
    if g.word(world + 0x2074c) != 0 || end < start || (end - start) & 3 != 0 {
        return 0;
    }
    let mut pos = start;
    while pos != end {
        let (a, b) = g.bodies(g.word(pos));
        if (g.word(a + 0xb8) | g.word(b + 0xb8)) & 0x140 != 0 {
            return 0;
        }
        pos += 4;
    }
    let limit = pair_budget((end - start) / 4, g.word(world + 0x20748) & 1 != 0);
    pos = start;
    while pos != end {
        let pair = g.word(pos);
        let (a, b) = g.bodies(pair);
        g.put(pair, 0u32);
        let n = collide_vehicle_pair(ram, a, b, tmp, limit, scratch, edges);
        for i in 0..n {
            let contact = &mut *tmp.add(i as usize);
            let va = g.velocity(a, contact.point);
            let vb = g.velocity(b, contact.point);
            contact.reserved = [
                va[0].to_bits(),
                va[1].to_bits(),
                va[2].to_bits(),
                vb[0].to_bits(),
                vb[1].to_bits(),
                vb[2].to_bits(),
            ];
            let [x, y, z] = sub(va, vb);
            let [nx, ny, nz] = contact.normal;
            let speed = (z * nz + x * nx) + y * ny;
            let count = g.word(world + 0xf714);
            if speed.abs() > 0.01 && count < 1024 {
                let dst = world + 0x914 + count * 56;
                core::ptr::copy_nonoverlapping(contact, ram.add(dst as usize).cast(), 1);
                register(world, a, b, dst);
                g.put(world + 0xf714, count + 1);
            }
        }
        if g.word(a + 0xb8) & 0x8000 != 0 {
            g.put(b + 0x114, 0u16);
        }
        if g.word(b + 0xb8) & 0x8000 != 0 {
            g.put(a + 0x114, 0u16);
        }
        *edges += 1 + n;
        pos += 4;
    }
    1
}
