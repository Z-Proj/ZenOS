#[link(name = "m")]
extern "C" {
    fn expf(x: f32) -> f32;
    #[cfg(not(nqm_x86))]
    fn sqrtf(x: f32) -> f32;
    fn sinf(x: f32) -> f32;
    fn cosf(x: f32) -> f32;
    fn powf(x: f32, y: f32) -> f32;
}

use crate::cpu;

/// libm `expf` (reference). The hot paths use [`fast_exp`].
#[inline]
pub fn exp(x: f32) -> f32 {
    unsafe { expf(x) }
}
#[inline]
pub fn sqrt(x: f32) -> f32 {
    #[cfg(nqm_x86)]
    unsafe {
        use core::arch::x86_64::{_mm_cvtss_f32, _mm_set_ss, _mm_sqrt_ss};
        _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)))
    }
    #[cfg(not(nqm_x86))]
    unsafe {
        sqrtf(x)
    }
}
#[inline]
pub fn sin(x: f32) -> f32 {
    unsafe { sinf(x) }
}
#[inline]
pub fn cos(x: f32) -> f32 {
    unsafe { cosf(x) }
}
#[inline]
pub fn pow(x: f32, y: f32) -> f32 {
    unsafe { powf(x, y) }
}

pub(crate) const EXP_C1: f32 = 0.693_359_375;
pub(crate) const EXP_C2: f32 = -2.121_944_4e-4;

/// exp(x) without libm: Cody-Waite range reduction + degree-6 polynomial, relative error ~1e-7.
/// The AVX2 kernels use exactly the same constants.
#[inline]
pub fn fast_exp(x: f32) -> f32 {
    let x = if x > 88.0 {
        88.0
    } else if x < -87.0 {
        -87.0
    } else {
        x
    };
    let t = x * 1.442_695_04;
    let n = (t + if t >= 0.0 { 0.5 } else { -0.5 }) as i32;
    let nf = n as f32;
    let r = x - nf * EXP_C1 - nf * EXP_C2;
    let mut p = 1.0 / 720.0;
    p = p * r + 1.0 / 120.0;
    p = p * r + 1.0 / 24.0;
    p = p * r + 1.0 / 6.0;
    p = p * r + 0.5;
    p = p * r + 1.0;
    p = p * r + 1.0;
    p * f32::from_bits(((n + 127) as u32) << 23)
}

#[inline]
pub fn silu(x: f32) -> f32 {
    x / (1.0 + fast_exp(-x))
}

/// dst[i] = silu(dst[i]) * up[i]
pub fn silu_mul(dst: &mut [f32], up: &[f32]) {
    #[cfg(nqm_x86)]
    if cpu::avx2() {
        return unsafe { crate::x86::silu_mul(dst, up) };
    }
    for i in 0..dst.len() {
        dst[i] = silu(dst[i]) * up[i];
    }
}

pub fn rmsnorm(out: &mut [f32], x: &[f32], w: &[f32], eps: f32) {
    let n = x.len();
    let inv = 1.0 / sqrt(dot(x, x) / n as f32 + eps);
    for i in 0..n {
        out[i] = w[i] * (inv * x[i]);
    }
}

pub fn rmsnorm_inplace(x: &mut [f32], w: &[f32], eps: f32) {
    let n = x.len();
    let inv = 1.0 / sqrt(dot(x, x) / n as f32 + eps);
    for i in 0..n {
        x[i] = w[i] * (inv * x[i]);
    }
}

pub fn softmax(x: &mut [f32]) {
    #[cfg(nqm_x86)]
    if cpu::avx2() {
        return unsafe { crate::x86::softmax(x) };
    }
    let mut max = x[0];
    for &v in x.iter() {
        if v > max {
            max = v;
        }
    }
    let mut sum = 0.0f32;
    for v in x.iter_mut() {
        *v = fast_exp(*v - max);
        sum += *v;
    }
    let inv = 1.0 / sum;
    for v in x.iter_mut() {
        *v *= inv;
    }
}

#[inline]
pub fn dot(a: &[f32], b: &[f32]) -> f32 {
    #[cfg(nqm_x86)]
    if cpu::avx2() {
        return unsafe { crate::x86::dot(a, b) };
    }
    dot_scalar(a, b)
}

pub fn dot_scalar(a: &[f32], b: &[f32]) -> f32 {
    let n = a.len();
    let mut acc = [0.0f32; 8];
    let chunks = n / 8;
    for c in 0..chunks {
        let i = c * 8;
        for j in 0..8 {
            acc[j] += a[i + j] * b[i + j];
        }
    }
    let mut s = ((acc[0] + acc[1]) + (acc[2] + acc[3])) + ((acc[4] + acc[5]) + (acc[6] + acc[7]));
    for i in chunks * 8..n {
        s += a[i] * b[i];
    }
    s
}

pub fn f16_to_f32(h: u16) -> f32 {
    let s = ((h as u32) & 0x8000) << 16;
    let e = ((h >> 10) & 0x1F) as u32;
    let m = (h & 0x3FF) as u32;
    let bits = if e == 0 {
        if m == 0 {
            s
        } else {
            let mut e2 = 113u32;
            let mut m2 = m;
            while m2 & 0x400 == 0 {
                m2 <<= 1;
                e2 -= 1;
            }
            s | (e2 << 23) | ((m2 & 0x3FF) << 13)
        }
    } else if e == 31 {
        s | 0x7F80_0000 | (m << 13)
    } else {
        s | ((e + 112) << 23) | (m << 13)
    };
    f32::from_bits(bits)
}

pub fn f32_to_f16(x: f32) -> u16 {
    let b = x.to_bits();
    let s = ((b >> 16) & 0x8000) as u16;
    let e = ((b >> 23) & 0xFF) as i32;
    let m = b & 0x7F_FFFF;
    if e == 255 {
        return s | 0x7C00 | if m != 0 { 0x200 } else { 0 };
    }
    let e16 = e - 112;
    if e16 >= 31 {
        return s | 0x7C00;
    }
    if e16 <= 0 {
        if e16 < -10 {
            return s;
        }
        let m2 = m | 0x80_0000;
        let shift = (14 - e16) as u32;
        let mut h = (m2 >> shift) as u16;
        let rem = m2 & ((1 << shift) - 1);
        let half = 1u32 << (shift - 1);
        if rem > half || (rem == half && h & 1 == 1) {
            h += 1;
        }
        return s | h;
    }
    let mut h = ((e16 as u32) << 10) | (m >> 13);
    let rem = m & 0x1FFF;
    if rem > 0x1000 || (rem == 0x1000 && h & 1 == 1) {
        h += 1;
    }
    s | h as u16
}

#[inline]
pub fn dot_f16(a: &[f32], b: &[u16]) -> f32 {
    #[cfg(nqm_x86)]
    if cpu::f16c() {
        return unsafe { crate::x86::dot_f16(a, b) };
    }
    dot_f16_scalar(a, b)
}

pub fn dot_f16_scalar(a: &[f32], b: &[u16]) -> f32 {
    let n = a.len();
    let mut acc = [0.0f32; 8];
    let chunks = n / 8;
    for c in 0..chunks {
        let i = c * 8;
        for j in 0..8 {
            acc[j] += a[i + j] * f16_to_f32(b[i + j]);
        }
    }
    let mut s = ((acc[0] + acc[1]) + (acc[2] + acc[3])) + ((acc[4] + acc[5]) + (acc[6] + acc[7]));
    for i in chunks * 8..n {
        s += a[i] * f16_to_f32(b[i]);
    }
    s
}

#[inline]
pub fn axpy_f16(out: &mut [f32], a: f32, v: &[u16]) {
    #[cfg(nqm_x86)]
    if cpu::f16c() {
        return unsafe { crate::x86::axpy_f16(out, a, v) };
    }
    for i in 0..out.len() {
        out[i] += a * f16_to_f32(v[i]);
    }
}

/// dst[i] = f16(src[i])
#[inline]
pub fn store_f16(dst: &mut [u16], src: &[f32]) {
    #[cfg(nqm_x86)]
    if cpu::f16c() {
        return unsafe { crate::x86::store_f16(dst, src) };
    }
    for i in 0..src.len() {
        dst[i] = f32_to_f16(src[i]);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn f16_roundtrip_all() {
        for h in 0..=u16::MAX {
            if (h >> 10) & 0x1F == 31 && h & 0x3FF != 0 {
                continue;
            }
            assert_eq!(f32_to_f16(f16_to_f32(h)), h, "{h:#06x}");
        }
    }

    #[test]
    fn f16_rounding() {
        assert_eq!(f32_to_f16(1.0), 0x3C00);
        assert_eq!(f32_to_f16(-2.0), 0xC000);
        assert_eq!(f32_to_f16(65504.0), 0x7BFF);
        assert_eq!(f32_to_f16(65520.0), 0x7C00);
        assert_eq!(f32_to_f16(1e-9), 0);
        assert_eq!(f32_to_f16(f32::INFINITY), 0x7C00);
        assert!(f16_to_f32(f32_to_f16(f32::NAN)).is_nan());
        assert_eq!(f32_to_f16(1.0 + 1.0 / 2048.0), 0x3C00);
        assert_eq!(f32_to_f16(1.0 + 3.0 / 2048.0), 0x3C02);
    }

    #[test]
    fn f16_error_bound() {
        let mut x = 1e-4f32;
        while x < 6e4 {
            let y = f16_to_f32(f32_to_f16(x));
            assert!(((y - x) / x).abs() < 1.0 / 1024.0, "{x}");
            x *= 1.37;
        }
    }

    #[test]
    fn fast_exp_accuracy() {
        let mut x = -86.0f32;
        while x < 87.0 {
            let (a, b) = (fast_exp(x), exp(x));
            assert!(((a - b) / b).abs() < 4e-7, "x={x} fast={a} libm={b}");
            x += 0.0731;
        }
        assert_eq!(fast_exp(0.0), 1.0);
        assert!(fast_exp(-200.0) >= 0.0 && fast_exp(-200.0) < 1e-37);
        assert!(fast_exp(200.0).is_finite());
    }

    #[test]
    fn simd_helpers_match_scalar() {
        let n = 203;
        let a: Vec<f32> = (0..n).map(|i| ((i * 37 % 101) as f32 - 50.0) * 0.07).collect();
        let b: Vec<f32> = (0..n).map(|i| ((i * 53 % 97) as f32 - 48.0) * 0.05).collect();
        let (d1, d2) = (dot(&a, &b), dot_scalar(&a, &b));
        assert!((d1 - d2).abs() < 1e-3 * d2.abs().max(1.0), "{d1} {d2}");

        let h: Vec<u16> = b.iter().map(|&v| f32_to_f16(v)).collect();
        let (d1, d2) = (dot_f16(&a, &h), dot_f16_scalar(&a, &h));
        assert!((d1 - d2).abs() < 1e-3 * d2.abs().max(1.0), "{d1} {d2}");

        let mut o1 = a.clone();
        let mut o2 = a.clone();
        axpy_f16(&mut o1, 0.37, &h);
        for i in 0..n {
            o2[i] += 0.37 * f16_to_f32(h[i]);
        }
        for i in 0..n {
            assert!((o1[i] - o2[i]).abs() < 1e-5);
        }

        let mut h1 = vec![0u16; n];
        store_f16(&mut h1, &a);
        for i in 0..n {
            assert_eq!(h1[i], f32_to_f16(a[i]), "i={i}");
        }

        let mut s1 = a.clone();
        softmax(&mut s1);
        let mx = a.iter().cloned().fold(f32::MIN, f32::max);
        let z: f32 = a.iter().map(|&v| exp(v - mx)).sum();
        for i in 0..n {
            assert!((s1[i] - exp(a[i] - mx) / z).abs() < 1e-6);
        }

        let mut g = a.clone();
        silu_mul(&mut g, &b);
        for i in 0..n {
            let r = a[i] / (1.0 + exp(-a[i])) * b[i];
            assert!((g[i] - r).abs() < 1e-5 * r.abs().max(1.0), "i={i} {} {}", g[i], r);
        }
    }
}
