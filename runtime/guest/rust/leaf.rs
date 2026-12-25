//! Collision tree leaf 0x562BB0. Same single-precision operation order as
//! the local x87 window. Inputs are shared, aligned and valid for this call.
#![no_std]
#![feature(portable_simd)]

use core::simd::{cmp::SimdPartialOrd, f32x4, i32x4, num::SimdFloat, num::SimdInt};

/// FlatOut2.exe @ 0x00562BB0. Test a scaled tree leaf against the query box.
#[export_name = "fo2_leaf_rust"]
pub extern "C" fn intersects_leaf_bounds(
    lo: &[i32; 3],
    hi: &[i32; 3],
    scale: &[f32; 3],
    basis: &[f32; 16],
    bounds: &[f32; 16],
) -> i32 {
    let mut center = [0.; 3];
    let mut span = [0.; 3];
    for i in 0..3 {
        let a = lo[i] as f32 * scale[i];
        let b = hi[i] as f32 * scale[i];
        center[i] = basis[12 + i] - (a + b);
        span[i] = b - a;
    }
    for i in 0..3 {
        let project = |v: [f32; 3], m: &[f32; 16]| v[0] * m[i] + v[1] * m[i + 4] + v[2] * m[i + 8];
        if project(span, bounds) + bounds[12 + i] - project(center, basis).abs() < 0. {
            return 0;
        }
    }
    1
}

#[inline(always)]
fn project(v: f32x4, m: &[f32; 16]) -> f32x4 {
    f32x4::from_slice(&m[0..4]) * f32x4::splat(v[0])
        + f32x4::from_slice(&m[4..8]) * f32x4::splat(v[1])
        + f32x4::from_slice(&m[8..12]) * f32x4::splat(v[2])
}

/// FlatOut2.exe @ 0x00562BB0. Evaluate the same three axes in parallel.
#[export_name = "fo2_leaf_rust_simd"]
pub extern "C" fn intersects_leaf_bounds_simd(
    lo: &[i32; 3],
    hi: &[i32; 3],
    scale: &[f32; 3],
    basis: &[f32; 16],
    bounds: &[f32; 16],
) -> i32 {
    let s = f32x4::from_array([scale[0], scale[1], scale[2], 0.]);
    let scaled = |v: &[i32; 3]| i32x4::from_array([v[0], v[1], v[2], 0]).cast::<f32>() * s;
    let a = scaled(lo);
    let b = scaled(hi);
    let center = f32x4::from_slice(&basis[12..]) - (a + b);
    let x = project(center, basis);
    let r = project(b - a, bounds) + f32x4::from_slice(&bounds[12..]);
    let miss = (r - x.abs()).simd_lt(f32x4::splat(0.)).to_array();
    i32::from(!(miss[0] | miss[1] | miss[2]))
}
