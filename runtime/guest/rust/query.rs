//! FlatOut2.exe 00570040. One native call from query setup to final contacts.
//! The caller owns scratch memory instead of probing the x86 stack (006042B0).
#![no_std]

include!("terrain.inc.rs");

extern "C" {
    fn collect_collision_leaves(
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
    ) -> i32;
    fn collect_triangle_contacts(
        arena: *const u8,
        bytes: usize,
        records: *const u8,
        count: usize,
        scale: &Point,
        materials: *const u8,
        matrix: *const u8,
        world: *const u8,
        half: *const u8,
        body: *const u8,
        detailed: i32,
        output: *mut u8,
        edges: &mut u32,
    ) -> i32;
    fn reduce_contacts(
        input: *const u8,
        count: usize,
        limit: u32,
        output: *mut u8,
        edges: &mut u32,
    ) -> i32;
}

#[repr(C)]
pub struct Scratch {
    raw_hits: u32,
    leaf_count: u32,
    record_count: u32,
    leaves: [[u32; 2]; 256],
    records: [[u32; 4]; 256],
    reduced: [[u32; 14]; 5],
}
const _: () = assert!(size_of::<Scratch>() == 6436);

/// # Safety
/// Caller provides a contiguous, initialized guest arena and separate
/// aligned scratch and counter. The 32-contact output region is disjoint
/// from every input. A non-null staging buffer must be separate, 4-byte
/// aligned and writable for 32 contacts. Only raw_hits records are valid
/// after success. Discard the temporary output on -1. No yield hooks.
#[no_mangle]
pub unsafe extern "C" fn query_terrain_contacts(
    arena: *mut u8,
    bytes: usize,
    terrain: u32,
    body: u32,
    output: u32,
    materials: u32,
    limit: u32,
    detailed: i32,
    control: u32,
    scratch: *mut Scratch,
    backedges: &mut u32,
    staging: *mut u8,
) -> i32 {
    if bytes > isize::MAX as usize
        || (terrain | body | output) & 3 != 0
        || !span(bytes, terrain, 64)
        || !span(bytes, body, 236)
        || !span(bytes, output, 32 * 56)
        || !span(bytes, materials, 64 * 20)
    {
        return -1;
    }
    let map = &*arena.add(terrain as usize).cast::<Terrain>();
    let object = arena.add(body as usize);
    let shape = object.add(0xbc).cast::<u32>().read();
    if shape & 3 != 0 || !span(bytes, shape, 32) {
        return -1;
    }
    let center = &*arena.add(shape as usize + 8).cast::<Point>();
    let half = &*arena.add(shape as usize + 20).cast::<Point>();
    let matrix = &*object.cast::<Matrix>();
    let mut bounds = [[0.; 3]; 2];
    transform_box_bounds_simd(&mut bounds, matrix, center, half);
    // 006042B0 used one loop iteration for the original 0x1fd4 frame.
    let mut edges = backedges.wrapping_add(1);
    (*scratch).raw_hits = 0;
    (*scratch).leaf_count = 0;
    (*scratch).record_count = 0;
    let mut lo = [0; 3];
    let mut hi = [0; 3];
    let mode = (control >> 10) & 3;
    for i in 0..3 {
        let c = bounds[0][i];
        let h = bounds[1][i];
        let Some(a) = quantize((c - h) * map.scale[i], mode) else {
            return -1;
        };
        let Some(b) = quantize((h + c) * map.scale[i], mode) else {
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
    // 005700D2..005703E1. Use the already transformed center. The leaf
    // test consumes R-transpose with world center; clipping needs -R^T c.
    let mut world = *matrix;
    let mut basis = [0.; 16];
    let mut absolute = [0.; 16];
    let mut inverse = [0.; 16];
    let [x, y, z] = bounds[0];
    for i in 0..3 {
        world[12 + i] = bounds[0][i];
        for j in 0..3 {
            let r = matrix[4 * i + j];
            basis[4 * j + i] = r;
            inverse[4 * j + i] = r;
            absolute[4 * j + i] = r.abs();
        }
        basis[12 + i] = bounds[0][i];
        absolute[12 + i] = half[i];
        inverse[12 + i] = -((matrix[4 * i + 2] * z + matrix[4 * i + 1] * y) + matrix[4 * i] * x);
    }
    basis[15] = world[15];
    absolute[15] = 1.;
    inverse[15] = 1.;
    let leaves = core::ptr::addr_of_mut!((*scratch).leaves).cast();
    let records = core::ptr::addr_of_mut!((*scratch).records).cast();
    let n = collect_collision_leaves(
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
    );
    if n < 0 {
        return -1;
    }
    (*scratch).leaf_count = n as u32;
    if n == 0 {
        *backedges = edges;
        return 0;
    }
    let count = expand_collision_leaves(
        leaves,
        n as usize,
        arena.add(map.data as usize),
        bytes - map.data as usize,
        map.vertices,
        records,
        256,
        &mut edges,
    );
    if count < 0 {
        return -1;
    }
    (*scratch).record_count = count as u32;
    let out = if staging.is_null() {
        arena.add(output as usize)
    } else {
        staging
    };
    let hits = collect_triangle_contacts(
        arena,
        bytes,
        records.cast(),
        count as usize,
        &map.step,
        arena.add(materials as usize),
        inverse.as_ptr().cast(),
        world.as_ptr().cast(),
        half.as_ptr().cast(),
        object,
        detailed,
        out,
        &mut edges,
    );
    if hits < 0 {
        return -1;
    }
    (*scratch).raw_hits = hits as u32;
    let mut result = hits;
    if hits > 3 {
        let reduced = core::ptr::addr_of_mut!((*scratch).reduced).cast::<u8>();
        let kept = reduce_contacts(out, hits as usize, limit, reduced, &mut edges);
        if !(1..=5).contains(&kept) {
            return -1;
        }
        if kept < hits {
            for i in 0..kept as usize {
                out.cast::<[u32; 14]>()
                    .add(i)
                    .write(reduced.cast::<[u32; 14]>().add(i).read());
            }
            result = kept;
        }
    }
    *backedges = edges;
    result
}
