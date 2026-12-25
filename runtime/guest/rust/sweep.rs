//! FlatOut2.exe 005639E0. Sweep a sphere through the wheel candidate list.
#![no_std]
#![feature(core_intrinsics)]
#![allow(internal_features)]

type V = [f32; 3];
type D = [f64; 3];

#[repr(C)]
pub struct Triangle {
    surface: u32,
    mask: u32,
    flags: u32,
    padding: u32,
    a: V,
    aw: f32,
    b: V,
    bw: f32,
    c: V,
    cw: f32,
}
#[repr(C)]
pub struct Motion {
    start: V,
    delta: V,
}
#[repr(C)]
pub struct Hit {
    point: V,
    normal: V,
    face: V,
    surface: u8,
}
#[repr(C)]
#[derive(Clone, Copy)]
struct Plane {
    raw: V,
    unit: V,
    inverse: f32,
    offset: f32,
}
#[repr(C)]
pub struct PlaneCache {
    valid: u64,
    planes: [core::mem::MaybeUninit<Plane>; 64],
}
const _: () = assert!(size_of::<Triangle>() == 64 && size_of::<PlaneCache>() == 2056);

#[inline(always)]
fn sub(a: V, b: V) -> V {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
#[inline(always)]
fn cross([x, y, z]: V, [a, b, c]: V) -> V {
    [y * c - z * b, z * a - x * c, x * b - y * a]
}
#[inline(always)]
fn dot(a: V, b: V) -> f32 {
    (a[1] * b[1] + a[2] * b[2]) + a[0] * b[0]
}
#[inline(always)]
fn len2([x, y, z]: V) -> f32 {
    (x * x + y * y) + z * z
}
#[inline(always)]
fn normalize(a: V) -> V {
    let k = 1. / core::intrinsics::sqrtf32(len2(a));
    a.map(|x| x * k)
}
#[inline(always)]
fn spill(x: f64) -> f64 {
    x as f32 as f64
}
#[inline(always)]
fn diff(a: V, b: V) -> D {
    core::array::from_fn(|i| a[i] as f64 - b[i] as f64)
}
#[inline(always)]
fn dot64(a: D, b: D) -> f64 {
    (a[2] * b[2] + a[1] * b[1]) + a[0] * b[0]
}
#[inline(always)]
fn len64([x, y, z]: D) -> f64 {
    (x * x + y * y) + z * z
}

// 005291D0. Preserve x87 spills and the backward branch at 005292F5.
fn inside_face(t: &Triangle, p: V, edges: &mut u32) -> bool {
    let d = sub(t.b, t.a).map(f64::from);
    let u = diff(t.c, t.a);
    let v = diff(p, t.a);
    let ud = spill((u[2] * d[2] + u[0] * d[0]) + u[1] * d[1]);
    let uu = spill(dot64(u, u));
    let vd = spill(dot64(v, d));
    let vu = spill(dot64(v, u));
    let s = vd * uu - vu * ud;
    if s < 0. {
        return false;
    }
    let dd = (d[2] * d[2] + d[0] * d[0]) + d[1] * d[1];
    let b = vu * dd - vd * ud;
    if b < 0. {
        return false;
    }
    *edges = edges.wrapping_add(1);
    uu * dd - ud * ud >= spill(s) + b
}

// 005298B0. Intersection with the edge cylinder, then its start vertex.
fn sweep_edge(a: V, delta: V, m: &Motion, radius: f32, best: &mut f32, out: &mut V) -> bool {
    let d = diff(m.start, a);
    let e = delta.map(f64::from);
    let v = m.delta.map(f64::from);
    let dv = spill(dot64(d, v));
    let dd = spill(dot64(d, d));
    let ve = spill(dot64(v, e));
    let ee = spill(len64(e));
    let vv = spill(len64(v));
    let qa = spill(ve * ve - vv * ee);
    let r = radius as f64;
    if qa.abs() >= 0.0001f32 as f64 {
        let de = dot64(d, e);
        let b = 2. * (ve * de - ee * dv);
        let c = ((ee * r) * r + de * de) - ee * dd;
        let disc = b * spill(b) - 4. * (c * qa);
        if !(disc > 0.) {
            return false;
        }
        let root = core::intrinsics::sqrtf64(disc);
        let inv = 0.5 / qa;
        let mut t = spill((root - spill(b)) * inv);
        let other = (-spill(b) - root) * inv;
        if t >= other {
            t = spill(other)
        }
        if !(t >= 0. && t < *best as f64) {
            return false;
        }
        let p = [
            spill((t * v[0] + m.start[0] as f64) - a[0] as f64),
            (t * v[1] + m.start[1] as f64) - a[1] as f64,
            spill(t * v[2] + m.start[2] as f64) - a[2] as f64,
        ];
        let along = dot64(p, e);
        if along >= 0. && spill(along) <= ee {
            let k = spill(along) / ee;
            *best = t as f32;
            *out = core::array::from_fn(|i| (k * e[i] + a[i] as f64) as f32);
            return true;
        }
    }
    let b = 2. * dv;
    let disc = b * spill(b) - 4. * ((dd - r * r) * vv);
    if !(disc > 0.) {
        return false;
    }
    let root = spill(core::intrinsics::sqrtf64(disc));
    let inv = spill(0.5 / vv);
    let mut t = (root - spill(b)) * inv;
    let other = spill((-spill(b) - root) * inv);
    if t >= other {
        t = other
    }
    if !(t >= 0. && t < *best as f64) {
        return false;
    }
    *best = t as f32;
    *out = a;
    true
}

// 00529300. Closest point in the seven Voronoi regions of a triangle.
// The original stores the barycentric weights as floats before reconstruction.
fn closest_point(a: V, ab: V, ac: V, p: V, out: &mut V, edges: &mut u32) -> f64 {
    let u = ab.map(f64::from);
    let v = ac.map(f64::from);
    let q = diff(a, p);
    let aa = spill(len64(u));
    let bb = spill(dot64(u, v));
    let cc = spill(len64(v));
    let dd = spill(dot64(q, u));
    let ee = spill((q[0] * v[0] + q[2] * v[2]) + q[1] * v[1]);
    let f = (q[2] * q[2] + q[0] * q[0]) + q[1] * q[1];
    let det = spill((cc * aa - bb * bb).abs());
    let mut s = spill(ee * bb - dd * cc);
    let mut t = dd * bb - ee * aa;
    let mut distance = f;
    let mut evaluate = false;
    let denom = (aa - 2. * bb) + cc;
    // Clamp a coordinate to the corresponding edge of the simplex.
    let axis = |d: f64, l: f64| {
        if d >= 0. {
            (0., f)
        } else if -d >= l {
            (1., (f + 2. * d) + l)
        } else {
            let w = -(d / l);
            (spill(w), f + w * d)
        }
    };
    if s + t <= det {
        if s < 0. {
            if t < 0. && dd < 0. {
                t = 0.;
                (s, distance) = axis(dd, aa);
            } else {
                s = 0.;
                (t, distance) = axis(ee, cc);
            }
        } else if t < 0. {
            *edges = edges.wrapping_add(1);
            t = 0.;
            (s, distance) = axis(dd, aa);
        } else {
            let inv = 1. / det;
            s = spill(s * inv);
            t = spill(t * inv);
            evaluate = true;
        }
    } else if s < 0. {
        let x = spill(dd + bb);
        let y = ee + cc;
        if y > x {
            if y - x >= denom {
                s = 1.;
                t = 0.;
                distance = (f + 2. * dd) + aa;
            } else {
                s = spill((y - x) / denom);
                t = spill(1. - s);
                evaluate = true;
            }
        } else {
            s = 0.;
            (t, distance) = axis(ee, cc);
        }
    } else if t < 0. {
        let x = spill(ee + bb);
        let y = dd + aa;
        if y > x {
            if y - x >= denom {
                s = 0.;
                t = 1.;
                distance = (f + 2. * ee) + cc;
            } else {
                t = spill((y - x) / denom);
                s = spill(1. - t);
                evaluate = true;
            }
        } else {
            t = 0.;
            (s, distance) = axis(dd, aa);
        }
    } else {
        let n = spill(((ee + cc) - bb) - dd);
        if n <= 0. {
            s = 0.;
            t = 1.;
            distance = (f + 2. * ee) + cc;
        } else {
            *edges = edges.wrapping_add(1);
            if n >= denom {
                s = 1.;
                t = 0.;
                distance = (f + 2. * dd) + aa;
            } else {
                s = spill(n / denom);
                t = spill(1. - s);
                evaluate = true;
            }
        }
    }
    if evaluate {
        distance = f + (((t * cc + s * bb) + 2. * ee) * t + ((t * bb + s * aa) + 2. * dd) * s);
    }
    *out = core::array::from_fn(|i| ((s * u[i] + t * v[i]) + a[i] as f64) as f32);
    distance.abs()
}

// 00563FF0. A stationary probe stops at the first touching triangle.
fn stationary(
    tris: &[Triangle],
    m: &Motion,
    r: f32,
    hit: &mut Hit,
    want_normal: bool,
    edges: &mut u32,
) -> bool {
    for t in tris {
        let ab = sub(t.b, t.a);
        let ac = sub(t.c, t.a);
        if closest_point(t.a, ab, ac, m.start, &mut hit.point, edges) <= (r * r) as f64 {
            hit.face = normalize(cross(ab, ac));
            hit.surface = t.surface as u8;
            if want_normal {
                let d = sub(m.start, hit.point);
                hit.normal = if len2(d) > 1e-6 {
                    normalize(d)
                } else {
                    hit.face
                };
            }
            return true;
        }
        *edges = edges.wrapping_add(1);
    }
    false
}

#[inline(always)]
fn make_plane(raw: V, a: V, r: f32) -> Plane {
    let len = dot(raw, raw);
    let half = len * 0.5;
    let seed = f32::from_bits(0x5f3759dfu32.wrapping_sub(len.to_bits() >> 1));
    let k = (1.5 - (seed * half) * seed) * seed;
    let inverse = (1.5 - (half * k) * k) * k;
    let unit = raw.map(|v| v * inverse);
    let offset = ((unit[2] * a[2] + unit[1] * a[1]) + unit[0] * a[0]) + r;
    Plane {
        raw,
        unit,
        inverse,
        offset,
    }
}

/// # Safety
/// Caller provides initialized, aligned disjoint buffers. Cache valid bits are cleared
/// once per 0042BCC0 and reused only for the same triangles and radius.
/// The lifted caller initializes the hit buffer and supplies finite values.
#[no_mangle]
pub unsafe extern "C" fn sweep_wheel_sphere(
    triangles: *const Triangle,
    count: usize,
    m: &Motion,
    r: f32,
    best: &mut f32,
    hit: &mut Hit,
    want_normal: u32,
    cache: &mut PlaneCache,
    edges: &mut u32,
) -> i32 {
    if count > 64 {
        return -1;
    }
    let tris = core::slice::from_raw_parts(triangles, count);
    if len2(m.delta) < 0.001 {
        if stationary(tris, m, r, hit, want_normal != 0, edges) {
            *best = 0.;
            return 1;
        }
        return 0;
    }
    let mut found = false;
    let mut edge_hit = false;
    let mut time = *best;
    for (i, t) in tris.iter().enumerate() {
        *edges = edges.wrapping_add(1);
        let bit = 1u64 << i;
        let slot = cache.planes.get_unchecked_mut(i).as_mut_ptr();
        let ab = sub(t.b, t.a);
        let ac = sub(t.c, t.a);
        let raw = if cache.valid & bit != 0 {
            (*slot).raw
        } else {
            cross(ab, ac)
        };
        let speed = dot(raw, m.delta);
        if speed >= 0. {
            continue;
        }
        if cache.valid & bit == 0 {
            slot.write(make_plane(raw, t.a, r));
            cache.valid |= bit;
        }
        let slot = &*slot;
        let n = slot.unit;
        let f = (slot.offset - dot(n, m.start)) / (slot.inverse * speed);
        if f < 0. || f >= time {
            continue;
        }
        let p = core::array::from_fn(|j| (f * m.delta[j] + m.start[j]) + (-r) * n[j]);
        if inside_face(t, p, edges) {
            time = f;
            hit.point = p;
            hit.normal = n;
            edge_hit = false;
        } else {
            let mut ok = false;
            if t.mask & 1 == 0 {
                ok |= sweep_edge(t.a, ab, m, r, &mut time, &mut hit.point);
            }
            if t.mask & 2 == 0 {
                ok |= sweep_edge(t.b, sub(t.c, t.b), m, r, &mut time, &mut hit.point);
            }
            if t.mask & 4 == 0 {
                ok |= sweep_edge(t.c, ac.map(|x| -x), m, r, &mut time, &mut hit.point);
            }
            if !ok {
                continue;
            }
            edge_hit = true;
        }
        hit.face = n;
        hit.surface = t.surface as u8;
        found = true;
    }
    *best = time;
    if edge_hit && want_normal != 0 {
        hit.normal = normalize(core::array::from_fn(|j| {
            (time * m.delta[j] + m.start[j]) - hit.point[j]
        }));
    }
    found as i32
}
