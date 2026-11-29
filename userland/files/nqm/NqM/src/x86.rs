//! AVX2 / FMA / F16C kernels. Every function here is `unsafe` and must only be called after
//! `cpu::avx2()` (or `cpu::f16c()` for the f16 ones) returned true.
//!
//! Integer matmul notes
//! * Activations are quantized to int8 per group of `gs` elements (symmetric, |q| <= 127).
//! * q8 weights: `maddubs` wants (unsigned, signed). We use |w| as the unsigned operand and `sign(x, w)` as
//!   the signed one, which gives exactly w*x. Pair sums are <= 2*128*127 = 32512 < 32767, so no saturation.
//! * q4 weights: byte b holds elements 2b (low nibble) and 2b+1 (high nibble), values are nibble-8. We compute
//!   sum(nibble * x) with unsigned nibbles and subtract 8*sum(x) using a per-activation correction vector, so the
//!   activations are stored deinterleaved (even elements, then odd elements, per 64-element step) and no shuffles
//!   are needed on the weight side.

use crate::quant::{Act, QMat};
use core::arch::x86_64::*;

#[target_feature(enable = "avx2,fma")]
#[inline]
unsafe fn hsum(v: __m256) -> f32 {
    let s = _mm_add_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps::<1>(v));
    let s = _mm_add_ps(s, _mm_movehl_ps(s, s));
    let s = _mm_add_ss(s, _mm_shuffle_ps::<1>(s, s));
    _mm_cvtss_f32(s)
}

// ----------------------------------------------------------------------------------------------------------
// f32 helpers
// ----------------------------------------------------------------------------------------------------------

#[target_feature(enable = "avx2,fma")]
pub unsafe fn dot(a: &[f32], b: &[f32]) -> f32 {
    let n = a.len().min(b.len());
    let (pa, pb) = (a.as_ptr(), b.as_ptr());
    let mut a0 = _mm256_setzero_ps();
    let mut a1 = _mm256_setzero_ps();
    let mut a2 = _mm256_setzero_ps();
    let mut a3 = _mm256_setzero_ps();
    let mut i = 0;
    while i + 32 <= n {
        a0 = _mm256_fmadd_ps(_mm256_loadu_ps(pa.add(i)), _mm256_loadu_ps(pb.add(i)), a0);
        a1 = _mm256_fmadd_ps(_mm256_loadu_ps(pa.add(i + 8)), _mm256_loadu_ps(pb.add(i + 8)), a1);
        a2 = _mm256_fmadd_ps(_mm256_loadu_ps(pa.add(i + 16)), _mm256_loadu_ps(pb.add(i + 16)), a2);
        a3 = _mm256_fmadd_ps(_mm256_loadu_ps(pa.add(i + 24)), _mm256_loadu_ps(pb.add(i + 24)), a3);
        i += 32;
    }
    while i + 8 <= n {
        a0 = _mm256_fmadd_ps(_mm256_loadu_ps(pa.add(i)), _mm256_loadu_ps(pb.add(i)), a0);
        i += 8;
    }
    let mut s = hsum(_mm256_add_ps(_mm256_add_ps(a0, a1), _mm256_add_ps(a2, a3)));
    while i < n {
        s += *pa.add(i) * *pb.add(i);
        i += 1;
    }
    s
}

#[target_feature(enable = "avx2,fma,f16c")]
pub unsafe fn dot_f16(a: &[f32], b: &[u16]) -> f32 {
    let n = a.len().min(b.len());
    let (pa, pb) = (a.as_ptr(), b.as_ptr());
    let mut a0 = _mm256_setzero_ps();
    let mut a1 = _mm256_setzero_ps();
    let mut i = 0;
    while i + 16 <= n {
        let k0 = _mm256_cvtph_ps(_mm_loadu_si128(pb.add(i) as *const __m128i));
        let k1 = _mm256_cvtph_ps(_mm_loadu_si128(pb.add(i + 8) as *const __m128i));
        a0 = _mm256_fmadd_ps(_mm256_loadu_ps(pa.add(i)), k0, a0);
        a1 = _mm256_fmadd_ps(_mm256_loadu_ps(pa.add(i + 8)), k1, a1);
        i += 16;
    }
    while i + 8 <= n {
        let k0 = _mm256_cvtph_ps(_mm_loadu_si128(pb.add(i) as *const __m128i));
        a0 = _mm256_fmadd_ps(_mm256_loadu_ps(pa.add(i)), k0, a0);
        i += 8;
    }
    let mut s = hsum(_mm256_add_ps(a0, a1));
    while i < n {
        s += *pa.add(i) * crate::math::f16_to_f32(*pb.add(i));
        i += 1;
    }
    s
}

#[target_feature(enable = "avx2,fma,f16c")]
pub unsafe fn axpy_f16(out: &mut [f32], a: f32, v: &[u16]) {
    let n = out.len().min(v.len());
    let (po, pv) = (out.as_mut_ptr(), v.as_ptr());
    let av = _mm256_set1_ps(a);
    let mut i = 0;
    while i + 8 <= n {
        let k = _mm256_cvtph_ps(_mm_loadu_si128(pv.add(i) as *const __m128i));
        _mm256_storeu_ps(po.add(i), _mm256_fmadd_ps(av, k, _mm256_loadu_ps(po.add(i))));
        i += 8;
    }
    while i < n {
        *po.add(i) += a * crate::math::f16_to_f32(*pv.add(i));
        i += 1;
    }
}

#[target_feature(enable = "avx2,fma,f16c")]
pub unsafe fn store_f16(dst: &mut [u16], src: &[f32]) {
    let n = src.len().min(dst.len());
    let (pd, ps) = (dst.as_mut_ptr(), src.as_ptr());
    let mut i = 0;
    while i + 8 <= n {
        let h = _mm256_cvtps_ph::<0>(_mm256_loadu_ps(ps.add(i)));
        _mm_storeu_si128(pd.add(i) as *mut __m128i, h);
        i += 8;
    }
    while i < n {
        *pd.add(i) = crate::math::f32_to_f16(*ps.add(i));
        i += 1;
    }
}

#[target_feature(enable = "avx2,fma")]
#[inline]
unsafe fn exp256(x: __m256) -> __m256 {
    let x = _mm256_min_ps(_mm256_max_ps(x, _mm256_set1_ps(-87.0)), _mm256_set1_ps(88.0));
    let n = _mm256_round_ps::<{ _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC }>(_mm256_mul_ps(
        x,
        _mm256_set1_ps(1.442_695_04),
    ));
    let r = _mm256_fnmadd_ps(n, _mm256_set1_ps(crate::math::EXP_C1), x);
    let r = _mm256_fnmadd_ps(n, _mm256_set1_ps(crate::math::EXP_C2), r);
    let mut p = _mm256_set1_ps(1.0 / 720.0);
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(1.0 / 120.0));
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(1.0 / 24.0));
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(1.0 / 6.0));
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(0.5));
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(1.0));
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(1.0));
    let pw = _mm256_castsi256_ps(_mm256_slli_epi32::<23>(_mm256_add_epi32(
        _mm256_cvtps_epi32(n),
        _mm256_set1_epi32(127),
    )));
    _mm256_mul_ps(p, pw)
}

#[target_feature(enable = "avx2,fma")]
pub unsafe fn softmax(x: &mut [f32]) {
    let n = x.len();
    let p = x.as_mut_ptr();
    let mut mv = _mm256_set1_ps(f32::NEG_INFINITY);
    let mut i = 0;
    while i + 8 <= n {
        mv = _mm256_max_ps(mv, _mm256_loadu_ps(p.add(i)));
        i += 8;
    }
    let mut m = {
        let s = _mm_max_ps(_mm256_castps256_ps128(mv), _mm256_extractf128_ps::<1>(mv));
        let s = _mm_max_ps(s, _mm_movehl_ps(s, s));
        let s = _mm_max_ss(s, _mm_shuffle_ps::<1>(s, s));
        _mm_cvtss_f32(s)
    };
    while i < n {
        if *p.add(i) > m {
            m = *p.add(i);
        }
        i += 1;
    }
    let mb = _mm256_set1_ps(m);
    let mut sv = _mm256_setzero_ps();
    i = 0;
    while i + 8 <= n {
        let e = exp256(_mm256_sub_ps(_mm256_loadu_ps(p.add(i)), mb));
        _mm256_storeu_ps(p.add(i), e);
        sv = _mm256_add_ps(sv, e);
        i += 8;
    }
    let mut sum = hsum(sv);
    while i < n {
        let e = crate::math::fast_exp(*p.add(i) - m);
        *p.add(i) = e;
        sum += e;
        i += 1;
    }
    let inv = _mm256_set1_ps(1.0 / sum);
    i = 0;
    while i + 8 <= n {
        _mm256_storeu_ps(p.add(i), _mm256_mul_ps(_mm256_loadu_ps(p.add(i)), inv));
        i += 8;
    }
    let invs = 1.0 / sum;
    while i < n {
        *p.add(i) *= invs;
        i += 1;
    }
}

/// dst[i] = silu(dst[i]) * up[i]
#[target_feature(enable = "avx2,fma")]
pub unsafe fn silu_mul(dst: &mut [f32], up: &[f32]) {
    let n = dst.len().min(up.len());
    let (pd, pu) = (dst.as_mut_ptr(), up.as_ptr());
    let one = _mm256_set1_ps(1.0);
    let zero = _mm256_setzero_ps();
    let mut i = 0;
    while i + 8 <= n {
        let x = _mm256_loadu_ps(pd.add(i));
        let e = exp256(_mm256_sub_ps(zero, x));
        let s = _mm256_div_ps(x, _mm256_add_ps(one, e));
        _mm256_storeu_ps(pd.add(i), _mm256_mul_ps(s, _mm256_loadu_ps(pu.add(i))));
        i += 8;
    }
    while i < n {
        *pd.add(i) = crate::math::silu(*pd.add(i)) * *pu.add(i);
        i += 1;
    }
}

// ----------------------------------------------------------------------------------------------------------
// Activation quantization (plain layout, one group at a time)
// ----------------------------------------------------------------------------------------------------------

#[target_feature(enable = "avx2,fma")]
pub unsafe fn absmax(x: &[f32]) -> f32 {
    let n = x.len();
    let p = x.as_ptr();
    let sign = _mm256_set1_ps(-0.0);
    let mut mv = _mm256_setzero_ps();
    let mut i = 0;
    while i + 8 <= n {
        mv = _mm256_max_ps(mv, _mm256_andnot_ps(sign, _mm256_loadu_ps(p.add(i))));
        i += 8;
    }
    let s = _mm_max_ps(_mm256_castps256_ps128(mv), _mm256_extractf128_ps::<1>(mv));
    let s = _mm_max_ps(s, _mm_movehl_ps(s, s));
    let s = _mm_max_ss(s, _mm_shuffle_ps::<1>(s, s));
    let mut m = _mm_cvtss_f32(s);
    while i < n {
        let v = (*p.add(i)).abs();
        if v > m {
            m = v;
        }
        i += 1;
    }
    m
}

/// q[i] = round(x[i] * inv), clamped by construction to [-127, 127]. `x.len()` must be a multiple of 32.
#[target_feature(enable = "avx2,fma")]
pub unsafe fn quant_group(x: &[f32], inv: f32, q: &mut [i8]) {
    let n = x.len();
    let (px, pq) = (x.as_ptr(), q.as_mut_ptr());
    let iv = _mm256_set1_ps(inv);
    let perm = _mm256_setr_epi32(0, 4, 1, 5, 2, 6, 3, 7);
    let mut i = 0;
    while i + 32 <= n {
        let c0 = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_loadu_ps(px.add(i)), iv));
        let c1 = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_loadu_ps(px.add(i + 8)), iv));
        let c2 = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_loadu_ps(px.add(i + 16)), iv));
        let c3 = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_loadu_ps(px.add(i + 24)), iv));
        let p01 = _mm256_packs_epi32(c0, c1);
        let p23 = _mm256_packs_epi32(c2, c3);
        let b = _mm256_packs_epi16(p01, p23);
        let b = _mm256_permutevar8x32_epi32(b, perm);
        _mm256_storeu_si256(pq.add(i) as *mut __m256i, b);
        i += 32;
    }
}

// ----------------------------------------------------------------------------------------------------------
// q8 weights x int8 activations
// ----------------------------------------------------------------------------------------------------------

/// R consecutive weight rows x N consecutive activation vectors. Activations carry one scale per 32 elements.
#[target_feature(enable = "avx2,fma")]
#[inline]
unsafe fn q8_tile<const R: usize, const N: usize>(
    w: &QMat,
    a: &Act,
    r: usize,
    t: usize,
    out: *mut f32,
    os: usize,
) {
    let cols = w.cols;
    let gs = w.gs;
    let ng = cols / gs;
    let na = cols / 32;
    let wp = w.data.as_ptr().add(r * cols) as *const i8;
    let sp = w.scales.as_ptr().add(r * ng);
    let xq = a.q.as_ptr().add(t * cols);
    let xs = a.xs.as_ptr().add(t * na);
    let ones = _mm256_set1_epi16(1);
    let mut acc = [[_mm256_setzero_ps(); N]; R];
    for k in 0..na {
        let off = k * 32;
        let g = off / gs;
        let mut xv = [_mm256_setzero_si256(); N];
        let mut xsc = [0f32; N];
        for n in 0..N {
            xv[n] = _mm256_loadu_si256(xq.add(n * cols + off) as *const __m256i);
            xsc[n] = *xs.add(n * na + k);
        }
        for rr in 0..R {
            let wv = _mm256_loadu_si256(wp.add(rr * cols + off) as *const __m256i);
            let aw = _mm256_abs_epi8(wv);
            let sc = *sp.add(rr * ng + g);
            for n in 0..N {
                let sx = _mm256_sign_epi8(xv[n], wv);
                let p = _mm256_maddubs_epi16(aw, sx);
                let i = _mm256_madd_epi16(p, ones);
                acc[rr][n] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(i), _mm256_set1_ps(sc * xsc[n]), acc[rr][n]);
            }
        }
    }
    for rr in 0..R {
        for n in 0..N {
            *out.add((t + n) * os + r + rr) = hsum(acc[rr][n]);
        }
    }
}

#[target_feature(enable = "avx2,fma")]
unsafe fn q8_toks<const R: usize>(w: &QMat, a: &Act, r: usize, out: *mut f32, os: usize) {
    let m = a.m;
    let mut t = 0;
    while t + 4 <= m {
        q8_tile::<R, 4>(w, a, r, t, out, os);
        t += 4;
    }
    if t + 2 <= m {
        q8_tile::<R, 2>(w, a, r, t, out, os);
        t += 2;
    }
    if t < m {
        q8_tile::<R, 1>(w, a, r, t, out, os);
    }
}

#[target_feature(enable = "avx2,fma")]
pub unsafe fn q8_rows(w: &QMat, r0: usize, r1: usize, a: &Act, out: *mut f32, os: usize) {
    let mut r = r0;
    if a.m == 1 {
        while r + 4 <= r1 {
            q8_tile::<4, 1>(w, a, r, 0, out, os);
            r += 4;
        }
    }
    while r + 2 <= r1 {
        q8_toks::<2>(w, a, r, out, os);
        r += 2;
    }
    if r < r1 {
        q8_toks::<1>(w, a, r, out, os);
    }
}

// ----------------------------------------------------------------------------------------------------------
// q4 weights x int8 activations (deinterleaved layout, see module docs)
// ----------------------------------------------------------------------------------------------------------

/// PAIR = group size 32 (one 32-byte weight step covers two groups); otherwise gs is a multiple of 64.
#[target_feature(enable = "avx2,fma")]
#[inline]
unsafe fn q4_tile<const R: usize, const N: usize, const PAIR: bool>(
    w: &QMat,
    a: &Act,
    r: usize,
    t: usize,
    out: *mut f32,
    os: usize,
) {
    let cols = w.cols;
    let gs = w.gs;
    let ng = cols / gs;
    let steps = cols / 64;
    let rb = cols / 2;
    let wp = w.data.as_ptr().add(r * rb);
    let sp = w.scales.as_ptr().add(r * ng);
    let xq = a.q.as_ptr().add(t * cols);
    let xv = a.xsv.as_ptr().add(t * steps * 8);
    let cv = a.corr.as_ptr().add(t * steps * 8);
    let ones = _mm256_set1_epi16(1);
    let m0f = _mm256_set1_epi8(0x0f);
    let idx = _mm256_setr_epi32(0, 0, 0, 0, 1, 1, 1, 1);
    let mut acc = [[_mm256_setzero_ps(); N]; R];
    for s in 0..steps {
        let mut lo = [_mm256_setzero_si256(); R];
        let mut hi = [_mm256_setzero_si256(); R];
        let mut rs = [_mm256_setzero_ps(); R];
        for rr in 0..R {
            let wb = _mm256_loadu_si256(wp.add(rr * rb + s * 32) as *const __m256i);
            lo[rr] = _mm256_and_si256(wb, m0f);
            hi[rr] = _mm256_and_si256(_mm256_srli_epi16::<4>(wb), m0f);
            rs[rr] = if PAIR {
                let two = _mm_castsi128_ps(_mm_loadl_epi64(sp.add(rr * ng + 2 * s) as *const __m128i));
                _mm256_permutevar8x32_ps(_mm256_castps128_ps256(two), idx)
            } else {
                _mm256_set1_ps(*sp.add(rr * ng + (s * 64) / gs))
            };
        }
        for n in 0..N {
            let xe = _mm256_loadu_si256(xq.add(n * cols + s * 64) as *const __m256i);
            let xo = _mm256_loadu_si256(xq.add(n * cols + s * 64 + 32) as *const __m256i);
            let xsv = _mm256_loadu_ps(xv.add(n * steps * 8 + s * 8));
            let c = _mm256_loadu_si256(cv.add(n * steps * 8 + s * 8) as *const __m256i);
            for rr in 0..R {
                let p = _mm256_add_epi16(_mm256_maddubs_epi16(lo[rr], xe), _mm256_maddubs_epi16(hi[rr], xo));
                let d = _mm256_sub_epi32(_mm256_madd_epi16(p, ones), c);
                acc[rr][n] = _mm256_fmadd_ps(
                    _mm256_cvtepi32_ps(d),
                    _mm256_mul_ps(rs[rr], xsv),
                    acc[rr][n],
                );
            }
        }
    }
    for rr in 0..R {
        for n in 0..N {
            *out.add((t + n) * os + r + rr) = hsum(acc[rr][n]);
        }
    }
}

#[target_feature(enable = "avx2,fma")]
unsafe fn q4_toks<const R: usize, const PAIR: bool>(w: &QMat, a: &Act, r: usize, out: *mut f32, os: usize) {
    let m = a.m;
    let mut t = 0;
    while t + 4 <= m {
        q4_tile::<R, 4, PAIR>(w, a, r, t, out, os);
        t += 4;
    }
    if t + 2 <= m {
        q4_tile::<R, 2, PAIR>(w, a, r, t, out, os);
        t += 2;
    }
    if t < m {
        q4_tile::<R, 1, PAIR>(w, a, r, t, out, os);
    }
}

#[target_feature(enable = "avx2,fma")]
pub unsafe fn q4_rows<const PAIR: bool>(w: &QMat, r0: usize, r1: usize, a: &Act, out: *mut f32, os: usize) {
    let mut r = r0;
    if a.m == 1 {
        while r + 4 <= r1 {
            q4_tile::<4, 1, PAIR>(w, a, r, 0, out, os);
            r += 4;
        }
    }
    while r + 2 <= r1 {
        q4_toks::<2, PAIR>(w, a, r, out, os);
        r += 2;
    }
    if r < r1 {
        q4_toks::<1, PAIR>(w, a, r, out, os);
    }
}

// ----------------------------------------------------------------------------------------------------------
// SSE2 tier: baseline x86-64, no feature detection and no OS support needed beyond normal FP/SSE state.
// Used when the OS does not enable AVX (or with `--no-avx`-like conditions). One row x one activation vector.
// ----------------------------------------------------------------------------------------------------------

#[inline(always)]
unsafe fn sx8(v: __m128i) -> (__m128i, __m128i) {
    let s = _mm_cmpgt_epi8(_mm_setzero_si128(), v);
    (_mm_unpacklo_epi8(v, s), _mm_unpackhi_epi8(v, s))
}

#[inline(always)]
unsafe fn hsum_ps128(v: __m128) -> f32 {
    let s = _mm_add_ps(v, _mm_movehl_ps(v, v));
    let s = _mm_add_ss(s, _mm_shuffle_ps::<1>(s, s));
    _mm_cvtss_f32(s)
}

pub unsafe fn q8_rows_sse2(w: &QMat, r0: usize, r1: usize, a: &Act, out: *mut f32, os: usize) {
    let (cols, gs) = (w.cols, w.gs);
    let ng = cols / gs;
    let na = cols / 32;
    for r in r0..r1 {
        let wp = w.data.as_ptr().add(r * cols) as *const __m128i;
        let sp = w.scales.as_ptr().add(r * ng);
        for t in 0..a.m {
            let xq = a.q.as_ptr().add(t * cols) as *const __m128i;
            let xs = a.xs.as_ptr().add(t * na);
            let mut acc = _mm_setzero_ps();
            for k in 0..na {
                let (w0, w1) = sx8(_mm_loadu_si128(wp.add(2 * k)));
                let (w2, w3) = sx8(_mm_loadu_si128(wp.add(2 * k + 1)));
                let (x0, x1) = sx8(_mm_loadu_si128(xq.add(2 * k)));
                let (x2, x3) = sx8(_mm_loadu_si128(xq.add(2 * k + 1)));
                let s = _mm_add_epi32(
                    _mm_add_epi32(_mm_madd_epi16(w0, x0), _mm_madd_epi16(w1, x1)),
                    _mm_add_epi32(_mm_madd_epi16(w2, x2), _mm_madd_epi16(w3, x3)),
                );
                let sc = *sp.add(k * 32 / gs) * *xs.add(k);
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_cvtepi32_ps(s), _mm_set1_ps(sc)));
            }
            *out.add(t * os + r) = hsum_ps128(acc);
        }
    }
}

pub unsafe fn q4_rows_sse2(w: &QMat, r0: usize, r1: usize, a: &Act, out: *mut f32, os: usize) {
    let (cols, gs) = (w.cols, w.gs);
    let ng = cols / gs;
    let steps = cols / 64;
    let rb = cols / 2;
    let zero = _mm_setzero_si128();
    let m0f = _mm_set1_epi8(0x0f);
    for r in r0..r1 {
        let wp = w.data.as_ptr().add(r * rb);
        let sp = w.scales.as_ptr().add(r * ng);
        for t in 0..a.m {
            let xq = a.q.as_ptr().add(t * cols);
            let xv = a.xsv.as_ptr().add(t * steps * 8);
            let cv = a.corr.as_ptr().add(t * steps * 8);
            let mut acc = _mm_setzero_ps();
            for s in 0..steps {
                for h in 0..2usize {
                    // 16 weight bytes = 16 even + 16 odd elements of this step
                    let wb = _mm_loadu_si128(wp.add(s * 32 + h * 16) as *const __m128i);
                    let lo = _mm_and_si128(wb, m0f);
                    let hi = _mm_and_si128(_mm_srli_epi16::<4>(wb), m0f);
                    let xe = _mm_loadu_si128(xq.add(s * 64 + h * 16) as *const __m128i);
                    let xo = _mm_loadu_si128(xq.add(s * 64 + 32 + h * 16) as *const __m128i);
                    let (xe0, xe1) = sx8(xe);
                    let (xo0, xo1) = sx8(xo);
                    let p = _mm_add_epi32(
                        _mm_add_epi32(
                            _mm_madd_epi16(_mm_unpacklo_epi8(lo, zero), xe0),
                            _mm_madd_epi16(_mm_unpackhi_epi8(lo, zero), xe1),
                        ),
                        _mm_add_epi32(
                            _mm_madd_epi16(_mm_unpacklo_epi8(hi, zero), xo0),
                            _mm_madd_epi16(_mm_unpackhi_epi8(hi, zero), xo1),
                        ),
                    );
                    let d = _mm_sub_epi32(p, _mm_loadu_si128(cv.add(s * 8 + h * 4) as *const __m128i));
                    // per-lane weight scale: gs 32 -> half h uses group 2s+h; otherwise one group per step
                    let wsc = if gs == 32 { *sp.add(2 * s + h) } else { *sp.add((s * 64) / gs) };
                    let sv = _mm_mul_ps(_mm_set1_ps(wsc), _mm_loadu_ps(xv.add(s * 8 + h * 4)));
                    acc = _mm_add_ps(acc, _mm_mul_ps(_mm_cvtepi32_ps(d), sv));
                }
            }
            *out.add(t * os + r) = hsum_ps128(acc);
        }
    }
}
