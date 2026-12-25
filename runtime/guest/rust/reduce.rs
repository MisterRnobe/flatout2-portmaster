//! FlatOut2.exe 0056F7D0. Select a contact patch from at most 32 points.
#![no_std]
#![feature(core_float_math)]

use core::f32::math::sqrt;

type Point = [f32; 3];

#[repr(C)]
#[derive(Clone, Copy)]
pub struct Contact {
    world: Point,
    normal: Point,
    velocity: Point,
    local: Point,
    depth: f32,
    surface: u32,
}
const _: () = assert!(size_of::<Contact>() == 56);

fn length_squared([x, y, z]: Point) -> f32 {
    (y * y + z * z) + x * x
}

/// 005B1940. Choose the better conditioned plane for the first tangent.
fn tangent_basis([x, y, z]: Point) -> [Point; 2] {
    if z.abs() > core::f32::consts::FRAC_1_SQRT_2 {
        let d = y * y + z * z;
        let s = 1. / sqrt(d);
        let u = [0., -(s * z), s * y];
        [u, [s * d, -(u[2] * x), u[1] * x]]
    } else {
        let d = y * y + x * x;
        let s = 1. / sqrt(d);
        let u = [-(s * y), s * x, 0.];
        [u, [-(u[1] * z), u[0] * z, s * d]]
    }
}

struct Extrema {
    low: f32,
    high: f32,
    first: usize,
    last: usize,
}
impl Extrema {
    fn new(v: f32) -> Self {
        Self {
            low: v,
            high: v,
            first: 0,
            last: 0,
        }
    }
    fn visit(&mut self, i: usize, v: f32) {
        if v < self.low {
            self.low = v;
            self.first = i;
        } else if v > self.high {
            self.high = v;
            self.last = i;
        }
    }
}

// 0056FAB2..0056FDC2 uses different float addition orders in the unrolled
// loop and the tail. A one-ulp difference can change which point wins a tie.
#[inline(always)]
fn project(p: Point, t: Point, order: usize) -> f32 {
    let (x, y, z) = (p[0] * t[0], p[1] * t[1], p[2] * t[2]);
    match order {
        0 => (y + z) + x,
        1 | 2 => (x + y) + z,
        _ => (x + z) + y,
    }
}

fn loop_edges(n: usize) -> u32 {
    (n / 4 + n % 4) as u32
}

/// # Safety
/// Caller supplies count initialized, aligned guest contacts and separate
/// writable storage for five contacts. The counter must not alias either.
#[no_mangle]
pub unsafe extern "C" fn reduce_contacts(
    input: *const Contact,
    count: usize,
    limit: u32,
    output: *mut Contact,
    backedges: &mut u32,
) -> i32 {
    if !(1..=32).contains(&count) {
        return -1;
    }
    let contacts = core::slice::from_raw_parts(input, count);
    let mut best = 0;
    let mut depth = -1.;
    let mut sum = [0.; 3];
    for (i, c) in contacts.iter().enumerate() {
        for j in 0..3 {
            sum[j] += c.normal[j];
        }
        if c.depth > depth {
            depth = c.depth;
            best = i;
        }
    }
    let mut edges = loop_edges(count);
    let deepest = input.add(best);
    if limit < 5 {
        output.write(*deepest);
        *backedges = backedges.wrapping_add(edges);
        return 1;
    }
    if length_squared(sum) <= 0.00001 {
        sum = (*deepest).normal;
    }
    let s = 1. / sqrt(length_squared(sum));
    let [u, v] = tangent_basis(sum.map(|x| x * s));
    let mut a = Extrema::new(project((*input).world, u, 0));
    let mut b = Extrema::new(project((*input).world, v, 0));
    let grouped = (count - 1) & !3;
    for (j, c) in contacts[1..].iter().enumerate() {
        let order = if j < grouped { j & 3 } else { 3 };
        a.visit(j + 1, project(c.world, u, order));
        b.visit(j + 1, project(c.world, v, order));
    }
    edges += loop_edges(count - 1) + 4;
    let mut selected = [best; 5];
    let mut n = 1;
    'candidate: for i in [a.first, a.last, b.first, b.last] {
        for &prior in selected.get_unchecked(..n) {
            if prior == i {
                continue 'candidate;
            }
            edges += 1;
        }
        // One initial contact and at most four distinct extrema.
        *selected.get_unchecked_mut(n) = i;
        n += 1;
    }
    for (j, &i) in selected.get_unchecked(..n).iter().enumerate() {
        output.add(j).write(*input.add(i));
    }
    *backedges = backedges.wrapping_add(edges + loop_edges(n));
    n as i32
}
