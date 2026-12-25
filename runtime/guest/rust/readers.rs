//! FlatOut2.exe 0056D3D0 and the six readers at 0069BD28.
//! Keep guest addresses as u32 offsets. No vertex data is dereferenced here.
#![no_std]

#[repr(C)]
pub struct Leaf {
    tag: u32,
    data: u32,
}

#[repr(C)]
pub struct TriangleRecord {
    material: u8,
    edges: u8,
    flags: u8,
    reserved: u8,
    vertices: [u32; 3],
}
const _: () = assert!(size_of::<TriangleRecord>() == 16 && size_of::<Leaf>() == 8);

#[inline(always)]
unsafe fn emit(out: *mut TriangleRecord, material: u8, header: u8, base: u32, indices: [u32; 3]) {
    (*out).material = material & 63;
    (*out).edges = header & 63;
    (*out).flags = header >> 6;
    // The guest leaves byte 3 untouched.
    (*out).vertices = indices.map(|index| base.wrapping_add(index * 2));
}

#[inline(always)]
fn word(p: &[u8], i: usize) -> u32 {
    u32::from_le_bytes([p[i], p[i + 1], p[i + 2], p[i + 3]])
}

// 0056CE10 / 0056CFA0. The first record has its own six-byte layout.
// Subsequent records either specify a material or inherit it from the leaf.
#[inline(always)]
unsafe fn wide<const MATERIAL: bool>(
    mut out: *mut TriangleRecord,
    input: &[u8],
    vertices: u32,
    data: u32,
) -> bool {
    if input.len() < 6 {
        return false;
    }
    let material = (data >> 7) as u8;
    emit(
        out,
        material,
        input[0],
        vertices,
        [data >> 13, word(input, 1) & 0x7ffff, word(input, 2) >> 11],
    );
    for p in input[6..].chunks_exact(if MATERIAL { 9 } else { 8 }) {
        out = out.add(1);
        let m = if MATERIAL { p[1] } else { material };
        let q = &p[MATERIAL as usize..];
        emit(
            out,
            m,
            if MATERIAL { p[0] } else { p[0] & 127 },
            vertices,
            [
                (word(q, 0) >> 7) & 0x7ffff,
                (word(q, 3) >> 2) & 0x7ffff,
                word(q, 4) >> 13,
            ],
        );
    }
    true
}

/// 0056D3D0. Expand leaves in order, stopping at the caller's record limit.
/// # Safety
/// Caller supplies count readable leaves, bytes readable packed bytes and
/// capacity writable aligned records, with no overlap. Discard scratch output
/// on -1. This kernel is for the verified little-endian guest reader table.
#[no_mangle]
pub unsafe extern "C" fn expand_collision_leaves(
    leaves: *const Leaf,
    count: usize,
    packed: *const u8,
    bytes: usize,
    vertices: u32,
    output: *mut TriangleRecord,
    capacity: usize,
    backedges: &mut u32,
) -> i32 {
    if capacity > 1024 || count > 255 || bytes > isize::MAX as usize {
        return -1;
    }
    let mut total = 0;
    let mut edges = 0u32;
    for i in 0..count {
        if total == capacity {
            break;
        }
        let leaf = &*leaves.add(i);
        let data = leaf.data;
        let format = (leaf.tag >> 6) & 7;
        let n = ((data & 127) as usize).min(capacity - total);
        if n == 0 {
            return -1;
        } // 00570040 excludes empty leaves.
        let len = match format {
            0 => 6 + (n - 1) * 9,
            1 => 6 + (n - 1) * 8,
            2 | 4 => n * 5,
            3 => n * 4,
            5 => n * 3,
            _ => return -1,
        };
        let start = (leaf.tag >> 9) as usize;
        if start + len > bytes {
            return -1;
        }
        let input = core::slice::from_raw_parts(packed.add(start), len);
        let base = vertices.wrapping_add((data >> 13) * 2);
        let material = (data >> 7) as u8;
        let mut out = output.add(total);
        match format {
            0 => {
                if !wide::<true>(out, input, vertices, data) {
                    return -1;
                }
            }
            1 => {
                if !wide::<false>(out, input, vertices, data) {
                    return -1;
                }
            }
            2 => {
                // 0056D120: explicit material, three byte offsets.
                for p in input.chunks_exact(5) {
                    emit(
                        out,
                        p[1],
                        p[0],
                        base,
                        [p[2] as u32, p[3] as u32, p[4] as u32],
                    );
                    out = out.add(1);
                }
            }
            3 => {
                // 0056D1C0: shared material, three byte offsets.
                for p in input.chunks_exact(4) {
                    emit(
                        out,
                        material,
                        p[0],
                        base,
                        [p[1] as u32, p[2] as u32, p[3] as u32],
                    );
                    out = out.add(1);
                }
            }
            4 => {
                // 0056D250: three 11-bit offsets starting at bit 7.
                for p in input.chunks_exact(5) {
                    let bits = word(p, 0);
                    emit(
                        out,
                        material,
                        p[0] & 127,
                        base,
                        [(bits >> 7) & 2047, (bits >> 18) & 2047, word(p, 1) >> 21],
                    );
                    out = out.add(1);
                }
            }
            _ => {
                // 0056D330: 5, 5 and 6 bits.
                for p in input.chunks_exact(3) {
                    let bits = u16::from_le_bytes([p[1], p[2]]) as u32;
                    emit(
                        out,
                        material,
                        p[0],
                        base,
                        [bits & 31, (bits >> 5) & 31, bits >> 10],
                    );
                    out = out.add(1);
                }
            }
        }
        total += n;
        edges += n as u32 - u32::from(format < 2) + u32::from(total < capacity);
    }
    *backedges = backedges.wrapping_add(edges);
    total as i32
}
