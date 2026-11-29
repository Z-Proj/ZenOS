#[cfg_attr(not(feature = "embed"), allow(dead_code))]
#[repr(C, align(64))]
struct Aligned<B: ?Sized> {
    bytes: B,
}

#[cfg(feature = "embed")]
static MODEL: &Aligned<[u8]> = &Aligned {
    bytes: *include_bytes!(env!("NQM_EMBED_PATH")),
};

pub const AVAILABLE: bool = cfg!(feature = "embed");

pub fn bytes() -> Option<&'static [u8]> {
    #[cfg(feature = "embed")]
    {
        Some(&MODEL.bytes)
    }
    #[cfg(not(feature = "embed"))]
    {
        None
    }
}
