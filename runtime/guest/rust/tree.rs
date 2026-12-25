//! FlatOut2.exe 00570040. The caller prepares the query, expands the selected
//! leaves (0056D3D0), and reduces the final contacts (0056F7D0).
#![no_std]
#![cfg_attr(
    all(target_arch = "arm", target_feature = "neon"),
    feature(portable_simd)
)]

use core::mem::MaybeUninit;

type Bounds = [i32; 3];
type Point = [f32; 3];

extern "C" {
    fn fo2_leaf_rust_simd(
        lo: &Bounds,
        hi: &Bounds,
        scale: &Point,
        basis: &[f32; 16],
        bounds: &[f32; 16],
    ) -> i32;
    fn fo2_triangle_box_contact(
        out: *mut u8,
        src: *const u8,
        matrix: *const u8,
        world: *const u8,
        half: *const u8,
        body: *const u8,
        surface: u32,
        skip: u32,
        detailed: i32,
    ) -> i32;
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct Node {
    tag: u32,
    data: u32,
}

#[derive(Clone, Copy)]
struct Branch {
    lo: Bounds,
    hi: Bounds,
    offset: usize,
}

/// 00570542..00570755. Visit left before right, preserving reader order.
/// # Safety
/// Caller provides a readable little-endian tree of tree_bytes bytes,
/// 255 writable nodes plus a sentinel slot, and a separate backedge counter.
/// Negative result discards the entire scratch list.
#[no_mangle]
pub unsafe extern "C" fn collect_collision_leaves(
    tree: *const u8,
    tree_bytes: usize,
    query_lo: &Bounds,
    query_hi: &Bounds,
    lo: &Bounds,
    hi: &Bounds,
    scale: &Point,
    basis: &[f32; 16],
    bounds: &[f32; 16],
    output: *mut Node,
    backedges: &mut u32,
) -> i32 {
    walk::<46, true>(
        tree, tree_bytes, query_lo, query_hi, lo, hi, scale, basis, bounds, output, backedges, 1,
    )
}

/// 005635A6..005637A3. Same pointer contract as collect_collision_leaves.
/// # Safety
/// Caller provides the same buffers as collect_collision_leaves.
#[no_mangle]
pub unsafe extern "C" fn collect_wheel_leaves(
    tree: *const u8,
    tree_bytes: usize,
    query_lo: &Bounds,
    query_hi: &Bounds,
    lo: &Bounds,
    hi: &Bounds,
    scale: &Point,
    basis: &[f32; 16],
    bounds: &[f32; 16],
    output: *mut Node,
    backedges: &mut u32,
    mask: u32,
) -> i32 {
    walk::<32, false>(
        tree, tree_bytes, query_lo, query_hi, lo, hi, scale, basis, bounds, output, backedges, mask,
    )
}

#[inline(always)]
unsafe fn walk<const DEPTH: usize, const CONTACT: bool>(
    tree: *const u8,
    tree_bytes: usize,
    query_lo: &Bounds,
    query_hi: &Bounds,
    lo: &Bounds,
    hi: &Bounds,
    scale: &Point,
    basis: &[f32; 16],
    bounds: &[f32; 16],
    output: *mut Node,
    backedges: &mut u32,
    mask: u32,
) -> i32 {
    // 32-byte stack entries, 0x5c0 bytes for body contacts or 0x400 for wheels.
    let mut pending = [MaybeUninit::<Branch>::uninit(); DEPTH];
    let (mut depth, mut count, mut edges) = (0usize, 0usize, 0u32);
    let mut branch = Branch {
        lo: *lo,
        hi: *hi,
        offset: 0,
    };
    loop {
        if branch.offset + 8 > tree_bytes || edges >= 65536 {
            return -1;
        }
        let node = tree.add(branch.offset).cast::<Node>().read_unaligned();
        let axis = (node.tag & 3) as usize;
        if node.tag & (mask << 2) != 0 {
            if axis != 3 {
                let left = (node.tag >> 8) as usize;
                let right = left + 8;
                let upper = node.data as i16 as i32;
                let lower = (node.data as i32) >> 16;
                let visit_left = query_lo[axis] <= upper;
                let visit_right = query_hi[axis] >= lower;
                if CONTACT && !visit_left {
                    edges += 1;
                } // 00570733
                if visit_left {
                    if visit_right {
                        let Some(slot) = pending.get_mut(depth) else {
                            return -1;
                        };
                        let mut saved = branch;
                        saved.lo[axis] = lower;
                        saved.offset = right;
                        slot.write(saved);
                        depth += 1;
                    }
                    branch.hi[axis] = upper;
                    branch.offset = left;
                    edges += 1;
                    continue;
                }
                if visit_right {
                    branch.lo[axis] = lower;
                    branch.offset = right;
                    edges += 1;
                    continue;
                }
            } else if node.data & 127 != 0
                && fo2_leaf_rust_simd(&branch.lo, &branch.hi, scale, basis, bounds) != 0
            {
                if count == 255 {
                    return -1;
                }
                output.add(count).write(node);
                count += 1;
            }
        }
        if depth == 0 {
            break;
        }
        depth -= 1;
        // Each increment follows a successful slot.write above.
        branch = pending.get_unchecked(depth).assume_init();
        edges += 1;
    }
    *backedges = backedges.wrapping_add(edges);
    count as i32
}

/// 005707D6..005708B9. Decode the reader's 16-byte triangle records.
/// # Safety
/// Caller provides count records, readable transforms/body/material table,
/// a contiguous guest arena and separate space for 32 contacts. On failure
/// discard the scratch contacts and retry the original loop.
#[no_mangle]
pub unsafe extern "C" fn collect_triangle_contacts(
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
    backedges: &mut u32,
) -> i32 {
    if count > 256 || bytes < 6 {
        return -1;
    }

    #[cfg(all(target_arch = "arm", target_feature = "neon"))]
    use core::simd::{f32x4, i16x4, num::SimdInt};
    #[cfg(all(target_arch = "arm", target_feature = "neon"))]
    let factor = f32x4::from_array([scale[0], scale[1], scale[2], 0.]);
    let mut hits = 0usize;
    let mut edges = 0u32;
    for i in 0..count {
        let record = records.add(i * 16);
        let surface = record.read();
        if materials.add(surface as usize * 20 + 12).read() & 1 != 0 {
            let mut triangle = [[0.; 4]; 3];
            // Skip the header, including the untouched padding byte. The query
            // scratch is word aligned, but the standalone reader accepts packed records.
            let ptr = record.add(4).cast::<[u32; 3]>();
            let [a, b, c] = if ptr.is_aligned() {
                ptr.read()
            } else {
                read_unaligned_offsets(ptr)
            };
            // 00571080 stages vertices in slots 0, 2, 1 before clipping.
            let offsets = [a as usize, c as usize, b as usize];
            if (offsets[0] > bytes - 6) | (offsets[1] > bytes - 6) | (offsets[2] > bytes - 6) {
                return -1;
            }
            for (point, offset) in triangle.iter_mut().zip(offsets) {
                let v = arena.add(offset).cast::<i16>();
                // Exactly six bytes. A fourth i16 may cross the end of the vertex buffer.
                #[cfg(all(target_arch = "arm", target_feature = "neon"))]
                {
                    let values = if v.is_aligned() {
                        i16x4::from_array([v.read(), v.add(1).read(), v.add(2).read(), 0])
                    } else {
                        read_unaligned_vertex(v)
                    };
                    *point = (values.cast::<f32>() * factor).to_array();
                }
                #[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
                for k in 0..3 {
                    point[k] = v.add(k).read_unaligned() as f32 * scale[k];
                }
            }
            edges += 3;
            let status = fo2_triangle_box_contact(
                output.add(hits * 56),
                triangle.as_ptr().cast(),
                matrix,
                world,
                half,
                body,
                surface as u32,
                record.add(1).read() as u32,
                detailed,
            );
            if status < 0 {
                return -1;
            }
            hits += status as usize;
            if hits == 32 {
                break;
            }
        }
        edges += 1;
    }
    *backedges = backedges.wrapping_add(edges);
    hits as i32
}

#[cfg(all(target_arch = "arm", target_feature = "neon"))]
#[cold]
#[inline(never)]
unsafe fn read_unaligned_vertex(v: *const i16) -> core::simd::i16x4 {
    core::simd::i16x4::from_array([
        v.read_unaligned(),
        v.add(1).read_unaligned(),
        v.add(2).read_unaligned(),
        0,
    ])
}

#[cold]
#[inline(never)]
unsafe fn read_unaligned_offsets(p: *const [u32; 3]) -> [u32; 3] {
    p.read_unaligned()
}
