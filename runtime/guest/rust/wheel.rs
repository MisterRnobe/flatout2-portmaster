//! FlatOut2.exe 005630D0. Gather candidate triangles for four wheel sweeps.
#![no_std]
include!("terrain.inc.rs");

extern "C" {
    fn collect_wheel_leaves(
        tree: *const u8,
        bytes: usize,
        query_lo: &[i32; 3],
        query_hi: &[i32; 3],
        lo: &[i32; 3],
        hi: &[i32; 3],
        scale: &Point,
        basis: &Matrix,
        bounds: &Matrix,
        output: *mut u32,
        edges: &mut u32,
        mask: u32,
    ) -> i32;
}

#[repr(C)]
pub struct WheelScratch {
    leaves: [[u32; 2]; 256],
    records: [[u32; 4]; 1024],
}
const _: () = assert!(size_of::<WheelScratch>() == 18432);

#[inline(always)]
fn separated([a, b, c]: Point, lo: f32, hi: f32) -> bool {
    (a > hi && b > hi && c > hi) || (a < lo && b < lo && c < lo)
}

// 00562DA0. Test only world and box axes, matching the original sums.
#[inline(always)]
fn overlaps_wheel_box(
    tri: &[[f32; 4]; 3],
    low: Point,
    high: Point,
    inverse: &Matrix,
    half: &Point,
) -> Option<bool> {
    for j in 0..3 {
        let v = [tri[0][j], tri[1][j], tri[2][j]];
        if !v.iter().all(|x| x.is_finite()) {
            return None;
        }
        if separated(v, low[j], high[j]) {
            return Some(false);
        }
    }
    for j in 0..3 {
        let mut v = [0.; 3];
        for i in 0..3 {
            let a = tri[i][0] * inverse[j];
            let b = tri[i][1] * inverse[j + 4];
            let c = tri[i][2] * inverse[j + 8];
            let dot = if j == 0 || i == 1 {
                (c + a) + b
            } else if i == 0 {
                (c + b) + a
            } else {
                (b + a) + c
            };
            v[i] = dot + inverse[j + 12];
        }
        if !v.iter().all(|x| x.is_finite()) {
            return None;
        }
        if separated(v, -half[j], half[j]) {
            return Some(false);
        }
    }
    Some(true)
}

/// # Safety
/// Caller provides a 4-byte aligned initialized guest arena. Output and
/// scratch must be disjoint from inputs and each other. On -1 discard
/// output and retry the guest path. No scheduling hooks in this kernel.
#[no_mangle]
pub unsafe extern "C" fn query_wheel_triangles(
    arena: *mut u8,
    bytes: usize,
    terrain: u32,
    shape: u32,
    transform: u32,
    materials: u32,
    output: u32,
    limit: u32,
    mask: u32,
    control: u32,
    scratch: *mut WheelScratch,
    backedges: &mut u32,
) -> i32 {
    if bytes > isize::MAX as usize
        || (terrain | shape | transform | output) & 3 != 0
        || !(1..=64).contains(&limit)
        || !span(bytes, terrain, 64)
        || !span(bytes, shape, 24)
        || !span(bytes, transform, 64)
        || !span(bytes, materials, 64 * 20)
        || !span(bytes, output, limit as usize * 64)
    {
        return -1;
    }
    let map = &*arena.add(terrain as usize).cast::<Terrain>();
    let [center, half] = &*arena.add(shape as usize).cast::<[Point; 2]>();
    let matrix = &*arena.add(transform as usize).cast::<Matrix>();
    let mut bounds = [[0.; 3]; 2];
    transform_box_bounds_simd(&mut bounds, matrix, center, half);
    // Four 4 KiB probes in the original 0x4e04-byte frame.
    let mut edges = backedges.wrapping_add(4);
    let mut low = [0.; 3];
    let mut high = [0.; 3];
    let mut lo = [0; 3];
    let mut hi = [0; 3];
    let mode = (control >> 10) & 3;
    for i in 0..3 {
        low[i] = bounds[0][i] - bounds[1][i];
        high[i] = bounds[1][i] + bounds[0][i];
        let Some(a) = quantize(low[i] * map.scale[i], mode) else {
            return -1;
        };
        let Some(b) = quantize(high[i] * map.scale[i], mode) else {
            return -1;
        };
        if a > map.hi[i] || b < map.lo[i] {
            *backedges = edges;
            return 0;
        }
        lo[i] = a;
        hi[i] = b;
        edges = edges.wrapping_add(1);
    }
    if !span(bytes, map.tree, 8) || !span(bytes, map.data, 0) {
        return -1;
    }
    let mut basis = [0.; 16];
    let mut absolute = [0.; 16];
    let [x, y, z] = bounds[0];
    for i in 0..3 {
        for j in 0..3 {
            let r = matrix[4 * i + j];
            basis[4 * j + i] = r;
            absolute[4 * j + i] = r.abs();
        }
        basis[12 + i] = bounds[0][i];
        absolute[12 + i] = half[i];
    }
    basis[15] = matrix[15];
    absolute[15] = 1.;
    let leaves = core::ptr::addr_of_mut!((*scratch).leaves).cast();
    let records = core::ptr::addr_of_mut!((*scratch).records).cast::<u32>();
    let n = collect_wheel_leaves(
        arena.add(map.tree as usize),
        bytes - map.tree as usize,
        &lo,
        &hi,
        &map.lo,
        &map.hi,
        &map.step.map(|v| v * 0.5),
        &basis,
        &absolute,
        leaves,
        &mut edges,
        mask,
    );
    if n <= 0 {
        if n == 0 {
            *backedges = edges
        }
        return n;
    }
    let count = expand_collision_leaves(
        leaves,
        n as usize,
        arena.add(map.data as usize),
        bytes - map.data as usize,
        map.vertices,
        records,
        1024,
        &mut edges,
    );
    if count < 0 {
        return -1;
    }
    let mut inverse = basis;
    for i in 0..3 {
        inverse[12 + i] = -((matrix[4 * i + 2] * z + matrix[4 * i + 1] * y) + matrix[4 * i] * x)
    }
    let mut hits = 0;
    for i in 0..count as usize {
        let row = records.add(i * 4);
        let tag = row.cast::<u8>();
        let surface = tag.read();
        let flags = tag.add(2).read();
        let material = arena.add(materials as usize + 20 * surface as usize + 12);
        // 00563850 permits flagged triangles even when the material misses.
        if (flags & 1 != 0 && mask & 8 != 0) || material.cast::<u32>().read_unaligned() & mask != 0
        {
            let mut tri = [[0.; 4]; 3];
            for (j, p) in tri.iter_mut().enumerate() {
                let offset = row.add(j + 1).read();
                if !span(bytes, offset, 6) {
                    return -1;
                }
                let v = arena.add(offset as usize).cast::<i16>();
                for k in 0..3 {
                    p[k] = v.add(k).read_unaligned() as f32 * map.step[k]
                }
            }
            edges = edges.wrapping_add(3);
            let Some(accept) = overlaps_wheel_box(&tri, low, high, &inverse, half) else {
                return -1;
            };
            if accept {
                let dst = arena.add(output as usize + hits * 64);
                dst.cast::<[u32; 3]>().write([
                    surface as u32,
                    tag.add(1).read() as u32,
                    flags as u32,
                ]);
                // Byte offsets 12..16 stay untouched.
                dst.add(16).cast::<[[f32; 4]; 3]>().write(tri);
                hits += 1;
                if hits == limit as usize {
                    break;
                }
            }
        }
        edges = edges.wrapping_add(1);
    }
    *backedges = edges;
    hits as i32
}
