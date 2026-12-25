//! FlatOut2.exe 0044E0F0. Per-wheel slip, tire force and chassis torque.
//! x87 locals use double precision. Stored intermediates round to f32.
#![no_std]
#![feature(core_intrinsics)]
#![allow(internal_features)]

type V = [f32; 3];
type D = [f64; 3];
const HALF_PI: f64 = core::f32::consts::FRAC_PI_2 as f64;
const EPS: f64 = 0.0001f32 as f64;
extern "C" {
    fn atan2(y: f64, x: f64) -> f64;
    fn cos(x: f64) -> f64;
}
#[inline(always)]
fn atan(x: f64) -> f64 {
    unsafe { atan2(x, 1.) }
}
#[inline(always)]
fn sqrt(x: f64) -> f64 {
    core::intrinsics::sqrtf64(x)
}
#[inline(always)]
fn spill(x: f64) -> f64 {
    x as f32 as f64
}
#[inline(always)]
fn divide(n: f64, d: f64) -> f64 {
    if d == 0. {
        n
    } else {
        n / d
    }
}

// Offsets below are relative to ECX (wheel), chassis + 0x1b0, or tire parameters.
#[derive(Clone, Copy)]
struct Block(*mut u8);
impl Block {
    unsafe fn word(self, k: usize) -> u32 {
        self.0.add(k).cast::<u32>().read()
    }
    unsafe fn f(self, k: usize) -> f64 {
        f32::from_bits(self.word(k)) as f64
    }
    unsafe fn set(self, k: usize, x: f64) {
        self.0.add(k).cast::<f32>().write(x as f32)
    }
    unsafe fn vec(self, k: isize) -> V {
        self.0.offset(k).cast::<V>().read()
    }
    unsafe fn store(self, k: usize, v: V) {
        self.0.add(k).cast::<V>().write(v)
    }
}
fn dot(a: V, b: V) -> f64 {
    let [x, y, z] = a.map(f64::from);
    (z * b[2] as f64 + y * b[1] as f64) + x * b[0] as f64
}
fn cross(a: V, b: V) -> D {
    let [x, y, z] = a.map(f64::from);
    let [u, v, w] = b.map(f64::from);
    [y * w - z * v, z * u - x * w, x * v - y * u]
}
fn unit_or(v: V, other: V) -> V {
    let [x, y, z] = v.map(f64::from);
    let n = (x * x + z * z) + y * y;
    if n < EPS {
        return other;
    }
    let k = 1. / sqrt(n);
    v.map(|c| (c as f64 * k) as f32)
}
unsafe fn world(m: Block, v: V, position: bool) -> V {
    let [x, y, z] = v.map(f64::from);
    core::array::from_fn(|i| {
        let k = 4 * i;
        let r = (x * m.f(k) + y * m.f(k + 16)) + z * m.f(k + 32);
        if position {
            (r + m.f(k + 48)) as f32
        } else {
            r as f32
        }
    })
}
unsafe fn arm(m: Block, p: V) -> V {
    let point = world(m, p, true);
    core::array::from_fn(|i| point[i] - m.f(48 + 4 * i) as f32)
}
unsafe fn apply(m: Block, r: V, side: V, forward: V, lateral: f64, longitudinal: f64) {
    let force = core::array::from_fn(|i| {
        (side[i] as f64 * lateral + forward[i] as f64 * longitudinal) as f32
    });
    let moment = cross(r, force);
    for i in 0..3 {
        m.set(0xf0 + 4 * i, m.f(0xf0 + 4 * i) + force[i] as f64);
        m.set(0x100 + 4 * i, m.f(0x100 + 4 * i) + moment[i]);
    }
}

// 0044E715..0044E854. Below the relaxation threshold integrate the old
// slip. Crossing zero changes the attenuation twice in the original.
fn longitudinal_slip(speed: f64, delta: f64, old: f64, rate: f64, dt: f64, blend: f64) -> f64 {
    if blend >= 1. {
        return spill(delta / speed);
    }
    let mut next = spill((spill(delta) - speed * old) * rate * dt + old);
    if (delta < 0.) != (next < 0.) {
        next = spill(next * (-0.3f32 as f64))
    }
    if old * next < 0. {
        next = spill(next * 0.3f32 as f64)
    }
    next.clamp(-20., 50.)
}

unsafe fn contact(
    w: Block,
    m: Block,
    b: Block,
    dt: f64,
    inv_dt: f64,
    load: f64,
    radius: f64,
) -> f64 {
    let [x, y, z] = w.vec(-0x80);
    let lever = arm(m, [x, y - radius as f32, z]);
    let spin = cross(m.vec(0xe0), lever);
    let velocity = core::array::from_fn(|i| spin[i] as f32 + m.f(0xd0 + 4 * i) as f32);
    let axis = world(m, w.vec(-0xb0), false);
    let rolling = world(m, w.vec(-0x90), false);
    let normal = w.vec(0x25c);
    let forward = unit_or(cross(axis, normal).map(|v| v as f32), rolling);
    let side = unit_or(
        cross(normal, rolling).map(|v| v as f32),
        world(m, w.vec(-0xa0), false),
    );
    let c = dot(axis, side).abs().min(1.);
    let mut tilt = sqrt(1. - c * c);
    if dot(axis, normal) > 0. {
        tilt = -tilt
    }

    // Load-dependent coefficients for the combined slip curve.
    let f = load * 0.001f32 as f64;
    let stiffness = spill(f * f * b.f(0x10) + f * b.f(0x14));
    let corner = spill(cos(2. * atan(f / b.f(0x20)) - HALF_PI) * b.f(0x1c));
    let bias = spill(f * f * b.f(0x28) + f * b.f(0x2c));
    let mx = spill(f * b.f(0x34) + b.f(0x30));
    let my = spill(f * b.f(0x3c) + b.f(0x38));
    let ratio = spill(divide(mx * corner, my * stiffness));
    let inv = 1. / (my * load);
    let lateral = spill(dot(velocity, side));
    let longitudinal = spill(dot(velocity, forward));
    if w.word(4) == 0 && w.f(0x230) <= 0.01f32 as f64 {
        w.set(0x2c, longitudinal / radius)
    }
    let omega = w.f(0x2c);
    w.set(0x238, lateral);
    w.set(0x2a4, lateral);
    let delta = radius * omega - longitudinal;
    w.set(0x234, delta);
    let speed = longitudinal.abs();
    let rate = w.f(0x290);
    let blend = speed * rate * dt * 2.;
    let slip = longitudinal_slip(speed, delta, w.f(0x29c), rate, dt, blend);
    w.set(0x29c, slip);
    w.set(0x2a8, blend);
    w.set(0x2a0, delta);
    let sx = spill(divide(stiffness * slip, mx * load));
    let mut side_rate = w.f(0x28c);
    let sy = if spill(blend) < 1. {
        side_rate = spill((40. - spill(blend) * 39.) * side_rate);
        let old = w.f(0x294);
        spill((lateral - speed * old) * side_rate * dt + old)
    } else {
        spill(lateral / speed)
    };
    w.set(0x294, sy);
    let angle = spill(atan(sy));
    w.set(0x298, angle);
    let tangent = spill(sy * inv * corner);
    let adjust = if angle < 0. {
        1. + inv * bias * tilt
    } else {
        1. - inv * bias * tilt
    };
    let adjusted = if adjust < EPS {
        tangent * 10000.
    } else {
        tangent / adjust
    };
    let a = tangent.abs() * b.f(12) * 0.852f32 as f64;
    let curve = cos(atan(3.75 * a - atan(a) * 2.75) * 2.3f32 as f64 - HALF_PI) * 0.51f32 as f64;
    let mut trail = curve.max(0.);
    if tangent < 0. {
        trail = -trail
    }
    if w.word(0x250) as i32 >= 2 {
        trail = -trail
    }
    let correction = spill(b.f(8) * load * trail * my);
    let magnitude = spill(sqrt(adjusted * adjusted + sx * sx));
    w.set(0x240, magnitude);
    let gain = if magnitude > core::f32::consts::TAU as f64 {
        1.
    } else {
        let half = ratio * 0.5;
        (half + 0.5) - cos(magnitude * 0.5) * (0.5 - spill(half))
    };
    let a = magnitude * 0.714f32 as f64;
    let grip = spill(cos(atan(1.2f32 as f64 * a - atan(a) * 0.2f32 as f64)
        * 1.4f32 as f64
        - HALF_PI));
    let len = sqrt((gain * gain * sy) * sy + slip * slip).max(0.001f32 as f64);
    let fx = slip / len * grip;
    let sq = spill(grip * grip - fx * fx);
    let mut fy = if sq.is_sign_negative() { 0. } else { sqrt(sq) };
    if angle >= 0. {
        fy = -fy
    }
    w.set(0x284, fy);
    w.set(0x288, fx);
    let mut push = spill(fx * load * mx);
    let mut slide = fy * load * my + correction * w.f(0x224);
    let loss = (cos(angle - HALF_PI) * slide).abs() * b.f(4);
    let loss = if omega.is_sign_negative() {
        -loss
    } else {
        loss
    };
    w.set(0x274, 0.);
    w.set(0x278, 0.);
    w.set(
        0x27c,
        w.f(0x228) * omega * 0.009810000658035278 + spill(loss),
    );
    if lateral.abs() <= 0.15f32 as f64 {
        slide +=
            sqrt(side_rate * load * corner * (0.10193679481744766)) * lateral * (-0.3f32 as f64);
    }
    if speed <= 0.15f32 as f64 {
        push = spill(
            sqrt(load * rate * stiffness * 0.10193679481744766) * longitudinal * (-0.3f32 as f64)
                + push,
        );
    }
    w.store(0x268, [slide as f32, 0., push as f32]);
    apply(m, lever, side, forward, slide, push);
    let base = load * w.f(0x284);
    let mut extra = base * b.f(0x40);
    let drag = spill(load * w.f(0x288) * b.f(0x40));
    let cap = spill((load * lateral * inv_dt).abs());
    if spill(base) + extra > cap {
        extra = if spill(base) > cap {
            0.
        } else {
            cap - spill(base)
        }
    }
    apply(m, arm(m, [0., 0., z]), side, forward, extra, drag);
    w.set(0x38, (-push - drag) * radius);
    load * b.f(0)
}

/// # Safety
/// Caller provides an initialized, aligned little-endian guest arena with
/// distinct wheel, chassis transform/accumulators and tire parameter spans.
/// Valid finite vehicle inputs. No yield hooks or guest calls.
#[no_mangle]
pub unsafe extern "C" fn update_tire_forces(
    arena: *mut u8,
    bytes: usize,
    wheel: u32,
    dt: f32,
    inv_dt: f32,
) -> i32 {
    if bytes > isize::MAX as usize
        || wheel & 3 != 0
        || wheel < 0xb0
        || (wheel as usize).saturating_add(0x2ac) > bytes
    {
        return -1;
    }
    let w = Block(arena.add(wheel as usize));
    let radius = w.f(0x21c);
    let load = w.f(0x254);
    let active = w.word(0x244) != 0 && load > 0.01f32 as f64;
    let car = w.word(0x210) as usize;
    let params = w.word(0x258) as usize;
    if active
        && ((car | params) & 3 != 0
            || car.saturating_add(0x2bc) > bytes
            || params.saturating_add(0x44) > bytes)
    {
        return -1;
    }
    w.set(0x220, radius);
    w.set(0x298, 0.);
    w.set(0x2a0, 0.);
    w.set(0x2a4, 0.);
    let resistance = if active {
        contact(
            w,
            Block(arena.add(car + 0x1b0)),
            Block(arena.add(params)),
            dt as f64,
            inv_dt as f64,
            load,
            radius,
        )
    } else {
        for k in [
            0x29c, 0x270, 0x26c, 0x268, 0x278, 0x274, 0x294, 0x38, 0x284, 0x288,
        ] {
            w.set(k, 0.)
        }
        w.set(0x2a8, 1.);
        w.set(0x27c, w.f(0x228) * w.f(0x2c) * 0.009810000658035278 + 0.);
        0.
    };
    w.set(0x280, resistance);
    let rolling = if active {
        w.f(0x27c)
    } else {
        w.f(0x228) * w.f(0x2c) * 0.009810000658035278 + 0.
    };
    let torque = -(rolling * radius);
    let brake = resistance * radius + w.f(0x230);
    w.set(
        0x3c,
        if w.f(0x2c) < 0. {
            torque + brake
        } else {
            torque - brake
        },
    );
    active as i32
}
