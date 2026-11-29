use crate::cpu;
use alloc::vec;
use alloc::vec::Vec;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum QType {
    F32 = 0,
    Q8 = 1,
    Q4 = 2,
}

impl QType {
    pub fn from_u32(v: u32) -> Option<QType> {
        match v {
            0 => Some(QType::F32),
            1 => Some(QType::Q8),
            2 => Some(QType::Q4),
            _ => None,
        }
    }
}

#[derive(Clone, Copy)]
pub struct QMat<'a> {
    pub qt: QType,
    pub rows: usize,
    pub cols: usize,
    pub gs: usize,
    pub(crate) data: &'a [u8],
    pub(crate) scales: &'a [f32],
}

#[inline]
pub(crate) fn as_f32(b: &[u8]) -> &[f32] {
    debug_assert!(b.as_ptr() as usize % 4 == 0 && b.len() % 4 == 0);
    unsafe { core::slice::from_raw_parts(b.as_ptr() as *const f32, b.len() / 4) }
}

// ----------------------------------------------------------------------------------------------------------
// Quantized activations
// ----------------------------------------------------------------------------------------------------------

/// A batch of `m` activation vectors of length `cols`: the f32 values (`x`, filled by the caller) and, after
/// [`Act::prep`], their int8 quantization matching the weight matrix that will consume them.
///
/// Layouts (`q`): q8 weights use the plain order. q4 weights use, for every 64-element step, the 32 even elements
/// followed by the 32 odd ones. `corr` / `xsv` hold, per 64-element step, 8 lanes of (8 * sum of activations) share
/// and activation scales, so the q4 kernel needs no per-row bookkeeping for the "nibble - 8" offset.
pub struct Act {
    pub m: usize,
    pub cols: usize,
    pub x: Vec<f32>,
    pub(crate) q: Vec<i8>,
    pub(crate) xs: Vec<f32>,
    pub(crate) xsv: Vec<f32>,
    pub(crate) corr: Vec<i32>,
    pub(crate) gsum: Vec<i32>,
    tmp: Vec<i8>,
    qgs: usize,
    nibble: bool,
    qvalid: bool,
}

impl Act {
    pub fn new(max_m: usize, max_cols: usize) -> Act {
        let max_cols = (max_cols + 63) / 64 * 64;
        Act {
            m: 0,
            cols: 0,
            x: vec![0.0; max_m * max_cols],
            q: vec![0; max_m * max_cols],
            xs: vec![0.0; max_m * max_cols / 32],
            xsv: vec![0.0; max_m * max_cols / 8],
            corr: vec![0; max_m * max_cols / 8],
            gsum: vec![0; max_m * max_cols / 32],
            tmp: vec![0; max_cols],
            qgs: 0,
            nibble: false,
            qvalid: false,
        }
    }

    /// Set the shape (`m` vectors of `cols`) and quantize `x` for `w` when the fast kernels apply to it.
    pub fn prep(&mut self, m: usize, cols: usize, w: &QMat) {
        self.m = m;
        self.cols = cols;
        self.qvalid = false;
        if !(cpu::fast() && w.fast_ok() && w.cols == cols) {
            return;
        }
        let gs = w.gs;
        let nib = w.qt == QType::Q4;
        // q8: one activation scale per 32 elements whatever the weight group size (less quantization noise).
        let ags = if nib { gs } else { 32 };
        let ng = cols / ags;
        for t in 0..m {
            let x = &self.x[t * cols..(t + 1) * cols];
            let xs = &mut self.xs[t * ng..(t + 1) * ng];
            if !nib {
                quantize_row(x, ags, &mut self.q[t * cols..(t + 1) * cols], xs);
            } else {
                quantize_row(x, gs, &mut self.tmp[..cols], xs);
                nibble_layout(
                    &self.tmp[..cols],
                    gs,
                    xs,
                    &mut self.gsum[t * ng..(t + 1) * ng],
                    &mut self.q[t * cols..(t + 1) * cols],
                    &mut self.xsv[t * (cols / 8)..(t + 1) * (cols / 8)],
                    &mut self.corr[t * (cols / 8)..(t + 1) * (cols / 8)],
                );
            }
        }
        self.qgs = gs;
        self.nibble = nib;
        self.qvalid = true;
    }

    #[inline]
    fn matches(&self, w: &QMat) -> bool {
        self.qvalid && self.qgs == w.gs && self.nibble == (w.qt == QType::Q4) && self.cols == w.cols
    }
}

/// Symmetric int8 quantization per group of `gs` (a multiple of 32): scale = max|x| / 127.
fn quantize_row(x: &[f32], gs: usize, q: &mut [i8], xs: &mut [f32]) {
    let ng = x.len() / gs;
    for g in 0..ng {
        let xg = &x[g * gs..(g + 1) * gs];
        let qg = &mut q[g * gs..(g + 1) * gs];
        #[cfg(nqm_x86)]
        if cpu::avx2() {
            let amax = unsafe { crate::x86::absmax(xg) };
            let (s, inv) = if amax > 0.0 { (amax / 127.0, 127.0 / amax) } else { (0.0, 0.0) };
            xs[g] = s;
            unsafe { crate::x86::quant_group(xg, inv, qg) };
            continue;
        }
        let mut amax = 0.0f32;
        for &v in xg {
            let a = if v < 0.0 { -v } else { v };
            if a > amax {
                amax = a;
            }
        }
        let (s, inv) = if amax > 0.0 { (amax / 127.0, 127.0 / amax) } else { (0.0, 0.0) };
        xs[g] = s;
        for i in 0..gs {
            let t = xg[i] * inv;
            qg[i] = (t + if t >= 0.0 { 0.5 } else { -0.5 }) as i32 as i8;
        }
    }
}

/// Plain int8 row -> q4 layout, plus group sums, per-step correction and scale vectors.
fn nibble_layout(
    src: &[i8],
    gs: usize,
    xs: &[f32],
    gsum: &mut [i32],
    dst: &mut [i8],
    xsv: &mut [f32],
    corr: &mut [i32],
) {
    let cols = src.len();
    let ng = cols / gs;
    let steps = cols / 64;
    for g in 0..ng {
        let mut s = 0i32;
        for &v in &src[g * gs..(g + 1) * gs] {
            s += v as i32;
        }
        gsum[g] = s;
    }
    for s in 0..steps {
        let o = s * 8;
        if gs == 32 {
            let (g0, g1) = (gsum[2 * s], gsum[2 * s + 1]);
            for l in 0..4 {
                corr[o + l] = 2 * g0;
                corr[o + 4 + l] = 2 * g1;
                xsv[o + l] = xs[2 * s];
                xsv[o + 4 + l] = xs[2 * s + 1];
            }
        } else {
            let mut sum = 0i32;
            for &v in &src[s * 64..(s + 1) * 64] {
                sum += v as i32;
            }
            let sc = xs[(s * 64) / gs];
            for l in 0..8 {
                corr[o + l] = sum;
                xsv[o + l] = sc;
            }
        }
        let b = s * 64;
        for j in 0..32 {
            dst[b + j] = src[b + 2 * j];
            dst[b + 32 + j] = src[b + 2 * j + 1];
        }
    }
}

// ----------------------------------------------------------------------------------------------------------
// Matrix kernels
// ----------------------------------------------------------------------------------------------------------

impl<'a> QMat<'a> {
    /// The int8-activation kernels support this matrix (group size and shape constraints).
    pub fn fast_ok(&self) -> bool {
        match self.qt {
            QType::F32 => false,
            QType::Q8 => self.gs % 32 == 0 && self.cols % self.gs == 0,
            QType::Q4 => (self.gs == 32 || self.gs % 64 == 0) && self.cols % self.gs == 0 && self.cols % 64 == 0,
        }
    }

    /// out = self * x for one f32 vector, original (reference) numerics.
    pub fn matvec(&self, out: &mut [f32], x: &[f32]) {
        debug_assert_eq!(x.len(), self.cols);
        debug_assert!(out.len() >= self.rows);
        for r in 0..self.rows {
            out[r] = self.row_dot_exact(r, x);
        }
    }

    /// Rows `r0..r1` of `self * a` for every vector of the batch; result `t`, row `r` goes to `out[t * os + r]`.
    ///
    /// # Safety
    /// `out` must be valid for `a.m * os` floats; concurrent callers must use disjoint row ranges.
    pub unsafe fn rows(&self, r0: usize, r1: usize, a: &Act, out: *mut f32, os: usize) {
        if cpu::fast() && a.matches(self) {
            #[cfg(nqm_x86)]
            if cpu::avx2() {
                match self.qt {
                    QType::Q8 => crate::x86::q8_rows(self, r0, r1, a, out, os),
                    QType::Q4 if self.gs == 32 => crate::x86::q4_rows::<true>(self, r0, r1, a, out, os),
                    _ => crate::x86::q4_rows::<false>(self, r0, r1, a, out, os),
                }
                return;
            }
            #[cfg(nqm_x86)]
            if cpu::sse2() {
                match self.qt {
                    QType::Q8 => crate::x86::q8_rows_sse2(self, r0, r1, a, out, os),
                    _ => crate::x86::q4_rows_sse2(self, r0, r1, a, out, os),
                }
                return;
            }
            self.rows_portable(r0, r1, a, out, os);
            return;
        }
        self.rows_exact(r0, r1, a, out, os);
    }

    unsafe fn rows_exact(&self, r0: usize, r1: usize, a: &Act, out: *mut f32, os: usize) {
        let cols = self.cols;
        for r in r0..r1 {
            for t in 0..a.m {
                *out.add(t * os + r) = self.row_dot_exact(r, &a.x[t * cols..(t + 1) * cols]);
            }
        }
    }

    /// Plain-Rust integer kernels (any CPU); same results as the SIMD ones up to float summation order.
    pub(crate) unsafe fn rows_portable(&self, r0: usize, r1: usize, a: &Act, out: *mut f32, os: usize) {
        for r in r0..r1 {
            for t in 0..a.m {
                let v = if self.qt == QType::Q8 { self.q8_row_int(a, r, t) } else { self.q4_row_int(a, r, t) };
                *out.add(t * os + r) = v;
            }
        }
    }

    fn q8_row_int(&self, a: &Act, r: usize, t: usize) -> f32 {
        let (cols, gs) = (self.cols, self.gs);
        let ng = cols / gs;
        let na = cols / 32;
        let w = &self.data[r * cols..(r + 1) * cols];
        let sc = &self.scales[r * ng..(r + 1) * ng];
        let xq = &a.q[t * cols..(t + 1) * cols];
        let xs = &a.xs[t * na..(t + 1) * na];
        let mut total = 0.0f32;
        for k in 0..na {
            let mut s = 0i32;
            let wg = &w[k * 32..(k + 1) * 32];
            let xg = &xq[k * 32..(k + 1) * 32];
            for j in 0..32 {
                s += (wg[j] as i8 as i32) * (xg[j] as i32);
            }
            total += s as f32 * (sc[k * 32 / gs] * xs[k]);
        }
        total
    }

    fn q4_row_int(&self, a: &Act, r: usize, t: usize) -> f32 {
        let (cols, gs) = (self.cols, self.gs);
        let ng = cols / gs;
        let rb = cols / 2;
        let gb = gs / 2;
        let w = &self.data[r * rb..(r + 1) * rb];
        let sc = &self.scales[r * ng..(r + 1) * ng];
        let xq = &a.q[t * cols..(t + 1) * cols];
        let xs = &a.xs[t * ng..(t + 1) * ng];
        let gsum = &a.gsum[t * ng..(t + 1) * ng];
        let mut total = 0.0f32;
        for g in 0..ng {
            let mut s = 0i32;
            for c in 0..gb / 16 {
                let b0 = g * gb + c * 16;
                let (step, half) = (b0 / 32, (b0 % 32) / 16);
                let xe = &xq[step * 64 + half * 16..step * 64 + half * 16 + 16];
                let xo = &xq[step * 64 + 32 + half * 16..step * 64 + 32 + half * 16 + 16];
                let wb = &w[b0..b0 + 16];
                for j in 0..16 {
                    s += (wb[j] & 0x0F) as i32 * xe[j] as i32 + (wb[j] >> 4) as i32 * xo[j] as i32;
                }
            }
            total += (s - 8 * gsum[g]) as f32 * (sc[g] * xs[g]);
        }
        total
    }

    /// Original f32-activation dot product of row `r` with `x` (reference numerics).
    pub(crate) fn row_dot_exact(&self, r: usize, x: &[f32]) -> f32 {
        let cols = self.cols;
        let gs = self.gs;
        match self.qt {
            QType::F32 => crate::math::dot(&as_f32(self.data)[r * cols..(r + 1) * cols], x),
            QType::Q8 => {
                let ng = cols / gs;
                let w = &self.data[r * cols..(r + 1) * cols];
                let sc = &self.scales[r * ng..(r + 1) * ng];
                let mut total = 0.0f32;
                for g in 0..ng {
                    let wg = &w[g * gs..(g + 1) * gs];
                    let xg = &x[g * gs..(g + 1) * gs];
                    let mut acc = [0.0f32; 8];
                    for (wc, xc) in wg.chunks_exact(8).zip(xg.chunks_exact(8)) {
                        for j in 0..8 {
                            acc[j] += (wc[j] as i8) as f32 * xc[j];
                        }
                    }
                    let s = ((acc[0] + acc[1]) + (acc[2] + acc[3])) + ((acc[4] + acc[5]) + (acc[6] + acc[7]));
                    total += s * sc[g];
                }
                total
            }
            QType::Q4 => {
                let ng = cols / gs;
                let rb = cols / 2;
                let gb = gs / 2;
                let w = &self.data[r * rb..(r + 1) * rb];
                let sc = &self.scales[r * ng..(r + 1) * ng];
                let mut total = 0.0f32;
                for g in 0..ng {
                    let wg = &w[g * gb..(g + 1) * gb];
                    let xg = &x[g * gs..(g + 1) * gs];
                    let mut acc = [0.0f32; 8];
                    for (wc, xc) in wg.chunks_exact(4).zip(xg.chunks_exact(8)) {
                        for k in 0..4 {
                            let b = wc[k];
                            acc[2 * k] += ((b & 0x0F) as i32 - 8) as f32 * xc[2 * k];
                            acc[2 * k + 1] += ((b >> 4) as i32 - 8) as f32 * xc[2 * k + 1];
                        }
                    }
                    let s = ((acc[0] + acc[1]) + (acc[2] + acc[3])) + ((acc[4] + acc[5]) + (acc[6] + acc[7]));
                    total += s * sc[g];
                }
                total
            }
        }
    }

    pub fn row_into(&self, r: usize, out: &mut [f32]) {
        let cols = self.cols;
        let gs = self.gs;
        match self.qt {
            QType::F32 => out[..cols].copy_from_slice(&as_f32(self.data)[r * cols..(r + 1) * cols]),
            QType::Q8 => {
                let ng = cols / gs;
                let w = &self.data[r * cols..(r + 1) * cols];
                let sc = &self.scales[r * ng..(r + 1) * ng];
                for g in 0..ng {
                    let s = sc[g];
                    for c in g * gs..(g + 1) * gs {
                        out[c] = (w[c] as i8) as f32 * s;
                    }
                }
            }
            QType::Q4 => {
                let ng = cols / gs;
                let w = &self.data[r * (cols / 2)..(r + 1) * (cols / 2)];
                let sc = &self.scales[r * ng..(r + 1) * ng];
                for c in 0..cols {
                    let b = w[c / 2];
                    let q = if c & 1 == 0 { b & 0x0F } else { b >> 4 } as i32 - 8;
                    out[c] = q as f32 * sc[c / gs];
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Rng(u64);
    impl Rng {
        fn next(&mut self) -> u32 {
            self.0 ^= self.0 << 13;
            self.0 ^= self.0 >> 7;
            self.0 ^= self.0 << 17;
            (self.0 >> 32) as u32
        }
        fn f(&mut self) -> f32 {
            (self.next() % 20001) as f32 / 10000.0 - 1.0
        }
    }

    fn make(rng: &mut Rng, qt: QType, rows: usize, cols: usize, gs: usize) -> (Vec<u8>, Vec<f32>) {
        let n = if qt == QType::Q8 { rows * cols } else { rows * cols / 2 };
        let data: Vec<u8> = (0..n).map(|_| rng.next() as u8).collect();
        let scales: Vec<f32> = (0..rows * cols / gs).map(|_| 0.002 + 0.001 * rng.f()).collect();
        (data, scales)
    }

    fn check(qt: QType, rows: usize, cols: usize, gs: usize, m: usize) {
        let mut rng = Rng(0x1234_5678_9abc_def1 ^ (rows * 31 + cols * 7 + gs + m) as u64);
        let (data, scales) = make(&mut rng, qt, rows, cols, gs);
        let w = QMat { qt, rows, cols, gs, data: &data, scales: &scales };
        assert!(w.fast_ok());
        let mut a = Act::new(m, cols);
        for t in 0..m {
            for i in 0..cols {
                // a few large outliers so group scales differ
                let o = if (i * 7 + t) % 61 == 0 { 9.0 } else { 1.0 };
                a.x[t * cols + i] = rng.f() * o;
            }
        }
        a.prep(m, cols, &w);
        assert!(a.matches(&w));
        let mut exact = vec![0f32; m * rows];
        let mut port = vec![0f32; m * rows];
        let mut simd = vec![0f32; m * rows];
        #[cfg(nqm_x86)]
        unsafe {
            let mut s2 = vec![0f32; m * rows];
            match qt {
                QType::Q8 => crate::x86::q8_rows_sse2(&w, 0, rows, &a, s2.as_mut_ptr(), rows),
                _ => crate::x86::q4_rows_sse2(&w, 0, rows, &a, s2.as_mut_ptr(), rows),
            }
            let sc = port.iter().map(|v| v.abs()).fold(0.0f32, f32::max).max(1e-3);
            let _ = &mut port;
            unsafe { w.rows_portable(0, rows, &a, port.as_mut_ptr(), rows) };
            for i in 0..m * rows {
                assert!((s2[i] - port[i]).abs() <= 1e-4 * sc.max(1.0), "sse2 {qt:?} r{rows} c{cols} gs{gs} m{m} i{i}: {} vs {}", s2[i], port[i]);
            }
        }
        unsafe {
            w.rows_exact(0, rows, &a, exact.as_mut_ptr(), rows);
            w.rows_portable(0, rows, &a, port.as_mut_ptr(), rows);
            #[cfg(nqm_x86)]
            if cpu::avx2() {
                match qt {
                    QType::Q8 => crate::x86::q8_rows(&w, 0, rows, &a, simd.as_mut_ptr(), rows),
                    _ if gs == 32 => crate::x86::q4_rows::<true>(&w, 0, rows, &a, simd.as_mut_ptr(), rows),
                    _ => crate::x86::q4_rows::<false>(&w, 0, rows, &a, simd.as_mut_ptr(), rows),
                }
            } else {
                simd.copy_from_slice(&port);
            }
            #[cfg(not(nqm_x86))]
            simd.copy_from_slice(&port);
        }
        let (mut e2, mut n2) = (0f64, 0f64);
        for i in 0..m * rows {
            e2 += ((simd[i] - exact[i]) as f64).powi(2);
            n2 += (exact[i] as f64).powi(2);
        }
        // vs exact f32 activations: only int8 activation quantization error.
        assert!((e2 / n2.max(1e-12)).sqrt() < 0.05, "{qt:?} r{rows} c{cols} gs{gs} m{m}: rel rms {}", (e2 / n2).sqrt());
        let scale = exact.iter().map(|v| v.abs()).fold(0.0f32, f32::max).max(1e-3);
        for i in 0..m * rows {
            // SIMD vs portable: same integer math, only float summation order differs.
            assert!(
                (simd[i] - port[i]).abs() <= 1e-4 * scale,
                "{qt:?} r{rows} c{cols} gs{gs} m{m} i{i}: simd {} portable {}",
                simd[i],
                port[i]
            );
        }
    }

    #[test]
    fn q8_kernels() {
        for &(rows, cols, gs) in &[(8, 128, 32), (13, 192, 64), (7, 256, 128), (5, 96, 32)] {
            for m in [1, 2, 3, 4, 5, 8] {
                check(QType::Q8, rows, cols, gs, m);
            }
        }
    }

    #[test]
    fn q4_kernels() {
        for &(rows, cols, gs) in &[(8, 128, 32), (13, 192, 64), (7, 256, 128), (5, 64, 32), (6, 320, 64)] {
            for m in [1, 2, 3, 4, 5, 8] {
                check(QType::Q4, rows, cols, gs, m);
            }
        }
    }

    #[test]
    fn quantize_roundtrip() {
        let mut rng = Rng(77);
        let x: Vec<f32> = (0..128).map(|_| rng.f() * 3.0).collect();
        let mut q = vec![0i8; 128];
        let mut xs = vec![0f32; 4];
        quantize_row(&x, 32, &mut q, &mut xs);
        for i in 0..128 {
            let d = (q[i] as f32 * xs[i / 32] - x[i]).abs();
            assert!(d <= xs[i / 32] * 0.51, "i={i} d={d}");
        }
        assert!(q.iter().all(|&v| v != -128));
    }
}
