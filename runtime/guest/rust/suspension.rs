//! FlatOut2.exe 0042BCC0. One terrain query and four suspension updates.
#![no_std]

type Point = [f32; 3];
const RADIUS: f32 = 0.05;

#[repr(C)]
struct Contact {
    point: Point,
    normal: Point,
    face: Point,
    surface: u8,
}

extern "C" {
    fn query_wheel_triangles(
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
        scratch: *mut u32,
        edges: &mut u32,
    ) -> i32;
    fn sweep_wheel_sphere(
        triangles: *const u8,
        count: usize,
        motion: &[Point; 2],
        radius: f32,
        best: &mut f32,
        contact: &mut Contact,
        normal: u32,
        cache: *mut u64,
        edges: &mut u32,
    ) -> i32;
}

// Byte offsets into the original vehicle. The three arrays have different strides.
#[derive(Clone, Copy)]
struct Block(*mut u8);

impl Block {
    #[inline(always)]
    unsafe fn at(self, offset: usize) -> Self {
        Self(self.0.add(offset))
    }
    #[inline(always)]
    unsafe fn word(self, offset: usize) -> u32 {
        self.0.add(offset).cast::<u32>().read()
    }
    #[inline(always)]
    unsafe fn scalar(self, offset: usize) -> f32 {
        f32::from_bits(self.word(offset))
    }
    #[inline(always)]
    unsafe fn put<T>(self, offset: usize, value: T) {
        self.0.add(offset).cast::<T>().write(value)
    }
}

// 0042BD50..0042BE8B. Include the local origin. Only the upper Z bound
// stays in the x87 window across iterations, reloaded from a float spill.
unsafe fn wheel_bounds(car: Block, previous: &mut [f32; 4]) -> [Point; 2] {
    let mut lo = [0f32; 3];
    let mut hi = [0f32; 3];
    for (i, saved) in previous.iter_mut().enumerate() {
        let q = car.at(0xcf4 + i * 0x3a0);
        let s = car.at(0x18a0 + i * 64);
        *saved = s.scalar(4);
        let x = q.scalar(0) as f64;
        let y = q.scalar(4) as f64;
        let z = q.scalar(8) as f64;
        let r = RADIUS as f64;
        let bottom = (y - s.scalar(0) as f64) - q.scalar(24) as f64;
        if x - r < lo[0] as f64 {
            lo[0] = (x - r) as f32
        }
        if bottom <= lo[1] as f64 {
            lo[1] = bottom as f32
        }
        if z - r < lo[2] as f64 {
            lo[2] = (z - r) as f32
        }
        if x + r > hi[0] as f64 {
            hi[0] = (x + r) as f32
        }
        if (y + r) as f32 >= hi[1] {
            hi[1] = (y + r) as f32
        }
        if z + r > hi[2] as f64 {
            hi[2] = (z + r) as f32
        }
    }
    let mut shape = [[0.; 3]; 2];
    for j in 0..3 {
        let sum = hi[j] as f64 + lo[j] as f64;
        shape[0][j] = if j == 2 {
            (sum * 0.5) as f32
        } else {
            (sum as f32) * 0.5
        };
        shape[1][j] = (hi[j] - lo[j]) * 0.5;
    }
    shape
}

// 0042BED0..0042C003. The matrix is column-major. Keep double intermediates
// through the translation; motion is stored as six floats before the sweep.
unsafe fn wheel_motion(
    q: Block,
    width: f32,
    rest: f32,
    m: &[f32; 16],
) -> ([[f32; 3]; 2], f32, f32) {
    let mut reach = rest as f64;
    let mut travel = q.scalar(0x1c);
    if q.word(0) != 0 {
        travel *= 0.5;
        reach += travel as f64;
    }
    let length = (travel as f64 + reach) as f32;
    let x = q.scalar(4) as f64;
    let shift = width as f64 * 0.75 - RADIUS as f64;
    let x = if x < 0. { x + shift } else { x - shift } as f32;
    let y = q.scalar(8) + RADIUS;
    let z = q.scalar(12);
    let mut path = [[0.; 3]; 2];
    for j in 0..3 {
        let xy = x as f64 * m[j] as f64 + y as f64 * m[4 + j] as f64;
        path[0][j] = ((xy + z as f64 * m[8 + j] as f64) + m[12 + j] as f64) as f32;
        path[1][j] = -length * m[4 + j];
    }
    (path, length, travel)
}

// 0042C047..0042C1D7. Integrate spring, damper and anti-roll force.
// q starts at the wheel flag, eight bytes before the local Y coordinate.
// s starts at the spring constant, 32 bytes before the bump stop.
unsafe fn integrate(
    car: Block,
    q: Block,
    s: Block,
    gravity: f32,
    roll: f64,
    length: f32,
    travel: f32,
    fraction: f32,
    hit: bool,
) -> bool {
    let y = q.scalar(8) as f64;
    let gap = (fraction as f64 * length as f64 - travel as f64) as f32;
    let gap = if gap < 0. { 0. } else { gap };
    let old = q.0.sub(0x27c).cast::<f32>().read() as f64;
    let velocity = s.scalar(28) as f64;
    let damping = s.scalar(if velocity < 0. { 8 } else { 4 }) as f64;
    let extension = s.scalar(24) as f64;
    let mut force = (s.scalar(12) as f64 - extension) * s.scalar(0) as f64;
    if extension < s.scalar(32) as f64 {
        force += (s.scalar(32) as f64 - extension) * s.scalar(36) as f64;
    }
    let dt = car.scalar(0x1e08) as f64;
    let inv_mass = 1. / q.scalar(40) as f64;
    let impulse = ((roll + (gravity as f64 - force)) * inv_mass) * dt;
    let denom = inv_mass * dt * damping + 1.;
    let v = if denom == 0. {
        impulse + velocity
    } else {
        (impulse + velocity) / denom
    } as f32;
    let predicted = (impulse as f32 as f64 * 0.5 + velocity) * dt + old;
    let terrain = y - gap as f64;
    let target = terrain as f32;
    let rate = car.scalar(0x1e0c) as f64;
    let stop = s.scalar(16) as f64;
    let mut compression = 0f32;
    let position;
    let speed;
    let grounded = hit && target as f64 >= predicted;
    if grounded {
        if target as f64 > y - stop {
            compression = (target as f64 - (y - stop)) as f32;
            position = y - stop;
            speed = ((extension - stop) * rate) as f32;
        } else {
            position = target as f64;
            speed = ((terrain - old) * rate) as f32;
        }
    } else {
        let ceiling = (y - stop) as f32;
        if predicted > ceiling as f64 {
            position = ceiling as f64;
            speed = v * 0.7;
        } else {
            position = if predicted < target as f64 {
                target as f64
            } else {
                predicted
            };
            speed = v;
        }
    }
    s.put(40, compression);
    s.put(28, speed);
    s.put(24, (y - position) as f32);
    q.0.sub(0x27c).cast::<f32>().write(position as f32);
    grounded && fraction < 1.
}

/// # Safety
/// Caller provides a contiguous, initialized 4-byte aligned guest arena,
/// disjoint vehicle, environment, terrain and private stack frame below esp.
/// Scratch is 18,432 bytes, cache is 2,056 bytes aligned to 8. Both and
/// the counter are separate from the arena. No yield hooks. Valid finite
/// vehicle inputs only. A negative result leaves the car untouched.
/// edge_limit is exclusive, including the initial value of *edges.
#[no_mangle]
pub unsafe extern "C" fn update_wheel_suspension(
    arena: *mut u8,
    bytes: usize,
    vehicle: u32,
    environment: u32,
    esp: u32,
    control: u32,
    scratch: *mut u32,
    cache: *mut u64,
    edges: &mut u32,
    edge_limit: u32,
) -> i32 {
    if bytes > isize::MAX as usize
        || (vehicle | environment | esp) & 3 != 0
        || (vehicle as usize).saturating_add(0x291c) > bytes
        || (environment as usize).saturating_add(0x1774) > bytes
        || esp < 0x1128
        || esp as usize > bytes
    {
        return -1;
    }
    let car = Block(arena.add(vehicle as usize));
    let env = Block(arena.add(environment as usize));
    let m = &*car.0.add(0x1b0).cast::<[f32; 16]>();
    let gravity = -((car.scalar(0x1db4) as f64 * m[5] as f64 * 9.81f32 as f64) as f32);
    let mut previous = [0.; 4];
    // Match the guest's 64-byte alignment and reuse the original temporary slots.
    let shape = esp - 0x74;
    let triangles = (esp - 0x1128 + 63) & !63;
    arena
        .add(shape as usize)
        .cast::<[Point; 2]>()
        .write(wheel_bounds(car, &mut previous));
    let mut ticks = edges.wrapping_add(5); // one page probe plus four bounds iterations
    let count = query_wheel_triangles(
        arena,
        bytes,
        env.word(0x24),
        shape,
        vehicle + 0x1b0,
        environment + 0x1b4,
        triangles,
        64,
        1,
        control,
        scratch,
        &mut ticks,
    );
    // No writes to the car before this point. Each wheel charges one loop
    // edge plus at most two per triangle in sweep.rs (iteration and either
    // inside_face or closest_point). Reserve the whole loop before committing.
    if !(0..=64).contains(&count)
        || ticks < *edges
        || ticks.saturating_add(4 + 8 * count as u32) >= edge_limit
    {
        return -1;
    }
    cache.write(0);
    for i in 0..4 {
        let q = car.at(0xcf0 + 0x3a0 * i);
        let s = car.at(0x188c + 64 * i);
        let axle = i / 2;
        let (motion, length, travel) =
            wheel_motion(q, car.scalar(0x1db0 + 20 * axle), s.scalar(20), m);
        let mut fraction = 1.;
        let mut contact = Contact {
            point: [0.; 3],
            normal: [0.; 3],
            face: [0.; 3],
            surface: 0,
        };
        let hit = count != 0
            && sweep_wheel_sphere(
                arena.add(triangles as usize),
                count as usize,
                &motion,
                RADIUS,
                &mut fraction,
                &mut contact,
                1,
                cache,
                &mut ticks,
            ) > 0;
        let roll =
            (previous[i] as f64 - previous[i ^ 1] as f64) * car.scalar(0x1d4c + axle * 68) as f64;
        let grounded = integrate(car, q, s, gravity, roll, length, travel, fraction, hit);
        q.put(0x44, grounded as u32);
        if grounded {
            let surface = contact.surface as usize;
            car.put(0x28bc + 12 * i, contact.face);
            car.put(0x28ec + 12 * i, contact.point);
            car.put(0x28ac + 4 * i, surface as u32);
            q.put(0x5c, contact.normal);
            let material = env.word(0x6b4 + 68 * surface);
            q.put(
                0x58,
                (vehicle + 0x1e5c).wrapping_add(material.wrapping_mul(88)),
            );
        }
        ticks = ticks.wrapping_add(1);
    }
    *edges = ticks;
    0
}
