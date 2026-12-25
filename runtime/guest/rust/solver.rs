//! FlatOut 2 rigid body step. Addresses are byte offsets in the guest arena.
#![no_std]
#![feature(core_intrinsics)]
#![cfg_attr(
    all(target_arch = "arm", target_feature = "neon"),
    feature(portable_simd, stdarch_arm_neon_intrinsics)
)]
#![allow(internal_features)]
use core::mem::MaybeUninit;
#[cfg(all(target_arch = "arm", target_feature = "neon"))]
use core::simd::f32x4;
type V = [f32; 3];
type Matrix = [[f32; 4]; 3];
#[derive(Clone, Copy)]
struct Arena(*mut u8);
impl Arena {
    unsafe fn get<T: Copy>(self, a: u32) -> T {
        self.0.add(a as usize).cast::<T>().read()
    }
    unsafe fn set<T>(self, a: u32, x: T) {
        self.0.add(a as usize).cast::<T>().write(x)
    }
    unsafe fn u(self, a: u32) -> u32 {
        self.get(a)
    }
    unsafe fn f(self, a: u32) -> f32 {
        self.get(a)
    }
    unsafe fn v(self, a: u32) -> V {
        self.get(a)
    }
}
fn dot(a: V, b: V) -> f32 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}
fn mul(m: Matrix, v: V) -> V {
    m.map(|[x, y, z, _]| dot([x, y, z], v))
}
fn cross([x, y, z]: V, [a, b, c]: V) -> V {
    [y * c - z * b, z * a - x * c, x * b - y * a]
}

// 0052AC80. The scaled columns have already rounded to f32 here.
fn multiply_transposed(r: Matrix, s: [V; 3]) -> Matrix {
    core::array::from_fn(|i| {
        let row: V = core::array::from_fn(|j| {
            (r[0][i] as f64 * s[0][j] as f64
                + r[1][i] as f64 * s[1][j] as f64
                + r[2][i] as f64 * s[2][j] as f64) as f32
        });
        [row[0], row[1], row[2], 0.]
    })
}
// 00572C10
#[cfg(not(all(target_arch = "arm", target_feature = "neon", not(scalar_inertia))))]
fn world_inertia(r: Matrix, d: V, mass: f32) -> Matrix {
    multiply_transposed(
        r,
        core::array::from_fn(|k| core::array::from_fn(|j| r[k][j] * (d[k] * mass))),
    )
}
#[cfg(all(target_arch = "arm", target_feature = "neon", not(scalar_inertia)))]
fn world_inertia(r: Matrix, d: V, mass: f32) -> Matrix {
    // Scale in f32, then retain the guest f64 accumulation in 0052AC80.
    let scale = f32x4::from_array([d[0], d[1], d[2], 0.]) * f32x4::splat(mass);
    multiply_transposed(
        r,
        core::array::from_fn(|k| {
            let v = f32x4::from_array(r[k]) * f32x4::splat(scale[k]);
            [v[0], v[1], v[2]]
        }),
    )
}
// 00572CE0
// Keep the contact loop from spilling registers when both tensors are inlined.
#[cfg_attr(
    all(target_arch = "arm", target_feature = "neon", not(scalar_inertia)),
    inline(never)
)]
fn gyroscopic_torque(t: V, w: V, inertia: Matrix) -> V {
    let g = cross(w, mul(inertia, w));
    core::array::from_fn(|i| t[i] - g[i])
}
// 0052A170. Keep the original mixed precision and intermediate stores.
fn rotation_matrix([x, y, z, w]: [f32; 4]) -> Matrix {
    let xx = 2. * x * x;
    let (xy, xz) = (2. * y * x, 2. * z * x);
    let (wx, wy, wz) = (2. * x * w, 2. * y * w, 2. * z * w);
    let (y, z) = (y as f64, z as f64);
    let (yy, zz, yz) = (2. * y * y, 2. * z * z, 2. * z * y);
    [
        [(1. - yy - zz) as f32, xy + wz, xz - wy, 0.],
        [
            xy - wz,
            (1. - xx as f64 - zz) as f32,
            (wx as f64 + yz) as f32,
            0.,
        ],
        [
            xz + wy,
            (yz - wx as f64) as f32,
            ((1. - xx) as f64 - yy) as f32,
            0.,
        ],
    ]
}
// 00564640
#[cfg(not(all(target_arch = "arm", target_feature = "neon", not(scalar_integration))))]
unsafe fn integrate_body(a: Arena, b: u32, dt: f32, inv: Matrix) {
    let dv = dt * a.f(b + 0xdc);
    let dw = mul(inv, a.v(b + 0x100).map(|x| x * dt));
    let mut omega = a.v(b + 0xe0);
    let mut pos = a.v(b + 48);
    let mut vel = a.v(b + 0xd0);
    let force = a.v(b + 0xf0);
    for i in 0..3 {
        vel[i] += dv * force[i];
        pos[i] += dt * vel[i];
        omega[i] += dw[i];
        let lo = a.f(0x69d36c + i as u32 * 4);
        let hi = a.f(0x69d378 + i as u32 * 4);
        if omega[i] < lo {
            omega[i] = lo
        }
        if omega[i] > hi {
            omega[i] = hi
        }
    }
    let [x, y, z, w]: [f32; 4] = a.get(b + 0xc0);
    let [u, v, r] = omega;
    let h = dt * 0.5;
    let q = [
        x + h * (v * z + u * w - r * y),
        y + h * (v * w - u * z + r * x),
        z + h * (u * y - v * x + r * w),
        w + h * (-u * x - v * y - r * z),
    ];
    let scale =
        1. / core::intrinsics::sqrtf32(dot([q[0], q[1], q[2]], [q[0], q[1], q[2]]) + q[3] * q[3]);
    let q = q.map(|x| x * scale);
    a.set(b + 0xc0, q);
    a.set(b, rotation_matrix(q));
    a.set(b + 48, pos);
    a.set(b + 60, 1f32);
    a.set(b + 0xd0, vel.map(|x| x - (dt * 0.01) * x));
    a.set(b + 0xe0, omega.map(|x| x - (dt * 0.05) * x));
    a.set(b + 0xf0, [0u32; 3]);
    a.set(b + 0x100, [0u32; 3]);
    a.set(b + 0xb8, a.u(b + 0xb8) | 16);
}
#[cfg(all(target_arch = "arm", target_feature = "neon", not(scalar_integration)))]
unsafe fn integrate_body(a: Arena, b: u32, dt: f32, inv: Matrix) {
    use core::simd::{cmp::SimdPartialOrd, Select};
    // All four-word loads stay inside the body. The last lane can be an
    // adjacent field, so reduce and store only XYZ (position.w is always 1).
    let read = |addr| f32x4::from_array(a.get(addr));
    let xyz = |v: f32x4| [v[0], v[1], v[2]];
    let dv = f32x4::splat(dt * a.f(b + 0xdc));
    let t = f32x4::splat(dt);
    let vel = read(b + 0xd0) + dv * read(b + 0xf0);
    let pos = read(b + 48) + t * vel;
    let rhs = read(b + 0x100) * t;
    let [x, y, z] = inv.map(|row| f32x4::from_array(row) * rhs);
    let dw = [x[0] + x[1] + x[2], y[0] + y[1] + y[2], z[0] + z[1] + z[2]];
    let omega = read(b + 0xe0) + f32x4::from_array([dw[0], dw[1], dw[2], 0.]);
    let bounds = |addr| {
        let [x, y, z] = a.v(addr);
        f32x4::from_array([x, y, z, 0.])
    };
    let lo = bounds(0x69d36c);
    let hi = bounds(0x69d378);
    let omega = omega.simd_lt(lo).select(lo, omega);
    let omega = omega.simd_gt(hi).select(hi, omega);
    let [x, y, z, w]: [f32; 4] = a.get(b + 0xc0);
    let [u, v, r] = xyz(omega);
    let h = dt * 0.5;
    // Quaternion derivative, with the original grouping per component.
    let u1 = f32x4::from_array([w, -z, y, -x]) * f32x4::splat(u);
    let v1 = f32x4::from_array([z, w, -x, -y]) * f32x4::splat(v);
    let r1 = f32x4::from_array([-y, x, w, -z]) * f32x4::splat(r);
    let q = f32x4::from_array([x, y, z, w]) + f32x4::splat(h) * ((u1 + v1) + r1);
    let scale =
        1. / core::intrinsics::sqrtf32(dot([q[0], q[1], q[2]], [q[0], q[1], q[2]]) + q[3] * q[3]);
    let q = (q * f32x4::splat(scale)).to_array();
    a.set(b + 0xc0, q);
    a.set(b, rotation_matrix(q));
    a.set(b + 48, [pos[0], pos[1], pos[2], 1.]);
    a.set(b + 0xd0, xyz(vel - f32x4::splat(dt * 0.01) * vel));
    a.set(b + 0xe0, xyz(omega - f32x4::splat(dt * 0.05) * omega));
    a.set(b + 0xf0, [0u32; 3]);
    a.set(b + 0x100, [0u32; 3]);
    a.set(b + 0xb8, a.u(b + 0xb8) | 16);
}
type Contact = unsafe extern "C" fn(u32, u32, u32, u32, u32);
// The player bridge accepts up to 32 bodies per island. Larger standalone
// islands keep their excess matrices at the original 64-byte guest stride.
const LOCAL_BODIES: usize = 32;
unsafe fn inverse_at(local: &[Matrix], a: Arena, sp: u32, index: u32) -> Matrix {
    match local.get(index as usize) {
        Some(m) => *m,
        None => a.get(sp + 64 * index),
    }
}
/// 00573780. Caller supplies valid body/joint vectors and aligned guest stack.
/// Returns the guest backedge count excluding those charged by callbacks.
/// native=0 keeps the guest LCP for differential measurements. The optional
/// audit callback inspects solver inputs (0) and multipliers (1).
/// With no guest callbacks, u32::MAX signals that the caller must undo
/// partial body/world writes and run the complete original island.
///
/// # Safety
/// All guest structures and the scratch stack must be valid, aligned and
/// live for the duration of this call. Callbacks use the same arena and
/// must preserve the caller's live vectors and stack frames.
#[no_mangle]
pub unsafe extern "C" fn step_rigid_bodies(
    ram: *mut u8,
    world: u32,
    bodies: u32,
    joints: u32,
    top: u32,
    contact: Option<Contact>,
    solve: Option<Solve>,
    native: u32,
    audit: Option<Audit>,
) -> u32 {
    let a = Arena(ram);
    let base = a.u(bodies);
    let first = a.u(joints);
    let n = (a.u(bodies + 4) - base) / 4;
    let m = (a.u(joints + 4) - first) / 4;
    let frame = (top - 12) & !15;
    let sp = frame - 0xb0 - n * 64;
    let mut buffer = [core::mem::MaybeUninit::<Matrix>::uninit(); LOCAL_BODIES];
    let dt = a.f(world + 0x20724);
    a.set(world + 0x20730, dt);
    a.set(world + 0x20734, a.u(world + 0x20728));
    for i in 0..n {
        let b = a.u(base + 4 * i);
        a.set(b + 0xec, i);
        let shape = a.u(b + 0xbc);
        let r = a.get(b);
        let inertia = world_inertia(r, a.v(shape + 32), a.f(b + 0x10c));
        let inverse = world_inertia(r, a.v(shape + 48), a.f(b + 0xdc));
        if let Some(slot) = buffer.get_mut(i as usize) {
            slot.write(inverse);
        } else {
            a.set(sp + i * 64, inverse);
        }
        a.set(
            b + 0x100,
            gyroscopic_torque(a.v(b + 0x100), a.v(b + 0xe0), inertia),
        );
    }
    // The loop above writes every entry in this prefix, including for
    // islands with more than LOCAL_BODIES members. Never expose the suffix.
    let local = core::slice::from_raw_parts(
        buffer.as_ptr().cast::<Matrix>(),
        (n as usize).min(LOCAL_BODIES),
    );
    let mut edges = 0;
    for i in 0..m {
        let j = a.u(first + i * 4);
        if a.u(j + 8) & 4 == 0 {
            continue;
        }
        if a.u(j) == 0x67bc0c && a.u(j + 0x34) == 0 {
            // A normal alone or a normal plus both friction tangents.
            // Fixed bounds let ARM reuse rows while constructing the matrix.
            let count = if contact_rows(a.u(j + 8)) == 3 {
                solve_contact::<3>(a, world, j, local, sp, solve, native, audit)
            } else {
                solve_contact::<1>(a, world, j, local, sp, solve, native, audit)
            };
            if count == u32::MAX {
                return count;
            }
            edges += count;
        } else {
            let Some(contact) = contact else {
                return u32::MAX;
            };
            // A guest joint needs guest pointers to the participating matrices.
            for k in 0..2 {
                let b = a.u(j + 0x18 + 16 * k);
                a.set(frame - 0x3c + k * 4, b);
                if b != 0 {
                    let i = a.u(b + 0xec);
                    let dst = sp + 64 * i;
                    if let Some(m) = local.get(i as usize) {
                        a.set(dst, *m);
                    }
                    a.set(frame - 0x44 + k * 4, dst);
                }
            }
            contact(world, j, frame - 0x3c, frame - 0x44, sp);
        }
    }
    for i in 0..n {
        let b = a.u(base + 4 * i);
        integrate_body(a, b, dt, inverse_at(local, a, sp, i));
        a.set(b + 0xec, 1u32);
    }
    edges + 8 * n + m + n / 64
}

// 0056F2B0. One normal, optionally two tangents.
fn contact_rows(flags: u32) -> u32 {
    if flags & 1 != 0 {
        3
    } else {
        1
    }
}

// 005B1940, with double x87 temporaries outside the physics float range.
fn tangents([x, y, z]: V) -> [V; 2] {
    let (x, y, z) = (x as f64, y as f64, z as f64);
    if z.abs() > core::f32::consts::FRAC_1_SQRT_2 as f64 {
        let d = y * y + z * z;
        let s = 1. / core::intrinsics::sqrtf64(d);
        let u = [0., (-s * z) as f32, (s * y) as f32];
        [u, [(s * d) as f32, -u[2] * (x as f32), u[1] * (x as f32)]]
    } else {
        let d = y * y + x * x;
        let s = 1. / core::intrinsics::sqrtf64(d);
        [
            [(-s * y) as f32, (s * x) as f32, 0.],
            [(-s * x * z) as f32, (-s * y * z) as f32, (s * d) as f32],
        ]
    }
}
#[derive(Clone, Copy)]
#[repr(C)]
struct Row {
    linear: V,
    pad: f32,
    angular: V,
    pad2: f32,
}
impl Row {
    fn new(linear: V, angular: V) -> Self {
        Self {
            linear,
            angular,
            pad: 0.,
            pad2: 0.,
        }
    }
    fn product(self, b: Self) -> f32 {
        dot(self.linear, b.linear)
            + self.angular[0] * b.angular[0]
            + self.angular[1] * b.angular[1]
            + self.angular[2] * b.angular[2]
    }
    fn subtract(self, mut x: f32, b: Self) -> f32 {
        for i in 0..3 {
            x -= self.linear[i] * b.linear[i]
        }
        for i in 0..3 {
            x -= self.angular[i] * b.angular[i]
        }
        x
    }
}
// Rows are stored per body. Only the lower triangle is read by the native
// LCP. Materialize the mirrored, padded guest layout only for audit or C.
struct ContactSystem<const N: usize> {
    // contact_jacobian initializes slot zero and any slot with a body.
    // A missing second body leaves its slot unread.
    rows: [MaybeUninit<[Row; N]>; 2],
    matrix: [V; 3],
    rhs: V,
    bias: f32,
    softness: V,
    friction: f32,
}
impl<const N: usize> ContactSystem<N> {
    #[inline(never)]
    unsafe fn publish(&self, a: Arena, s: u32, two_bodies: bool) {
        for (side, rows) in self.rows.iter().take(1 + two_bodies as usize).enumerate() {
            for (i, row) in rows.assume_init_ref().iter().enumerate() {
                a.set(s + 32 * (side * N + i) as u32, *row);
            }
        }
        for i in 0..N {
            let k = 4 * i as u32;
            for j in 0..N {
                a.set(
                    s + 0x180 + 32 * i as u32 + 4 * j as u32,
                    self.matrix[i.max(j)][i.min(j)],
                );
            }
            a.set(s + 0x240 + k, if i == 0 { self.bias } else { 0. });
            a.set(s + 0x260 + k, self.softness[i]);
            a.set(s + 0x280 + k, if i == 0 { 0. } else { -self.friction });
            a.set(
                s + 0x2a0 + k,
                if i == 0 { f32::INFINITY } else { self.friction },
            );
            a.set(s + 0x300 + k, self.rhs[i]);
            a.set(s + 0x320 + k, if i == 0 { u32::MAX } else { 0 });
        }
    }
}
// 0056F2D0. Each output is a pair of padded XYZ vectors.
#[cfg(all(target_arch = "arm", target_feature = "neon"))]
#[inline(never)]
unsafe fn write_jacobian_rows<const N: usize>(
    rows: &mut MaybeUninit<[Row; N]>,
    point: *const u8,
    position: *const u8,
    directions: &[[f32; 4]; 3],
    sign: u32,
) {
    const { assert!(N == 1 || N == 3) };
    const _: () = assert!(size_of::<Row>() == 32);
    // Both positions have four readable words. The fourth is replaced before
    // the cross product. Directions also repeat X in lane 3 for the rotates.
    // Each store initializes one complete Row, including both padding words.
    core::arch::asm!(
        "vld1.32 {{d0-d1}}, [{point}]",
        "vld1.32 {{d2-d3}}, [{pos}]",
        "vsub.f32 q0,q0,q1",
        // Pack the contact arm as [x,y,z,x], then rotate to yzx and zxy.
        "vdup.32 d2,d0[0]",
        "vtrn.32 d1,d2",
        "vext.32 q1,q0,q0,#1",
        "vext.32 q0,q0,q1,#2",
        "vdup.32 q5,{sign}",
        ".rept {count}",
        "vld1.32 {{d4-d5}}, [{dirs}]!",
        "veor q2,q2,q5",
        "vext.32 q4,q2,q2,#1",
        "vext.32 q3,q2,q4,#2",
        // ARMv7 VMLS rounds its product separately from the subtraction.
        "vmul.f32 q3,q1,q3",
        "vmls.f32 q3,q0,q4",
        "vmov.32 d5[1], {zero}",
        "vmov.32 d7[1], {zero}",
        "vst1.32 {{d4-d7}}, [{rows}]!",
        ".endr",
        point = in(reg) point, pos = in(reg) position,
        dirs = inout(reg) directions.as_ptr() => _, rows = inout(reg) rows.as_mut_ptr() => _,
        count = const N, sign = in(reg) sign, zero = in(reg) 0u32,
        out("q0") _, out("q1") _, out("q2") _, out("q3") _, out("q4") _, out("q5") _,
        options(nostack, preserves_flags),
    );
}

// 0056F2D0
unsafe fn contact_jacobian<const N: usize>(
    a: Arena,
    world: u32,
    j: u32,
    sys: &mut ContactSystem<N>,
    bodies: [u32; 2],
) {
    let n = N;
    let p = a.u(j + 0x38);
    let normal = a.v(p + 12);
    let flags = a.u(j + 8);
    let [t, u] = if n == 3 {
        tangents(normal)
    } else {
        [[0.; 3]; 2]
    };
    #[cfg(all(target_arch = "arm", target_feature = "neon"))]
    let directions = [normal, t, u].map(|[x, y, z]| [x, y, z, x]);
    #[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
    let point = a.v(p);
    let mut speed = 0.;
    for (side, b) in bodies.into_iter().enumerate() {
        if b == 0 {
            if side == 0 {
                // Preserve the zero rows for the guest fallback when the
                // original loop stops before constructing either body.
                let zero = [Row::new([0.; 3], [0.; 3]); N];
                sys.rows = [MaybeUninit::new(zero); 2];
            }
            break;
        }
        let rows = &mut sys.rows[side];
        #[cfg(all(target_arch = "arm", target_feature = "neon"))]
        write_jacobian_rows(
            rows,
            a.0.add(p as usize),
            a.0.add((b + 48) as usize),
            &directions,
            (side as u32) << 31,
        );
        #[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
        {
            let pos = a.v(b + 48);
            let arm = core::array::from_fn(|i| point[i] - pos[i]);
            let directions = [normal, t, u];
            rows.write(core::array::from_fn(|i| {
                let d = directions[i];
                let d = if side == 0 { d } else { d.map(|x| -x) };
                Row::new(d, cross(arm, d))
            }));
        }
        if flags & 2 != 0 {
            let rows = rows.assume_init_ref();
            let d = rows[0].linear;
            let spin = rows[0].angular;
            let w = a.v(b + 0xe0);
            let v = a.v(b + 0xd0);
            let x = spin[2] * w[2] + spin[1] * w[1] + v[2] * d[2] + v[1] * d[1];
            speed += if side == 0 {
                x + spin[0] * w[0] + v[0] * d[0]
            } else {
                x + v[0] * d[0] + spin[0] * w[0]
            };
        }
    }
    let mut c = a.f(p + 48).clamp(0., 0.5) * (a.f(world + 0x2073c) * a.f(world + 0x20728));
    if speed < -0.05 && -speed * a.f(j + 0x3c) > c {
        c = -speed * a.f(j + 0x3c)
    }
    sys.bias = c;
    if flags & 8 != 0 {
        sys.softness[0] = 1e-5;
    }
}
// 00572DA0, 00572E60
fn weighted_jacobian(row: Row, im: f32, m: Matrix) -> Row {
    let v = row.angular;
    Row::new(
        row.linear.map(|x| x * im),
        core::array::from_fn(|i| v[0] * m[0][i] + v[1] * m[1][i] + v[2] * m[2][i]),
    )
}
// ARMv7 NEON, 00572DA0 + 005720A0. Use the existing padded row layout.
// Lane i computes weighted(row i) dot row k. Only i <= k is consumed.
// Keep VMLA (non-fused on ARMv7) and guest addition order. NEON may flush
// subnormals, so equivalence tests cover the actual physics input range.
#[cfg(all(target_arch = "arm", target_feature = "neon"))]
#[inline(never)]
fn friction_matrix(rows: &[Row; 3], out: &mut [V; 3], im: f32, m: &Matrix, scale: f32, add: bool) {
    const _: () = assert!(size_of::<Row>() == 32);
    // SAFETY: three consecutive 32-byte rows, three 16-byte matrix rows
    // and exactly nine 4-byte outputs. No stronger alignment is assumed.
    unsafe {
        core::arch::asm!(
            // q0/q2/q4 are linear rows, q1/q3/q5 angular rows.
            "vld1.32 {{d0-d3}}, [{r}]!",
            "vld1.32 {{d4-d7}}, [{r}]!",
            "vld1.32 {{d8-d11}}, [{r}]",
            "vmov d12, {im}, {scale}",
            // Transpose the scaled linear rows into q8..q10.
            "vmul.f32 q8, q0, d12[0]",
            "vmul.f32 q9, q2, d12[0]",
            "vmul.f32 q10, q4, d12[0]",
            "veor q11,q11,q11",
            "vtrn.32 q8,q9",
            "vtrn.32 q10,q11",
            "vswp d17,d20",
            "vswp d19,d22",
            // Scale inverse inertia, multiply by angular rows, transpose.
            "vld1.32 {{d22-d25}}, [{m}]!",
            "vld1.32 {{d26-d27}}, [{m}]",
            "vmul.f32 q11,q11,d12[1]",
            "vmul.f32 q12,q12,d12[1]",
            "vmul.f32 q13,q13,d12[1]",
            "vmul.f32 q14,q11,d2[0]",
            "vmul.f32 q15,q11,d6[0]",
            "vmul.f32 q7,q11,d10[0]",
            "vmla.f32 q14,q12,d2[1]",
            "vmla.f32 q15,q12,d6[1]",
            "vmla.f32 q7,q12,d10[1]",
            "vmla.f32 q14,q13,d3[0]",
            "vmla.f32 q15,q13,d7[0]",
            "vmla.f32 q7,q13,d11[0]",
            "veor q6,q6,q6",
            "vtrn.32 q14,q15",
            "vtrn.32 q7,q6",
            "vswp d29,d14",
            "vswp d31,d12",
            // Accumulate six ordered terms for each of three columns.
            "vmul.f32 q11,q8,d0[0]",
            "vmul.f32 q12,q8,d4[0]",
            "vmul.f32 q13,q8,d8[0]",
            "vmla.f32 q11,q9,d0[1]",
            "vmla.f32 q12,q9,d4[1]",
            "vmla.f32 q13,q9,d8[1]",
            "vmla.f32 q11,q10,d1[0]",
            "vmla.f32 q12,q10,d5[0]",
            "vmla.f32 q13,q10,d9[0]",
            "vmla.f32 q11,q14,d2[0]",
            "vmla.f32 q12,q14,d6[0]",
            "vmla.f32 q13,q14,d10[0]",
            "vmla.f32 q11,q15,d2[1]",
            "vmla.f32 q12,q15,d6[1]",
            "vmla.f32 q13,q15,d10[1]",
            "vmla.f32 q11,q7,d3[0]",
            "vmla.f32 q12,q7,d7[0]",
            "vmla.f32 q13,q7,d11[0]",
            "cmp {add}, #0",
            "bne 2f",
            // First body: store all three columns directly.
            "vst1.32 {{d22}}, [{dst}]!",
            "vst1.32 {{d23[0]}}, [{dst}]!",
            "vst1.32 {{d24}}, [{dst}]!",
            "vst1.32 {{d25[0]}}, [{dst}]!",
            "vst1.32 {{d26}}, [{dst}]!",
            "vst1.32 {{d27[0]}}, [{dst}]",
            "b 3f",
            "2:",
            // Second body: update only the lower triangle. The diagonal
            // aliases in the guest, so compute (term + old) + term there.
            "vld1.32 {{d0[]}}, [{dst}]",
            "vadd.f32 d0,d22,d0",
            "vadd.f32 d0,d0,d22",
            "vst1.32 {{d0[0]}}, [{dst}]!",
            "add {dst}, {dst}, #8",
            "vmov.i64 d4, #0xffffffff00000000",
            "vld1.32 {{d0}}, [{dst}]",
            "vadd.f32 d0,d24,d0",
            "vadd.f32 d1,d0,d24",
            "vbit d0,d1,d4",
            "vst1.32 {{d0}}, [{dst}]!",
            "add {dst}, {dst}, #4",
            "vld1.32 {{d0}}, [{dst}]",
            "vadd.f32 d0,d26,d0",
            "vst1.32 {{d0}}, [{dst}]!",
            "vld1.32 {{d0[]}}, [{dst}]",
            "vadd.f32 d0,d27,d0",
            "vadd.f32 d0,d0,d27",
            "vst1.32 {{d0[0]}}, [{dst}]",
            "3:",
            r=inout(reg) rows.as_ptr()=>_,m=inout(reg) m.as_ptr()=>_,
            im=in(reg) im.to_bits(),scale=in(reg) scale.to_bits(),
            dst=inout(reg) out.as_mut_ptr()=>_, add=in(reg) add as u32,
            out("q0") _,out("q1") _,out("q2") _,out("q3") _,
            out("q4") _,out("q5") _,out("q6") _,out("q7") _,
            out("q8") _,out("q9") _,out("q10") _,out("q11") _,
            out("q12") _,out("q13") _,out("q14") _,out("q15") _,
            options(nostack),
        );
    }
}

// 005720A0 / 00572250. Keep the original order of each dot product.
fn constraint_matrix<const N: usize>(
    rows: &[Row; N],
    out: &mut [V; 3],
    im: f32,
    inv: &Matrix,
    scale: f32,
    add: bool,
) {
    #[cfg(all(target_arch = "arm", target_feature = "neon"))]
    if let Ok(three) = rows.as_slice().try_into() {
        return friction_matrix(three, out, im, inv, scale, add);
    }
    let m = inv.map(|v| v.map(|x| x * scale));
    for i in 0..N {
        let row = weighted_jacobian(rows[i], im, m);
        for k in i..N {
            let term = row.product(rows[k]);
            let mut value = term;
            if add {
                value += out[k][i];
                // 005723D8 and 005723DE alias on the diagonal.
                if i == k {
                    value += term;
                }
            }
            out[k][i] = value;
        }
    }
}
#[cfg(all(target_arch = "arm", target_feature = "neon"))]
#[inline(always)]
fn subtract_friction_velocity(rows: &[Row; 3], rhs: &mut V, v: f32x4, w: f32x4) {
    const _: () = assert!(size_of::<Row>() == 32);
    // SAFETY: the three rows are padded to eight words each. The two
    // accesses to rhs cover exactly its three words.
    unsafe {
        let v: core::arch::arm::float32x4_t = core::mem::transmute(v);
        let w: core::arch::arm::float32x4_t = core::mem::transmute(w);
        core::arch::asm!(
            "vld1.32 {{d4-d7}}, [{rows}]!",
            "vld1.32 {{d8-d11}}, [{rows}]!",
            "vld1.32 {{d12-d15}}, [{rows}]",
            "veor q9,q9,q9",
            "vld1.32 {{d18}}, [{rhs}]",
            "vld1.32 {{d19[0]}}, [{last}]",
            // Transpose the linear rows into X, Y, Z columns across contacts.
            "veor q8,q8,q8",
            "vtrn.32 q2,q4",
            "vtrn.32 q6,q8",
            "vswp d5,d12",
            "vswp d9,d16",
            // ARMv7 VMLS rounds the product before subtracting it.
            "vmls.f32 q9,q2,d0[0]",
            "vmls.f32 q9,q4,d0[1]",
            "vmls.f32 q9,q6,d1[0]",
            // Then subtract the angular terms in the same XYZ order.
            "veor q8,q8,q8",
            "vtrn.32 q3,q5",
            "vtrn.32 q7,q8",
            "vswp d7,d14",
            "vswp d11,d16",
            "vmls.f32 q9,q3,d2[0]",
            "vmls.f32 q9,q5,d2[1]",
            "vmls.f32 q9,q7,d3[0]",
            "vst1.32 {{d18}}, [{rhs}]",
            "vst1.32 {{d19[0]}}, [{last}]",
            rows = inout(reg) rows.as_ptr() => _,
            rhs = in(reg) rhs.as_mut_ptr(), last = in(reg) rhs.as_mut_ptr().add(2),
            in("q0") v, in("q1") w,
            out("q2") _, out("q3") _, out("q4") _, out("q5") _,
            out("q6") _, out("q7") _, out("q8") _, out("q9") _,
            options(nostack, preserves_flags),
        );
    }
}

// 00572420 / 005725B0
#[inline(never)]
unsafe fn subtract_velocity<const N: usize>(
    a: Arena,
    b: u32,
    inv: &Matrix,
    rows: &[Row; N],
    rhs: &mut V,
    rate: f32,
) {
    #[cfg(all(target_arch = "arm", target_feature = "neon"))]
    let (v, w) = {
        // All four-word loads stay inside the body. Only XYZ is consumed.
        let read = |offset| f32x4::from_array(a.get(b + offset));
        let rate = f32x4::splat(rate);
        let im = f32x4::splat(a.f(b + 0xdc));
        let v = read(0xd0) * rate + read(0xf0) * im;
        let [x, y, z] = a.v(b + 0x100);
        let column = |i| f32x4::from_array([inv[0][i], inv[1][i], inv[2][i], 0.]);
        let delta = (column(0) * f32x4::splat(x) + column(1) * f32x4::splat(y))
            + column(2) * f32x4::splat(z);
        let w = read(0xe0) * rate + delta;
        if let Ok(three) = rows.as_slice().try_into() {
            subtract_friction_velocity(three, rhs, v, w);
            return;
        }
        ([v[0], v[1], v[2]], [w[0], w[1], w[2]])
    };
    #[cfg(not(all(target_arch = "arm", target_feature = "neon")))]
    let (v, w) = {
        let mut v = a.v(b + 0xd0);
        let mut w = a.v(b + 0xe0);
        let force = a.v(b + 0xf0);
        let delta = mul(*inv, a.v(b + 0x100));
        for i in 0..3 {
            v[i] = v[i] * rate + force[i] * a.f(b + 0xdc);
            w[i] = w[i] * rate + delta[i];
        }
        (v, w)
    };
    for i in 0..N {
        rhs[i] = rows[i].subtract(rhs[i], Row::new(v, w));
    }
}
// 00572850
unsafe fn apply_contact_force<const N: usize>(
    a: Arena,
    b: u32,
    rows: &[Row; N],
    lambda: V,
    scale: f32,
    dt: f32,
) {
    let mut force = [0.; 3];
    let mut torque = [0.; 3];
    for i in 0..N {
        let row = rows[i];
        let x = lambda[i];
        for k in 0..3 {
            force[k] += row.linear[k] * x;
            torque[k] += row.angular[k] * x;
        }
    }
    let mut f = a.v(b + 0xf0);
    let mut t = a.v(b + 0x100);
    for k in 0..3 {
        force[k] *= scale;
        f[k] += force[k];
        t[k] += torque[k] * scale;
    }
    a.set(b + 0xf0, f);
    a.set(b + 0x100, t);
    if a.u(b + 0xb8) & 0x40000 != 0 {
        let [x, y, z] = force;
        a.set(
            b + 0x110,
            a.f(b + 0x110) + dt * core::intrinsics::sqrtf32(z * z + y * y + x * x),
        );
    }
}
type Audit = unsafe extern "C" fn(u32, u32, u32);
type Solve = unsafe extern "C" fn(u32, u32, u32);
// 00572FB0 contact vtable, without joint breakage. Guest fallback retains the original stack offsets.
unsafe fn solve_contact<const N: usize>(
    a: Arena,
    world: u32,
    j: u32,
    matrices: &[Matrix],
    sp: u32,
    solve: Option<Solve>,
    native: u32,
    audit: Option<Audit>,
) -> u32 {
    let flags = a.u(j + 8);
    let n = N as u32;
    let bodies = [a.u(j + 24), a.u(j + 40)];
    let s = sp - 32 - 0xd0 - 0x5a0;
    let rate = a.f(world + 0x20728);
    let mut sys = ContactSystem::<N> {
        rows: [MaybeUninit::uninit(); 2],
        matrix: [[0.; 3]; 3],
        rhs: [0.; 3],
        bias: 0.,
        softness: [a.f(world + 0x20738); 3],
        friction: if N == 3 { a.f(j + 64) } else { 0. },
    };
    contact_jacobian(a, world, j, &mut sys, bodies);
    sys.rhs[0] = sys.bias * rate;
    let mut edges = 3 * n;
    let scale = |side: u32| {
        if flags & (16 << side) != 0 {
            a.f(j + 16)
        } else {
            1.
        }
    };
    for side in 0..2 {
        let b = bodies[side as usize];
        if b == 0 {
            break;
        }
        let rows = sys.rows[side as usize].assume_init_ref();
        let inv: Matrix = inverse_at(matrices, a, sp, a.u(b + 0xec));
        let k = scale(side);
        constraint_matrix(rows, &mut sys.matrix, a.f(b + 0xdc) * k, &inv, k, side != 0);
        subtract_velocity(a, b, &inv, rows, &mut sys.rhs, rate);
        edges += 4 * n + n * (n + 1) / 2;
    }
    for i in 0..N {
        sys.matrix[i][i] += sys.softness[i] * rate;
    }
    let result = if native != 0 {
        solve_contact_lcp::<N>(&sys.matrix, &sys.rhs, sys.friction)
    } else {
        None
    };
    if result.is_none() || audit.is_some() {
        sys.publish(a, s, bodies[1] != 0);
    }
    let lambda = if let Some(result) = result {
        edges += result.edges;
        if let Some(check) = audit {
            check(s, n, 0);
            a.set(s + 0x240, result.x);
            check(s, n, 1);
        }
        result.x
    } else {
        let Some(solve) = solve else { return u32::MAX };
        solve(world, n, s);
        a.v(s + 0x240)
    };
    for (side, b) in bodies.into_iter().enumerate() {
        if b != 0 {
            apply_contact_force(
                a,
                b,
                sys.rows[side].assume_init_ref(),
                lambda,
                scale(side as u32),
                a.f(world + 0x20724),
            );
        }
    }
    edges
}

// 00574A50, bounded contact systems from 0056F2B0 (nub=0).
// The active set starts with the normal, then adds at most two tangents.
// Nothing is published until the whole solve succeeds, so a pivot outside
// this specialization can restart in the original solver with pristine input.
struct Solution {
    x: V,
    edges: u32,
}

impl Solution {
    fn inactive(edges: u32) -> Self {
        Self { x: [0.; 3], edges }
    }
}

// 00574030. The two-row path at 0057452F subtracts from the second
// component. The positive direction also has a distinct addition order.
fn contact_direction(
    a00_inv: f32,
    l10: f32,
    d1_inv: f32,
    a20: f32,
    a21: f32,
    a22: f32,
    positive: bool,
) -> V {
    let v0 = a20 * a00_inv;
    let v1 = (a21 - a20 * l10) * d1_inv;
    let v1 = v1 - v1 * l10;
    if positive {
        [-v0, -v1, (-v1 * a21 + a22) - v0 * a20]
    } else {
        [v0, v1, (v1 * a21 + v0 * a20) - a22]
    }
}

// 00573B80, extend the contact LDLᵀ factorization by the first tangent.
// No third diagonal is needed after accepting the last row.
fn extend_factor(a10: f32, inv: f32, a11: f32) -> (f32, f32) {
    let l = a10 * inv;
    (l, 1. / (a11 - a10 * l))
}

#[inline(never)]
fn solve_contact_lcp<const N: usize>(mat: &[V; 3], rhs: &V, friction: f32) -> Option<Solution> {
    // Initial permutation, main loop and scatter. The friction bounds
    // are scaled exactly once, using the initial normal impulse.
    // Three n-row loops, n*(n-1)/2 products, and for friction
    // n copies and n-1 bound updates. Charge pivot loops separately.
    let mut edges = if N == 1 { 3 } else { 17 };
    let residual = 0f32 - rhs[0];
    if residual >= 0. {
        return Some(Solution::inactive(edges));
    }
    let inv = 1. / mat[0][0];
    let mut x0 = (-inv) * residual;
    if !(x0 > 0.) {
        return None;
    }
    edges += 1;
    if N == 1 {
        return Some(Solution {
            x: [x0, 0., 0.],
            edges,
        });
    }
    let limit = (x0 * friction).abs();
    if limit == 0. {
        return Some(Solution {
            x: [x0, 0., 0.],
            edges,
        });
    }
    let a10 = mat[1][0];
    let a11 = mat[1][1];
    let a20 = mat[2][0];
    let a21 = mat[2][1];
    let a22 = mat[2][2];
    let (l, inv1) = extend_factor(a10, inv, a11);
    let w1 = a10 * x0 - rhs[1];
    let mut x1 = 0.;
    let mut bound = false;
    let mut remaining = 0.;
    if w1 == 0. {
        edges += 1; // 00573F50 copies the single free coefficient.
    } else {
        let dir = if w1 < 0. { 1. } else { -1. };
        let dx = -dir * l;
        let dw = dx * a10 + dir * a11;
        let mut step = (-1. / dw) * w1;
        if limit < step {
            step = limit;
            bound = true;
        }
        if !(step > 0.) || dx * step < -x0 {
            return None;
        }
        edges += 3;
        x0 += step * dx;
        x1 = dir * step;
        remaining = w1 + step * dw;
    }
    let mut w2 = (a20 * x0 + a21 * x1) - rhs[2];
    if w2 == 0. {
        edges += if bound { 1 } else { 5 };
        return Some(Solution {
            x: [x0, x1, 0.],
            edges,
        });
    }
    let mut x2 = 0.;
    let mut upper = x1 > 0.;
    // 00574EC1. Drive the second tangent until its residual vanishes or
    // a bound is reached. A change to the first tangent restarts the search.
    for _ in 0..6 {
        let positive = w2 <= 0.;
        let dir = if positive { 1. } else { -1. };
        let [dx0, dx1, dw] = if bound {
            let dx = -dir * (a20 * inv);
            [dx, 0., dx * a20 + dir * a22]
        } else {
            contact_direction(inv, l, inv1, a20, a21, a22, positive)
        };
        let mut step = (-1. / dw) * w2;
        let distance = if positive { limit - x2 } else { x2 + limit };
        let hit = distance < step;
        if hit {
            step = distance
        }
        let mut pivot = false;
        if bound {
            let delta = dx0 * a10 + dir * a21;
            // 00573C90. Returning the first tangent to the free set restores
            // the same two-row factor computed by extend_factor.
            if (upper && delta > 0. && step * delta > -remaining)
                || (!upper && delta < 0. && step * delta < -remaining)
            {
                step = (-1. / delta) * remaining;
                pivot = true;
            }
        }
        // Removing the normal requires a different factorization.
        if dx0 * step < -x0 {
            return None;
        }
        if !bound && (dx1 * step < -limit - x1 || dx1 * step > limit - x1) {
            // 00573EB0 / 00575420. Dropping the trailing row leaves the
            // normal's diagonal intact, without a rank update.
            upper = dx1 > 0.;
            step = (if upper { limit - x1 } else { -limit - x1 }) / dx1;
            pivot = true;
        }
        if !(step > 0.) {
            return None;
        }
        edges += 5 + bound as u32;
        x0 += step * dx0;
        x2 += step * dir;
        if !pivot {
            if !bound {
                x1 += step * dx1;
            }
            if hit {
                x2 = dir * limit
            }
            return Some(Solution {
                x: [x0, x1, x2],
                edges,
            });
        }
        // A pivot replaces the first tangent state and reuses the second residual.
        if bound {
            remaining = 0.;
        } else {
            x1 = if upper { limit } else { -limit };
        }
        w2 += step * dw;
        bound = !bound;
        edges += 2;
    }
    None
}
