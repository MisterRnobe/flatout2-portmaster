//! FlatOut2.exe 0056D6D0. Transform a local box into a world-space AABB.
//! The guest matrix uses four 16-byte columns. The result is packed XYZ,XYZ.
#![no_std]
#![feature(portable_simd)]

use core::simd::{f32x4, num::SimdFloat};

type Point = [f32; 3];
type Matrix = [f32; 16];

/// 0056D6E7..0056D73F adds X,Y,Z in that order. The extent calculation
/// at 0056D7F2..0056D826 instead adds absolute products in Z,Y,X order.
#[no_mangle]
pub extern "C" fn transform_box_bounds(
    output: &mut [Point; 2],
    matrix: &Matrix,
    center: &Point,
    half: &Point,
) {
    for i in 0..3 {
        let (x, y, z) = (matrix[i], matrix[4 + i], matrix[8 + i]);
        output[0][i] = ((center[0] * x + center[1] * y) + center[2] * z) + matrix[12 + i];
        output[1][i] = ((half[2] * z).abs() + (half[1] * y).abs()) + (half[0] * x).abs();
    }
}

/// 0056D6D0, parallel XYZ coordinates. The fourth lane is never stored.
#[no_mangle]
pub extern "C" fn transform_box_bounds_simd(
    output: &mut [Point; 2],
    matrix: &Matrix,
    center: &Point,
    half: &Point,
) {
    let x = f32x4::from_slice(&matrix[..4]);
    let y = f32x4::from_slice(&matrix[4..8]);
    let z = f32x4::from_slice(&matrix[8..12]);
    let translation = f32x4::from_slice(&matrix[12..]);
    let world = ((x * f32x4::splat(center[0]) + y * f32x4::splat(center[1]))
        + z * f32x4::splat(center[2]))
        + translation;
    let extent = ((z * f32x4::splat(half[2])).abs() + (y * f32x4::splat(half[1])).abs())
        + (x * f32x4::splat(half[0])).abs();
    *output = [
        [world[0], world[1], world[2]],
        [extent[0], extent[1], extent[2]],
    ];
}
