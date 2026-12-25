//! Triangle contacts for FlatOut2.exe @ 0x00571080, with depth from 0x00570910.
//! Preserve the float x87 window's operation order and the polygon winding.
#![no_std]
#![feature(core_float_math)]
#![cfg_attr(
    all(target_arch = "arm", target_feature = "neon"),
    feature(portable_simd, stdarch_arm_neon_intrinsics)
)]

use core::f32::math::sqrt;

type Point = [f32; 3];
type Triangle = [Point; 3];
type Matrix = [f32; 15];
const EMPTY: Point = [0.; 3];

#[repr(C)]
pub struct Polygon {
    vertices: [Point; 10],
    original: Triangle,
}

#[repr(C)]
pub struct Contact {
    world: Point,
    normal: Point,
    velocity: Point,
    local: Point,
    depth: f32,
    surface: u32,
}
const _: () = assert!(size_of::<Contact>() == 56 && size_of::<Polygon>() == 156);

fn dot(a: Point, b: Point) -> f32 {
    (a[2] * b[2] + a[1] * b[1]) + a[0] * b[0]
}
fn sub(a: Point, b: Point) -> Point {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
fn cross(a: Point, b: Point) -> Point {
    [
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    ]
}
fn face_normal([a, b, c]: Triangle) -> Point {
    cross(sub(b, a), sub(c, a))
}

#[cfg(all(target_arch = "arm", target_feature = "neon"))]
#[inline(always)]
fn all_lanes(mask: core::simd::mask32x4) -> bool {
    let result: u32;
    unsafe {
        // A mask lane is zero or all ones. Reduce in NEON and transfer only
        // the final predicate, without packing the four lanes into a bitmask.
        let lanes: core::arch::arm::int32x4_t = core::mem::transmute(mask.to_simd());
        core::arch::asm!(
            "vpmin.u32 {pair}, {lanes:e}, {lanes:f}",
            "vpmin.u32 {pair}, {pair}, {pair}",
            "vmov.32 {result}, {pair}[0]",
            lanes = in(qreg) lanes, pair = out(dreg) _, result = out(reg) result,
            options(pure, nomem, nostack, preserves_flags),
        );
    }
    result != 0
}
#[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
#[inline(always)]
fn transform_point(p: Point, m: &Matrix) -> Point {
    let axis = |i: usize| ((p[0] * m[i] + p[1] * m[i + 4]) + p[2] * m[i + 8]) + m[i + 12];
    [axis(0), axis(1), axis(2)]
}
#[cfg(all(target_arch = "arm", target_feature = "neon"))]
#[inline(always)]
fn transform_point(p: Point, m: &Matrix) -> Point {
    use core::simd::f32x4;
    // The last column ends at byte 60. Never load a sixteenth float.
    let col = |i: usize| {
        if i == 12 {
            f32x4::from_array([m[12], m[13], m[14], 0.])
        } else {
            f32x4::from_slice(&m[i..i + 4])
        }
    };
    let v = col(0) * f32x4::splat(p[0])
        + col(4) * f32x4::splat(p[1])
        + col(8) * f32x4::splat(p[2])
        + col(12);
    [v[0], v[1], v[2]]
}
#[cfg(all(target_arch = "arm", target_feature = "neon"))]
fn remaining_mask(points: &[Point], half: Point) -> u8 {
    use core::simd::{cmp::SimdPartialOrd, f32x4};
    let vec = |[x, y, z]: Point| f32x4::from_array([x, y, z, 0.]);
    let h = vec(half);
    let mut upper = core::simd::mask32x4::splat(false);
    let mut lower = upper;
    for &p in points {
        let q = vec(p);
        upper |= q.simd_gt(h);
        lower |= q.simd_lt(-h);
    }
    upper.to_bitmask() as u8 | ((lower.to_bitmask() as u8) << 3)
}
#[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
fn remaining_mask(points: &[Point], half: Point) -> u8 {
    points
        .iter()
        .fold(0, |bits, &v| bits | outside_mask(v, half))
}
#[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
fn outside_mask(p: Point, half: Point) -> u8 {
    let mut mask = 0;
    for i in 0..3 {
        if p[i] > half[i] {
            mask |= 1 << i
        }
        if p[i] < -half[i] {
            mask |= 8 << i
        }
    }
    mask
}

#[cfg(all(target_arch = "arm", target_feature = "neon"))]
#[inline(always)]
fn mask_bytes(mask: core::simd::mask32x4) -> u32 {
    let result: u32;
    unsafe {
        let lanes: core::arch::arm::int32x4_t = core::mem::transmute(mask.to_simd());
        // The four lane bytes end up in the low word. The upper half of the
        // temporary after the first narrowing does not contribute to it.
        core::arch::asm!(
            "vmovn.i32 {packed:e}, {lanes}",
            "vmovn.i16 {packed:e}, {packed}",
            "vmov.32 {result}, {packed:e}[0]",
            lanes = in(qreg) lanes, packed = out(qreg) _, result = out(reg) result,
            options(pure, nomem, nostack, preserves_flags),
        );
    }
    result
}

// A skipped plane must not rotate the polygon. For visited planes emit
// the intersection first, then the second endpoint if it is inside.
fn clip_plane<const UPPER: bool>(
    input: &[Point],
    output: &mut [Point; 10],
    axis: usize,
    limit: f32,
) -> Option<usize> {
    let outside = |v: f32| if UPPER { v > limit } else { v < limit };
    let mut used = 0;
    let first = input.first()?;
    let mut a = first;
    let mut start = *first.get(axis)?;
    let mut start_outside = outside(start);
    for i in 1..=input.len() {
        // The last iteration closes the polygon without changing its winding.
        let b = input.get(i).unwrap_or(first);
        let end = b[axis];
        let end_outside = outside(end);
        if start_outside != end_outside {
            let t = (limit - start) / (end - start);
            #[cfg(all(target_arch = "arm", target_feature = "neon"))]
            let hit = {
                use core::simd::{f32x4, num::SimdFloat};
                let vector = |[x, y, z]: Point| f32x4::from_array([x, y, z, 0.]);
                let (a, b) = (vector(*a), vector(*b));
                let hit = (b - a) * f32x4::splat(t) + a;
                // The padding lane is zero for finite t. A non-finite t
                // also makes the XYZ results non-finite.
                if !all_lanes(hit.is_finite()) {
                    return None;
                }
                [hit[0], hit[1], hit[2]]
            };
            #[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
            let hit = {
                let hit: Point = core::array::from_fn(|i| (b[i] - a[i]) * t + a[i]);
                if !hit.into_iter().all(f32::is_finite) {
                    return None;
                }
                hit
            };
            *output.get_mut(used)? = hit;
            used += 1;
        }
        if !end_outside {
            *output.get_mut(used)? = *b;
            used += 1;
        }
        a = b;
        start = end;
        start_outside = end_outside;
    }
    Some(used)
}

/// FlatOut2.exe @ 0x00571123..0x00571B83 within 0x00571080.
/// None requests the original path for exceptional geometry.
#[inline(always)]
fn clip_triangle_to_box(
    polygon: &mut core::mem::MaybeUninit<Polygon>,
    triangle: Triangle,
    matrix: &Matrix,
    half: Point,
) -> Option<usize> {
    #[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
    let (p, mask) = {
        if !half.iter().all(|&x| x.is_finite() && x >= 0.) {
            return None;
        }
        let p = triangle.map(|v| transform_point(v, matrix));
        let mut mask = 0u8;
        let mut rejected = false;
        for axis in 0..3 {
            let (a, b, c) = (p[0][axis], p[1][axis], p[2][axis]);
            let t = half[axis];
            if a.abs() <= t && b.abs() <= t && c.abs() <= t {
                continue;
            }
            // Validate every coordinate even after finding a separating axis.
            if !a.is_finite() || !b.is_finite() || !c.is_finite() {
                return None;
            }
            if rejected {
                continue;
            }
            if (a > t && b > t && c > t) || (a < -t && b < -t && c < -t) {
                rejected = true;
                continue;
            }
            if a > t || b > t || c > t {
                mask |= 1 << axis;
            }
            if a < -t || b < -t || c < -t {
                mask |= 8 << axis;
            }
        }
        if rejected {
            return Some(0);
        }
        (p, mask)
    };
    #[cfg(all(target_arch = "arm", target_feature = "neon"))]
    let (p, mask) = {
        use core::simd::{cmp::SimdPartialOrd, f32x4, num::SimdFloat};
        let [a, b, c] = triangle;
        let p = [
            transform_point(a, matrix),
            transform_point(b, matrix),
            transform_point(c, matrix),
        ];

        let vec = |[x, y, z]: Point| f32x4::from_array([x, y, z, 0.]);
        let h = vec(half);
        let [a, b, c] = [vec(p[0]), vec(p[1]), vec(p[2])];
        let valid = h.simd_ge(f32x4::splat(0.))
            & h.is_finite()
            & a.is_finite()
            & b.is_finite()
            & c.is_finite();
        if !all_lanes(valid) {
            return None;
        }
        // A bit shared by all vertices rejects the triangle. Otherwise the
        // union identifies the clipping planes, upper XYZ then lower XYZ.
        let mut mask = 0u8;
        let inside = a.abs().simd_le(h) & b.abs().simd_le(h) & c.abs().simd_le(h);
        if !all_lanes(inside) {
            let (u, v, w) = (a.simd_gt(h), b.simd_gt(h), c.simd_gt(h));
            let (l, m, n) = (a.simd_lt(-h), b.simd_lt(-h), c.simd_lt(-h));
            if !all_lanes(!((u & v & w) | (l & m & n))) {
                return Some(0);
            }
            mask = (u | v | w).to_bitmask() as u8 | (((l | m | n).to_bitmask() as u8) << 3);
        }
        (p, mask)
    };
    let normal = face_normal(p);
    let distance = dot(p[0], normal);
    let radius = dot(normal.map(f32::abs), half);
    if !distance.is_finite() || !radius.is_finite() {
        return None;
    }
    if distance.abs() > radius {
        return Some(0);
    }
    let polygon = polygon.write(Polygon {
        original: p,
        vertices: [
            p[0], p[1], p[2], EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY,
        ],
    });
    if mask == 0 {
        return Some(3);
    }
    clip_remaining(polygon, mask, half)
}
// Keep the second vertex buffer off the stack for fully contained triangles.
#[inline(never)]
fn clip_remaining(polygon: &mut Polygon, mut mask: u8, half: Point) -> Option<usize> {
    let mut scratch = [EMPTY; 10];
    let mut count = 3;
    let mut in_scratch = false;
    while mask != 0 {
        let plane = mask.trailing_zeros() as usize;
        let axis = plane % 3;
        let upper = plane < 3;
        let limit = if upper { half[axis] } else { -half[axis] };
        let (src, dst) = if in_scratch {
            (&scratch, &mut polygon.vertices)
        } else {
            (&polygon.vertices, &mut scratch)
        };
        count = if upper {
            clip_plane::<true>(src.get(..count)?, dst, axis, limit)?
        } else {
            clip_plane::<false>(src.get(..count)?, dst, axis, limit)?
        };
        if count == 0 {
            return Some(0);
        }
        in_scratch = !in_scratch;
        if plane == 5 {
            break;
        }
        // Intersections can change later bits. Never revisit a processed plane.
        mask = remaining_mask(dst.get(..count)?, half) & (0xffu8 << (plane + 1));
    }
    if in_scratch {
        for (dst, src) in polygon.vertices.iter_mut().zip(scratch.iter()).take(count) {
            *dst = *src;
        }
    }
    Some(count)
}

fn lesser(a: f32, b: f32) -> f32 {
    if a < b {
        a
    } else {
        b
    }
}
#[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
fn greater(a: f32, b: f32) -> f32 {
    if a > b {
        a
    } else {
        b
    }
}
fn overlap(lo: f32, hi: f32, radius: f32) -> f32 {
    lesser(hi - (-radius), radius - lo)
}

/// FlatOut2.exe @ 0x00570910. Project onto box axes, face normal,
/// and the cross products of enabled triangle edges and box axes.
fn penetration_depth(p: Triangle, half: Point, skip: u32) -> Option<f32> {
    #[cfg(all(target_arch = "arm", target_feature = "neon"))]
    let mut depth = {
        use core::simd::{cmp::SimdPartialOrd, f32x4, Select};
        let vec = |[x, y, z]: Point| f32x4::from_array([x, y, z, 0.]);
        let min = |a: f32x4, b: f32x4| a.simd_lt(b).select(a, b);
        let max = |a: f32x4, b: f32x4| a.simd_gt(b).select(a, b);
        let [a, b, c] = p;
        let (a, b, c, h) = (vec(a), vec(b), vec(c), vec(half));
        let lo = min(a, min(b, c));
        let hi = max(a, max(b, c));
        let q = min(hi - (-h), h - lo);
        lesser(q[2], lesser(q[1], q[0]))
    };
    #[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
    let mut depth = f32::INFINITY;
    #[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
    for j in 0..3 {
        let [a, b, c] = p.map(|v| v[j]);
        depth = lesser(
            overlap(lesser(a, lesser(b, c)), greater(a, greater(b, c)), half[j]),
            depth,
        );
    }
    let n = face_normal(p);
    let pos = dot(p[0], n);
    let d = overlap(pos, pos, dot(n.map(f32::abs), half)) / sqrt(dot(n, n));
    if !d.is_finite() {
        return None;
    }
    depth = lesser(d, depth);
    #[cfg(all(target_arch = "arm", target_feature = "neon"))]
    {
        use core::simd::{cmp::SimdPartialOrd, f32x4, num::SimdFloat, simd_swizzle, Select};
        // Each XYZ row stores A,B,C,A. Lanes 0..2 evaluate AB, BC, CA
        // in parallel. The fourth lane is padding for a single vector rotate.
        let rotate = |x: f32x4| simd_swizzle!(x, [1, 2, 3, 0]);
        let rows: [f32x4; 3] =
            core::array::from_fn(|j| f32x4::from_array([p[0][j], p[1][j], p[2][j], p[0][j]]));
        let next = rows.map(rotate);
        let last = rows.map(|x| simd_swizzle!(x, [2, 3, 1, 0]));
        // One flag bit in each of the first three bytes, in AB, BC, CA order.
        const EDGE_BITS: u32 = 0x0001_0101;
        let skip_bytes = (skip & 1) | ((skip & 2) << 7) | ((skip & 4) << 14);
        let project = |j: usize, k: usize, mut depth: f32| -> Option<f32> {
            let x = next[k] - rows[k];
            let y = rows[j] - next[j];
            let len2 = y * y + x * x;
            // An ordered comparison leaves unordered lengths on the checked
            // normalization path.
            let disabled = mask_bytes(len2.simd_le(f32x4::splat(0.00002))) | skip_bytes;
            if disabled & EDGE_BITS == EDGE_BITS {
                return Some(depth);
            }
            let radius = y.abs() * f32x4::splat(half[k]) + x.abs() * f32x4::splat(half[j]);
            let u = x * next[j] + y * next[k];
            let v = y * last[k] + x * last[j];
            let lo = u.simd_lt(v).select(u, v);
            let hi = u.simd_gt(v).select(u, v);
            let a = hi - (-radius);
            let b = radius - lo;
            let numerator = a.simd_lt(b).select(a, b);
            // Keep the original edge order and scalar sqrt/division.
            #[inline(always)]
            fn test_edge<const I: usize>(
                disabled: u32,
                len2: f32x4,
                numerator: f32x4,
                depth: f32,
            ) -> Option<f32> {
                if disabled & (1 << (8 * I)) != 0 {
                    return Some(depth);
                }
                let d = numerator[I] / sqrt(len2[I]);
                d.is_finite().then_some(lesser(d, depth))
            }
            depth = test_edge::<0>(disabled, len2, numerator, depth)?;
            depth = test_edge::<1>(disabled, len2, numerator, depth)?;
            depth = test_edge::<2>(disabled, len2, numerator, depth)?;
            Some(depth)
        };
        depth = project(1, 2, depth)?;
        depth = project(2, 0, depth)?;
        depth = project(0, 1, depth)?;
    }
    #[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
    {
        // Keep projection order and make the vertex/axis offsets constants on ARM.
        #[inline(always)]
        fn project<const J: usize, const K: usize>(
            p: Triangle,
            half: Point,
            skip: u32,
            mut depth: f32,
        ) -> Option<f32> {
            #[inline(always)]
            fn project_edge<const J: usize, const K: usize>(
                a: Point,
                b: Point,
                c: Point,
                half: Point,
                depth: f32,
            ) -> Option<f32> {
                let (j, k) = (J, K);
                let (x, y) = (b[k] - a[k], a[j] - b[j]);
                let len2 = y * y + x * x;
                if len2 <= 0.00002 {
                    return Some(depth);
                }
                let radius = y.abs() * half[k] + x.abs() * half[j];
                let u = x * b[j] + y * b[k];
                let v = y * c[k] + x * c[j];
                let d = overlap(lesser(u, v), greater(u, v), radius) / sqrt(len2);
                if !d.is_finite() {
                    return None;
                }
                Some(lesser(d, depth))
            }
            let [a, b, c] = p;
            if skip & 1 == 0 {
                depth = project_edge::<J, K>(a, b, c, half, depth)?;
            }
            if skip & 2 == 0 {
                depth = project_edge::<J, K>(b, c, a, half, depth)?;
            }
            if skip & 4 == 0 {
                depth = project_edge::<J, K>(c, a, b, half, depth)?;
            }
            Some(depth)
        }
        depth = project::<1, 2>(p, half, skip, depth)?;
        depth = project::<2, 0>(p, half, skip, depth)?;
        depth = project::<0, 1>(p, half, skip, depth)?;
    }
    Some(depth)
}

struct Motion {
    origin: Point,
    linear: Point,
    angular: Point,
}

/// FlatOut2.exe @ 0x00571B83..0x0057208D. Reject separating contacts
/// before normalization and depth calculation.
#[inline(always)]
fn compute_triangle_contact(
    triangle: Triangle,
    polygon: &Polygon,
    count: usize,
    world: &Matrix,
    half: Point,
    body: Motion,
    surface: u32,
    skip: u32,
    detailed: bool,
) -> Option<Option<Contact>> {
    let mut local = EMPTY;
    if count == 3 {
        for i in 0..3 {
            local[i] =
                (0. + polygon.vertices[0][i] + polygon.vertices[1][i]) + polygon.vertices[2][i];
        }
    } else {
        for v in polygon.vertices.get(..count)? {
            for i in 0..3 {
                local[i] += v[i]
            }
        }
    }
    let scale = 1. / count as f32;
    local = local.map(|v| v * scale);
    let world = transform_point(local, world);
    let spin = cross(body.angular, sub(world, body.origin));
    let velocity = core::array::from_fn(|i| spin[i] + body.linear[i]);
    let n = face_normal(triangle);
    let speed = dot(velocity, n);
    if !speed.is_finite() {
        return None;
    }
    if speed >= 0. {
        return Some(None);
    }
    let inv = 1. / sqrt(dot(n, n));
    if !inv.is_finite() {
        return None;
    }
    let normal = n.map(|v| v * inv);
    let depth = if detailed {
        penetration_depth(polygon.original, half, skip)?
    } else {
        let [x, y, z] = sub(half, local.map(f32::abs));
        lesser(lesser(z, y), x)
    };
    if !depth.is_finite() {
        return None;
    }
    Some(Some(Contact {
        world,
        normal,
        velocity,
        local,
        depth,
        surface,
    }))
}

// Guest triangles have 16-byte slots. Do not read the padding.
unsafe fn read_triangle(src: *const u8) -> Triangle {
    [0, 32, 16].map(|off| src.add(off).cast::<Point>().read())
}

/// # Safety
/// Caller supplies writable polygon storage and readable triangle (44 bytes),
/// transform (60 bytes), and half sizes (12 bytes). Unaligned inputs request fallback.
#[no_mangle]
pub unsafe extern "C" fn fo2_clip_triangle_to_box(
    out: *mut Polygon,
    src: *const u8,
    matrix: *const Matrix,
    half: *const Point,
) -> i32 {
    if !(out.is_aligned()
        && src.cast::<Point>().is_aligned()
        && matrix.is_aligned()
        && half.is_aligned())
    {
        return -1;
    }
    match clip_triangle_to_box(
        &mut *out.cast::<core::mem::MaybeUninit<Polygon>>(),
        read_triangle(src),
        &*matrix,
        half.read(),
    ) {
        None => -1,
        Some(count) => count as i32,
    }
}

/// # Safety
/// Polygon must be the successful result of fo2_clip_triangle_to_box.
/// Caller provides the same source and half sizes, a 60-byte world matrix,
/// body vectors at byte offsets 48, 208 and 224, and 56 writable output bytes.
#[no_mangle]
pub unsafe extern "C" fn fo2_compute_triangle_contact(
    out: *mut Contact,
    polygon: &Polygon,
    count: i32,
    src: *const u8,
    world: *const Matrix,
    half: *const Point,
    body: *const u8,
    surface: u32,
    skip: u32,
    detailed: i32,
) -> i32 {
    if count <= 0 {
        return count;
    }
    if !(out.is_aligned()
        && src.cast::<Point>().is_aligned()
        && world.is_aligned()
        && half.is_aligned()
        && body.cast::<Point>().is_aligned())
    {
        return -1;
    }
    finish_contact(
        out,
        polygon,
        count as usize,
        read_triangle(src),
        &*world,
        half.read(),
        body,
        surface,
        skip,
        detailed,
    )
}

/// FlatOut2.exe @ 0x00571080, combined path. Only publish a complete hit.
/// # Safety
/// Same buffer sizes as the split calls. Inputs and output must not overlap.
#[no_mangle]
pub unsafe extern "C" fn fo2_triangle_box_contact(
    out: *mut Contact,
    src: *const u8,
    matrix: *const Matrix,
    world: *const Matrix,
    half: *const Point,
    body: *const u8,
    surface: u32,
    skip: u32,
    detailed: i32,
) -> i32 {
    if !(out.is_aligned()
        && src.cast::<Point>().is_aligned()
        && matrix.is_aligned()
        && world.is_aligned()
        && half.is_aligned()
        && body.cast::<Point>().is_aligned())
    {
        return -1;
    }
    let mut polygon = core::mem::MaybeUninit::uninit();
    let triangle = read_triangle(src);
    let half = half.read();
    match clip_triangle_to_box(&mut polygon, triangle, &*matrix, half) {
        None => -1,
        Some(0) => 0,
        // A positive count is only returned after polygon.write().
        Some(n) => finish_contact(
            out,
            polygon.assume_init_ref(),
            n,
            triangle,
            &*world,
            half,
            body,
            surface,
            skip,
            detailed,
        ),
    }
}

#[inline(always)]
unsafe fn finish_contact(
    out: *mut Contact,
    polygon: &Polygon,
    count: usize,
    triangle: Triangle,
    world: &Matrix,
    half: Point,
    body: *const u8,
    surface: u32,
    skip: u32,
    detailed: i32,
) -> i32 {
    let read = |offset| body.add(offset).cast::<Point>().read();
    let motion = Motion {
        origin: read(48),
        linear: read(208),
        angular: read(224),
    };
    match compute_triangle_contact(
        triangle,
        polygon,
        count,
        world,
        half,
        motion,
        surface,
        skip,
        detailed != 0,
    ) {
        None => -1,
        Some(None) => 0,
        Some(Some(contact)) => {
            out.write(contact);
            1
        }
    }
}
