type Point = [f32; 3];
type Matrix = [f32; 16];

extern "C" {
    fn transform_box_bounds_simd(
        out: &mut [Point; 2],
        matrix: &Matrix,
        center: &Point,
        half: &Point,
    );
    fn expand_collision_leaves(
        leaves: *const u32,
        count: usize,
        packed: *const u8,
        bytes: usize,
        vertices: u32,
        output: *mut u32,
        capacity: usize,
        edges: &mut u32,
    ) -> i32;
}

#[repr(C)]
struct Terrain {
    scale: Point,
    step: Point,
    lo: [i32; 3],
    hi: [i32; 3],
    reserved: u32,
    tree: u32,
    data: u32,
    vertices: u32,
}

// 00570443..00570466. Match FISTP with the guest control word. Let the
// caller retry exceptional values outside the signed 32-bit terrain range.
#[inline(always)]
fn quantize(x: f32, mode: u32) -> Option<i32> {
    if !(-2147483648.0..2147483648.0).contains(&x) {
        return None;
    }
    let n = unsafe { x.to_int_unchecked::<i32>() };
    let rem = x - n as f32;
    Some(match mode {
        0 if rem.abs() > 0.5 || (rem.abs() == 0.5 && n & 1 != 0) => {
            n + if rem > 0. { 1 } else { -1 }
        }
        1 if rem < 0. => n - 1,
        2 if rem > 0. => n + 1,
        _ => n,
    })
}

#[inline(always)]
fn span(bytes: usize, offset: u32, len: usize) -> bool {
    (offset as usize) <= bytes && len <= bytes - offset as usize
}
