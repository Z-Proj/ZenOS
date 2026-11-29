use alloc::alloc::{alloc, dealloc, Layout};

pub const ALIGN: usize = 64;

/// A 64-byte aligned, read-mostly byte buffer: either heap memory (filled by `read`) or, on Linux, a private
/// read-only file mapping (page aligned, no copy, shared with the page cache).
pub struct AlignedBuf {
    ptr: *mut u8,
    len: usize,
    mapped: bool,
}

#[cfg(all(target_os = "linux", not(zenos)))]
extern "C" {
    fn munmap(addr: *mut u8, len: usize) -> i32;
}

impl AlignedBuf {
    pub fn new(len: usize) -> Option<Self> {
        let layout = Layout::from_size_align(len.max(1), ALIGN).ok()?;

        let ptr = unsafe { alloc(layout) };
        if ptr.is_null() {
            return None;
        }

        unsafe { core::ptr::write_bytes(ptr, 0, len) };
        Some(Self { ptr, len, mapped: false })
    }

    /// Like `new` but without zero-filling: for buffers that are completely overwritten right away (file loads).
    /// Skips a full pass over the memory, which matters on systems that fault pages in lazily.
    pub fn new_uninit(len: usize) -> Option<Self> {
        let layout = Layout::from_size_align(len.max(1), ALIGN).ok()?;
        let ptr = unsafe { alloc(layout) };
        if ptr.is_null() {
            return None;
        }
        Some(Self { ptr, len, mapped: false })
    }

    /// Wrap a mapping obtained from `mmap` (Linux only); it is unmapped on drop.
    #[cfg(all(target_os = "linux", not(zenos)))]
    pub(crate) unsafe fn from_mapping(ptr: *mut u8, len: usize) -> Self {
        Self { ptr, len, mapped: true }
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn as_slice(&self) -> &[u8] {
        unsafe { core::slice::from_raw_parts(self.ptr, self.len) }
    }

    pub fn as_mut_slice(&mut self) -> &mut [u8] {
        assert!(!self.mapped, "file mappings are read-only");
        unsafe { core::slice::from_raw_parts_mut(self.ptr, self.len) }
    }
}

impl Drop for AlignedBuf {
    fn drop(&mut self) {
        if self.mapped {
            #[cfg(all(target_os = "linux", not(zenos)))]
            unsafe {
                munmap(self.ptr, self.len)
            };
            return;
        }
        let layout = Layout::from_size_align(self.len.max(1), ALIGN).unwrap();

        unsafe { dealloc(self.ptr, layout) };
    }
}
