use std::env;
use std::fs::{self, File};
use std::io::Read;
use std::path::PathBuf;
use std::process::exit;

const MAGIC: u32 = 0x314D_514E;
const HEADER_BYTES: usize = 512;

fn fail(msg: &str) -> ! {
    eprintln!("\nerror: nqm build: {msg}\n");
    exit(1)
}

fn word(h: &[u8], i: usize) -> u32 {
    u32::from_le_bytes([h[i * 4], h[i * 4 + 1], h[i * 4 + 2], h[i * 4 + 3]])
}

fn main() {
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-env-changed=NQM_EMBED");
    println!("cargo:rerun-if-env-changed=CARGO_ENCODED_RUSTFLAGS");
    println!("cargo:rustc-check-cfg=cfg(nqm_threads)");
    println!("cargo:rustc-check-cfg=cfg(zenos)");
    println!("cargo:rustc-check-cfg=cfg(nqm_x86)");

    // SIMD kernels need real SSE2 registers. Soft-float / no-SSE targets (x86_64-unknown-none) cannot even
    // legalize 128-bit vectors, so there everything falls back to portable scalar code.
    let arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap_or_default();
    let feats = env::var("CARGO_CFG_TARGET_FEATURE").unwrap_or_default();
    if arch == "x86_64" && feats.split(',').any(|f| f == "sse2") {
        println!("cargo:rustc-cfg=nqm_x86");
    }
    if arch == "x86_64" && !feats.split(',').any(|f| f == "sse2") {
        println!(
            "cargo:warning=target has no SSE2 (soft-float): f32 math will be emulated in software and be ~100x slower. \
             Build for a hardware-float target such as x86_64-unknown-linux-gnu with --cfg zenos instead."
        );
    }

    // ZenOS is selected with a custom cfg, e.g. in .cargo/config.toml:  rustflags = ["--cfg", "zenos"]
    // (a target JSON with os = "zenos" works as well).
    let os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    let flags = env::var("CARGO_ENCODED_RUSTFLAGS").unwrap_or_default();
    let parts: Vec<&str> = flags.split('\x1f').collect();
    let cfg_zenos = parts.windows(2).any(|w| w[0] == "--cfg" && w[1] == "zenos") || parts.contains(&"--cfg=zenos");
    let zenos = os == "zenos" || cfg_zenos;

    // Worker threads: Linux with `threads` (default), ZenOS only with `zenos-threads`.
    let threads = env::var_os("CARGO_FEATURE_THREADS").is_some();
    let zen_threads = env::var_os("CARGO_FEATURE_ZENOS_THREADS").is_some();
    if threads && ((os == "linux" && !zenos) || (zenos && zen_threads)) {
        println!("cargo:rustc-cfg=nqm_threads");
    }

    if env::var_os("CARGO_FEATURE_EMBED").is_none() {
        return;
    }

    let given = match env::var_os("NQM_EMBED") {
        Some(p) if !p.is_empty() => PathBuf::from(p),
        _ => fail(
            "feature `embed` needs a model: set NQM_EMBED to the path of a .nqm file, e.g.\n  \
             NQM_EMBED=./qwen1.5b.nqm cargo build --release --features embed",
        ),
    };
    let path = fs::canonicalize(&given)
        .unwrap_or_else(|e| fail(&format!("cannot open NQM_EMBED={}: {e}", given.display())));

    let mut head = [0u8; HEADER_BYTES];
    let mut f = File::open(&path).unwrap_or_else(|e| fail(&format!("{}: {e}", path.display())));
    if f.read_exact(&mut head).is_err() {
        fail(&format!("{} is too small to be an .nqm file", path.display()));
    }
    if word(&head, 0) != MAGIC {
        fail(&format!("{} is not an .nqm file (bad magic)", path.display()));
    }
    if word(&head, 1) != 1 {
        fail(&format!(
            "{}: unsupported .nqm version {}",
            path.display(),
            word(&head, 1)
        ));
    }
    let declared = word(&head, 42) as u64 | ((word(&head, 43) as u64) << 32);
    let actual = fs::metadata(&path).map(|m| m.len()).unwrap_or(0);
    if declared != actual {
        fail(&format!(
            "{} is truncated or corrupt: header says {declared} bytes, file has {actual}",
            path.display()
        ));
    }
    if actual >= 1 << 31 {
        println!(
            "cargo:warning=model is {:.2} GiB; images over 2 GiB may need RUSTFLAGS=\"-C code-model=large\" on x86-64",
            actual as f64 / (1u64 << 30) as f64
        );
    }

    println!("cargo:rerun-if-changed={}", path.display());
    println!("cargo:rustc-env=NQM_EMBED_PATH={}", path.display());
}
