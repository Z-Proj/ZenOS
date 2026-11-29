//! Tiny fork-join thread pool: `run(total, align, grain, f)` splits `0..total` into contiguous ranges and
//! calls `f(thread_id, start, end)` on every participating thread (the caller is thread 0).
//!
//! * Workers spin briefly on a generation word (a token needs ~150 fork-joins, so futex wake-ups would cost more
//!   than the work), then hand the CPU back with `sched_yield`, and finally sleep when the process is idle.
//!   A pure spin barrier collapses 10-40x as soon as one thread is descheduled; yielding avoids that.
//! * The generation word packs `round << 8 | threads_this_round`, so a worker decides from one consistent read.
//!   Workers beyond the round's thread count do nothing, are never waited for, and fall asleep.
//! * [`Tuner`] picks the number of *active* threads at run time from measured ms/token, so competing load or
//!   hyper-threads cost a few tokens of probing instead of the whole run.
//!
//! Without the `nqm_threads` cfg everything runs on the calling thread and no pthread symbols are linked.

use core::sync::atomic::{AtomicUsize, Ordering::*};

pub const MAX_THREADS: usize = 64;

/// A raw pointer that may be shared with the worker closures. Access it through `get()` so closures capture
/// the whole wrapper (not the bare pointer field).
pub struct SP<T>(pub *mut T);
impl<T> SP<T> {
    #[inline(always)]
    pub fn get(&self) -> *mut T {
        self.0
    }
}
unsafe impl<T> Sync for SP<T> {}
unsafe impl<T> Send for SP<T> {}
impl<T> Clone for SP<T> {
    fn clone(&self) -> Self {
        SP(self.0)
    }
}
impl<T> Copy for SP<T> {}

#[repr(align(128))]
#[cfg_attr(not(nqm_threads), allow(dead_code))]
struct Line(AtomicUsize);

#[cfg_attr(not(nqm_threads), allow(dead_code))]
static GEN: Line = Line(AtomicUsize::new(0));
#[cfg_attr(not(nqm_threads), allow(dead_code))]
static DONE: Line = Line(AtomicUsize::new(0));
/// Threads in the pool (including the caller).
static NT: AtomicUsize = AtomicUsize::new(1);
/// Threads currently allowed to take part (<= NT), chosen by the tuner or `set_active`.
static ACTIVE: AtomicUsize = AtomicUsize::new(1);
#[cfg_attr(not(nqm_threads), allow(dead_code))]
static TOTAL: AtomicUsize = AtomicUsize::new(0);
#[cfg_attr(not(nqm_threads), allow(dead_code))]
static ALIGN: AtomicUsize = AtomicUsize::new(1);
#[cfg_attr(not(nqm_threads), allow(dead_code))]
static JOB0: AtomicUsize = AtomicUsize::new(0);
#[cfg_attr(not(nqm_threads), allow(dead_code))]
static JOB1: AtomicUsize = AtomicUsize::new(0);

/// Number of threads the pool has (including the caller). 1 until `init` succeeds.
#[inline]
pub fn threads() -> usize {
    NT.load(Relaxed)
}

/// Number of threads currently taking part in parallel sections.
#[inline]
pub fn active() -> usize {
    ACTIVE.load(Relaxed)
}

/// Limit the threads that take part (clamped to `1..=threads()`).
pub fn set_active(n: usize) {
    ACTIVE.store(n.clamp(1, threads()), Relaxed);
}

/// Default thread count: physical cores the process may use (SMT siblings add nothing for memory-bound matvecs and
/// hurt a barrier-synchronised pool), capped at 8 where memory bandwidth saturates anyway. `-j N` overrides.
pub fn default_threads() -> usize {
    crate::sys::physical_cores().clamp(1, 8)
}

#[inline]
#[cfg_attr(not(nqm_threads), allow(dead_code))]
fn range(tid: usize, want: usize, total: usize, align: usize) -> (usize, usize) {
    let per = (total + want - 1) / want;
    let chunk = (per + align - 1) / align * align;
    ((tid * chunk).min(total), ((tid + 1) * chunk).min(total))
}

#[cfg(nqm_threads)]
mod imp {
    use super::*;
    use core::ffi::{c_int, c_void};

    #[repr(C)]
    struct Timespec {
        sec: i64,
        nsec: i64,
    }

    #[cfg_attr(all(target_os = "linux", target_env = "gnu"), link(name = "pthread"))]
    extern "C" {
        fn pthread_create(
            t: *mut usize,
            attr: *const c_void,
            f: extern "C" fn(*mut c_void) -> *mut c_void,
            arg: *mut c_void,
        ) -> c_int;
        fn sched_yield() -> c_int;
        fn nanosleep(req: *const Timespec, rem: *mut Timespec) -> c_int;
    }

    const SPIN: u32 = 1_000;
    const YIELDS: u32 = 200_000;

    extern "C" fn worker(arg: *mut c_void) -> *mut c_void {
        let tid = arg as usize;
        let mut seen = 0usize;
        let mut idle = 0u32;
        loop {
            let g = GEN.0.load(Acquire);
            if g != seen {
                seen = g;
                let want = g & 0xff;
                if tid < want {
                    idle = 0;
                    let raw = [JOB0.load(Relaxed), JOB1.load(Relaxed)];
                    let job: *const (dyn Fn(usize, usize, usize) + Sync) = unsafe {
                        core::mem::transmute::<[usize; 2], *const (dyn Fn(usize, usize, usize) + Sync)>(raw)
                    };
                    let (s, e) = range(tid, want, TOTAL.load(Relaxed), ALIGN.load(Relaxed));
                    if s < e {
                        unsafe { (*job)(tid, s, e) };
                    }
                    DONE.0.fetch_add(1, Release);
                    continue;
                }
                // not part of this round: do not reset the back-off, so unused workers end up sleeping
            }
            idle = idle.saturating_add(1);
            if idle < SPIN {
                core::hint::spin_loop();
            } else if idle < SPIN + YIELDS {
                unsafe { sched_yield() };
            } else {
                let ts = Timespec { sec: 0, nsec: 100_000 };
                unsafe { nanosleep(&ts, core::ptr::null_mut()) };
            }
        }
    }

    pub fn init(n: usize) -> usize {
        if NT.load(Relaxed) > 1 || n <= 1 {
            return NT.load(Relaxed);
        }
        let n = n.min(MAX_THREADS);
        let mut made = 0;
        for tid in 1..n {
            let mut t = 0usize;
            let r = unsafe { pthread_create(&mut t, core::ptr::null(), worker, tid as *mut c_void) };
            if r != 0 {
                break;
            }
            made += 1;
        }
        NT.store(made + 1, Release);
        ACTIVE.store(made + 1, Release);
        made + 1
    }

    pub fn dispatch(total: usize, align: usize, want: usize, f: &(dyn Fn(usize, usize, usize) + Sync)) {
        let raw: [usize; 2] = unsafe {
            core::mem::transmute::<*const (dyn Fn(usize, usize, usize) + Sync + '_), [usize; 2]>(f as *const _)
        };
        JOB0.store(raw[0], Relaxed);
        JOB1.store(raw[1], Relaxed);
        TOTAL.store(total, Relaxed);
        ALIGN.store(align, Relaxed);
        DONE.0.store(0, Relaxed);
        let round = (GEN.0.load(Relaxed) >> 8).wrapping_add(1);
        GEN.0.store((round << 8) | want, Release);
        let (s, e) = range(0, want, total, align);
        if s < e {
            f(0, s, e);
        }
        let mut n = 0u32;
        while DONE.0.load(Acquire) < want - 1 {
            n += 1;
            if n < SPIN {
                core::hint::spin_loop();
            } else {
                unsafe { sched_yield() };
            }
        }
    }
}

#[cfg(not(nqm_threads))]
mod imp {
    pub fn init(_n: usize) -> usize {
        1
    }
    pub fn dispatch(total: usize, _align: usize, _want: usize, f: &(dyn Fn(usize, usize, usize) + Sync)) {
        f(0, 0, total);
    }
}

/// Start the pool with `n` threads in total (idempotent; later calls keep the first result). Returns the
/// thread count actually in use: 1 if threads are unavailable in this build or could not be created.
pub fn init(n: usize) -> usize {
    imp::init(n)
}

/// Run `f(tid, start, end)` over `0..total`. Ranges are multiples of `align` (except the tail); at most
/// `total / grain` threads take part so tiny jobs stay on the caller. Not re-entrant, not callable concurrently.
pub fn run<F: Fn(usize, usize, usize) + Sync>(total: usize, align: usize, grain: usize, f: F) {
    let nt = ACTIVE.load(Relaxed);
    let want = (total / grain.max(1)).clamp(1, nt);
    if want <= 1 {
        f(0, 0, total);
        return;
    }
    imp::dispatch(total, align.max(1), want, &f);
}

// ----------------------------------------------------------------------------------------------------------
// Thread-count tuner
// ----------------------------------------------------------------------------------------------------------

/// Hill-climbs the number of active threads from measured per-token time. Windows of a few tokens are timed;
/// every so often a different thread count is tried for one window (halving or growing it) and kept only if it is
/// clearly faster. Probing backs off exponentially while nothing changes, and a sudden slowdown (other processes
/// grabbing the cores) triggers an immediate downward search.
pub struct Tuner {
    enabled: bool,
    max: usize,
    home: usize,
    probing: bool,
    down: bool,
    since: u32,
    every: u32,
    ema: [u64; MAX_THREADS + 1],
    acc: u64,
    n: u32,
    t0: u64,
}

const WINDOW: u32 = 6;
/// A window also ends after this much time, so a terrible setting costs ~0.1 s, not several seconds.
const WINDOW_NS: u64 = 120_000_000;
const EVERY_MIN: u32 = 4;
const EVERY_MAX: u32 = 256;

impl Tuner {
    pub fn new() -> Tuner {
        let max = threads();
        let enabled = max > 1 && crate::sys::now_ns() != 0;
        set_active(max);
        Tuner {
            enabled,
            max,
            home: max,
            probing: false,
            down: true,
            since: 0,
            every: EVERY_MIN,
            ema: [0; MAX_THREADS + 1],
            acc: 0,
            n: 0,
            t0: 0,
        }
    }

    /// Call before a decoded token.
    #[inline]
    pub fn start(&mut self) {
        if self.enabled {
            self.t0 = crate::sys::now_ns();
        }
    }

    /// Call after a decoded token.
    #[inline]
    pub fn stop(&mut self) {
        if !self.enabled {
            return;
        }
        self.acc += crate::sys::now_ns().saturating_sub(self.t0);
        self.n += 1;
        if self.n >= WINDOW || self.acc >= WINDOW_NS {
            let avg = self.acc / self.n as u64;
            self.acc = 0;
            self.n = 0;
            let cur = active();
            self.window(cur, avg);
        }
    }

    /// Feed one finished window (`avg` ns per token measured with `cur` active threads); applies the next choice.
    pub fn window(&mut self, cur: usize, avg: u64) {
        if self.probing {
            self.probing = false;
            self.ema[cur] = avg;
            if avg * 20 < self.ema[self.home] * 19 {
                // clearly better: adopt it and keep going the same way right away
                self.home = cur;
                self.every = 1;
            } else {
                self.down = !self.down;
                self.every = (self.every * 2).clamp(EVERY_MIN, EVERY_MAX);
            }
            self.since = 0;
            set_active(self.home);
            return;
        }
        let h = self.home;
        if self.ema[h] != 0 && avg * 4 > self.ema[h] * 5 {
            // sudden slowdown of the current choice: forget old estimates and search downwards now
            self.ema = [0; MAX_THREADS + 1];
            self.ema[h] = avg;
            self.down = true;
            self.every = 1;
            self.since = 0;
        } else {
            self.ema[h] = if self.ema[h] == 0 { avg } else { (self.ema[h] * 2 + avg) / 3 };
        }
        self.since += 1;
        if self.since < self.every {
            return;
        }
        let cand = |down: bool| {
            if down {
                (h / 2).max(1)
            } else {
                (h + (h + 1) / 2).min(self.max)
            }
        };
        let mut c = cand(self.down);
        if c == h {
            self.down = !self.down;
            c = cand(self.down);
        }
        self.since = 0;
        if c == h {
            return;
        }
        self.probing = true;
        set_active(c);
    }

    /// The thread count the tuner currently prefers.
    pub fn home(&self) -> usize {
        self.home
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn converge(max: usize, cost: impl Fn(usize) -> u64, steps: usize) -> usize {
        NT.store(max, Relaxed);
        let mut t = Tuner {
            enabled: true,
            max,
            home: max,
            probing: false,
            down: true,
            since: 0,
            every: EVERY_MIN,
            ema: [0; MAX_THREADS + 1],
            acc: 0,
            n: 0,
            t0: 0,
        };
        set_active(max);
        for _ in 0..steps {
            let c = active();
            t.window(c, cost(c));
        }
        t.home()
    }

    #[test]
    fn tuner_keeps_full_threads_when_scaling_is_good() {
        // time shrinks with more threads, down to a floor
        let h = converge(8, |n| 1_000_000 / n as u64 + 100_000, 200);
        assert!(h >= 6, "home {h}");
    }

    #[test]
    fn tuner_falls_back_to_one_thread_under_contention() {
        // any parallelism is awful (descheduled workers), single thread is fine
        let h = converge(12, |n| if n == 1 { 90_000 } else { 600_000 + 20_000 * n as u64 }, 200);
        assert_eq!(h, 1);
    }

    #[test]
    fn tuner_finds_a_middle_value() {
        // best at 4 threads, worse beyond (SMT / bandwidth saturation)
        let h = converge(12, |n| if n <= 4 { 400_000 / n as u64 } else { 100_000 + 30_000 * (n as u64 - 4) }, 300);
        assert!((3..=6).contains(&h), "home {h}");
    }
}
