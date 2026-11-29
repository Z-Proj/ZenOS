//! Runtime CPU feature detection plus the global kernel switches.
//!
//! Detection is done with raw `cpuid` / `xgetbv`, so it works in `no_std` and on any OS: AVX state is
//! only trusted when the OS has enabled it in XCR0 (a kernel that does not save YMM registers on
//! context switch must not advertise it; if ZenOS ever corrupts results, run with `--no-simd`).

use core::sync::atomic::{AtomicBool, AtomicU8, Ordering::Relaxed};

const F_AVX2: u8 = 1; // AVX2 + FMA, YMM state enabled by the OS
const F_F16C: u8 = 2; // F16C (only reported together with AVX2)
const UNINIT: u8 = 0x80;

static FEAT: AtomicU8 = AtomicU8::new(UNINIT);
static SIMD: AtomicBool = AtomicBool::new(true);
static AVX: AtomicBool = AtomicBool::new(true);
static FAST: AtomicBool = AtomicBool::new(true);

#[cfg(nqm_x86)]
fn detect() -> u8 {
    use core::arch::x86_64::{__cpuid, __cpuid_count};
    unsafe {
        if __cpuid(0).eax < 7 {
            return 0;
        }
        let c1 = __cpuid(1).ecx;
        let osxsave = c1 & (1 << 27) != 0;
        let avx = c1 & (1 << 28) != 0;
        if !osxsave || !avx {
            return 0;
        }
        let lo: u32;
        let hi: u32;
        core::arch::asm!(
            "xgetbv",
            in("ecx") 0u32,
            out("eax") lo,
            out("edx") hi,
            options(nomem, nostack, preserves_flags)
        );
        let _ = hi;
        if lo & 6 != 6 {
            return 0; // XMM and YMM state not both enabled
        }
        let fma = c1 & (1 << 12) != 0;
        let f16c = c1 & (1 << 29) != 0;
        let avx2 = __cpuid_count(7, 0).ebx & (1 << 5) != 0;
        let mut f = 0;
        if fma && avx2 {
            f |= F_AVX2;
            if f16c {
                f |= F_F16C;
            }
        }
        f
    }
}

#[cfg(not(nqm_x86))]
fn detect() -> u8 {
    0
}

#[inline]
fn feat() -> u8 {
    let f = FEAT.load(Relaxed);
    if f != UNINIT {
        return f;
    }
    let d = detect();
    FEAT.store(d, Relaxed);
    d
}

/// AVX2 + FMA kernels may be used.
#[inline]
pub fn avx2() -> bool {
    cfg!(nqm_x86) && SIMD.load(Relaxed) && AVX.load(Relaxed) && feat() & F_AVX2 != 0
}

/// SSE2 integer kernels (every x86-64 CPU) may be used.
#[inline]
pub fn sse2() -> bool {
    cfg!(nqm_x86) && SIMD.load(Relaxed)
}

/// AVX2 + FMA + F16C kernels (f16 KV cache conversions) may be used.
#[inline]
pub fn f16c() -> bool {
    cfg!(nqm_x86) && SIMD.load(Relaxed) && AVX.load(Relaxed) && feat() & F_F16C != 0
}

/// Allow / forbid hand-written SIMD (`--no-simd`).
pub fn set_simd(on: bool) {
    SIMD.store(on, Relaxed);
}

/// Allow / forbid the AVX tier only (SSE2 kernels stay on): `--no-avx`, handy to test what a kernel without AVX does.
pub fn set_avx(on: bool) {
    AVX.store(on, Relaxed);
}

/// int8-activation kernels (default). `false` selects the original f32-activation reference path.
#[inline]
pub fn fast() -> bool {
    FAST.load(Relaxed)
}

pub fn set_fast(on: bool) {
    FAST.store(on, Relaxed);
}

pub fn describe() -> &'static str {
    match (avx2(), f16c()) {
        (true, true) => "avx2+fma+f16c",
        (true, false) => "avx2+fma",
        _ => {
            if cfg!(nqm_x86) {
                "sse2"
            } else {
                "portable"
            }
        }
    }
}

