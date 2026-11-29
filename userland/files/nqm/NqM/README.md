# NqM

Tiny LLM inference for stripped-down and bare environments, written in Rust.

NqM runs Llama- and Qwen-family models entirely on the CPU. The engine is `no_std` + `alloc`, depends only on a small slice of libc and libm, and can ship a model inside the executable itself, so the host needs nothing beyond a way to start the program and a terminal.

## Features

- **Freestanding**: `no_std` + `alloc`; no Rust standard library, no runtime.
- **Compact models**: custom `.nqm` format holding configuration, tokenizer and weights, with INT8, INT4 and F32 weights ([docs/FORMAT.md](docs/FORMAT.md)).
- **Self-contained binaries**: optionally embed a model at build time, with or without file-system access.
- **Fast**: int8 activations with integer dot products (AVX2 / SSE2, picked at run time), fused multi-threaded
  decode, batched prompt processing, libm-free `exp` ([Performance](#performance)).
- **Half-size KV cache**: f16 by default, with an f32 mode kept as a numerical reference.
- **Interactive chat**: model-specific chat templates, system prompts and in-session `/reset`.

## Supported models

| Family | Examples |
| --- | --- |
| Llama 3.x | `meta-llama/Llama-3.2-1B-Instruct` |
| SmolLM2 | `HuggingFaceTB/SmolLM2-1.7B-Instruct` |
| Qwen2 / Qwen2.5 | `Qwen/Qwen2.5-1.5B-Instruct` |
| Qwen2.5-Coder | `Qwen/Qwen2.5-Coder-1.5B-Instruct` |
| Qwen3 | |

Models around 1.5B parameters are the intended scope. Larger models work subject to CPU speed and available memory.

## Requirements

NqM needs a heap allocator, libm, and text input and output. Concretely, it links against:

| Library | Symbols |
| --- | --- |
| libc | `malloc`, `free`, `realloc`, `read`, `write`, `abort`, `clock_gettime` (timing and default seed) |
| libc (file builds only) | `open`, `lseek`, `close` (Linux also `mmap`, `munmap`) |
| libc (Linux, `threads` feature, on by default) | `pthread_create`, `sched_yield`, `nanosleep`, `sched_getaffinity` |
| libm | `sinf`, `cosf`, `powf` |

Builds with the `no-fs` feature do not need `open`, `lseek` or `close`. On every target other than Linux the
thread pool is compiled out unless you enable `zenos-threads`, so a default ZenOS build needs none of the thread
symbols. `--no-default-features` removes them on Linux too.

## Quick start

Download a Hugging Face model directory (`config.json`, `tokenizer.json`, `*.safetensors`). The examples use `Qwen/Qwen2.5-1.5B-Instruct`, which is not shipped with this repository.

```bash
cargo build --release
# optional, faster on the build machine (not portable):
# RUSTFLAGS="-C target-cpu=native" cargo build --release

python3 tools/convert.py ./Qwen2.5-1.5B-Instruct qwen1.5b.nqm --quant q8
python3 tools/convert.py ./Qwen2.5-1.5B-Instruct qwen1.5b-q4.nqm --quant q4
```

The converter requires `numpy`. Run it:

```bash
./target/release/nqm-run qwen1.5b.nqm --chat --system "You are a concise assistant."
./target/release/nqm-run qwen1.5b.nqm --ask "Write a C function that reverses a string" -t 0.2
./target/release/nqm-run qwen1.5b.nqm -p "def fib(n):" -n 120 -t 0   # raw completion
```

## Embedding a model in the executable

With the `embed` feature, the model is compiled into the binary as a read-only, 64-byte-aligned static. The engine reads the weights in place: there is no file to open and no load-time copy.

```bash
NQM_EMBED=./qwen1.5b.nqm cargo build --release --features embed
./target/release/nqm-run                       # starts an interactive chat with the embedded model
./target/release/nqm-run --ask "Hello" -t 0    # any normal option still works
```

The build script validates the file (magic, version, declared size) and fails with a clear message if `NQM_EMBED` is missing, wrong or truncated. The binary is rebuilt automatically when the model file changes.

| Feature | Behaviour |
| --- | --- |
| `embed` | Embedded model is the default. Passing a `MODEL.nqm` path still loads that file instead. With no action flag, the program starts `--chat`. |
| `no-fs` | Implies `embed`. File access is removed entirely; the binary only runs its embedded model and `--dump-logits` is unavailable. |

A `no-fs` executable needs the host to provide only process start-up, memory allocation, and reads and writes on stdin and stdout. This is the intended configuration for minimal operating systems and custom loaders.

Notes:

- The binary is as large as the model. Use a separate `--target-dir` per model if you build several.
- The weights are not duplicated in memory. On a hosted OS the pages are mapped from the executable and loaded on demand, so they can be evicted and re-read under memory pressure. A loader that copies the whole image to RAM uses that much memory, the same as reading the `.nqm` file at startup.
- Images over 2 GiB may require `RUSTFLAGS="-C code-model=large"` on x86-64. The build prints a warning when this applies.
- Cross-compiling works as usual with `--target`; the model format is little-endian only.

## Command-line reference

```
nqm-run [MODEL.nqm] [options]

  -p TEXT           raw completion of TEXT (BOS added if the model requests)
  --ask TEXT        one chat turn using the model's chat template, then exit
  --chat            interactive chat, one message per stdin line (/reset, /quit)
  --system TEXT     system prompt for chat modes
  -n N              maximum new tokens (default 256)
  -c N              context length (default min(model max, 2048))
  -t F              temperature, 0 = greedy (default 0.7)
  --topp F          nucleus sampling (default 0.9)
  --seed N          RNG seed (default: clock)
  --kv f16|f32      KV cache precision (default f16)
  -j N              threads (default: physical cores the process may use, max 8, on Linux; 1 elsewhere)
  --no-avx          disable the AVX2/FMA/F16C kernels (SSE2 kernels are used instead)
  --no-simd         disable all hand-written SIMD (portable Rust only)
  --exact           f32 activations in every matmul (the original numerics, 5-10x slower)
  --bench           memory bandwidth + prompt and generation speed, then exit

  --info            print model information and exit
  --encode TEXT     print the token ids of TEXT and exit
  --encode-stdin    like --encode; NUL-separated records on stdin
  --decode IDS      print the bytes of comma-separated token ids and exit
  --chat-ids TEXT   print the token ids of a first chat turn and exit
  --ids IDS         use comma-separated token ids as the prompt
  --dump-logits F   write f32 logits for every prompt position to file F
```

In chat mode, `/reset` clears the conversation and starts over (useful when the context fills up), and `/quit` exits.

## Performance

Decoding a token streams the whole weight image through the CPU once, so the limit is memory bandwidth. What NqM
does to get close to it:

- **int8 activations.** Each matmul input is quantized to int8 per 32 elements (q8) or per weight group (q4) and the
  dot products run as integer `maddubs`/`madd` (AVX2) or `madd` (SSE2) instead of int8 to f32 conversions. q4 weights
  are never expanded: nibbles are used unsigned and the "minus 8" is folded into one correction term.
- **Tiling.** Four weight rows per pass for decoding; up to 2 rows x 4 tokens per pass for prompts.
- **Batched prefill.** Prompts are fed 8 tokens at a time, so the weights are read once per 8 tokens.
- **Threads.** A tiny fork-join pool splits matmul rows (q/k/v fused, gate+up+SiLU fused) and attention heads. Workers
  spin briefly, then yield to the scheduler, so a busy machine does not stall the barrier. The default is the number of
  *physical* cores the process may use (capped at 8; SMT siblings add nothing for memory-bound work), `-j N` overrides.
  While generating, a small tuner times the tokens and adapts how many threads are active (it backs off probing when
  nothing changes and drops to fewer threads quickly if other processes start competing for the cores).
- **No libm in the hot path.** `exp` (softmax, SiLU) is a vectorized polynomial; the f16 KV cache uses F16C.
- **mmap on Linux.** The model file is mapped, not copied: start-up is instant and there is no second copy in RAM.

Kernels are chosen at run time with `cpuid` and `xgetbv` (AVX is only used when the OS has enabled YMM state), so one
binary runs everywhere: AVX2 + FMA (+ F16C), else SSE2, else portable Rust. `--info` / `--bench` print what was chosen.

The integer path changes logits slightly (about 1% relative RMS on random test models; ordinary text quality is
unaffected in practice). `--exact` runs the original f32-activation code, bit for bit.

Reference numbers (2 vCPU Xeon @ 2.1 GHz, Qwen2.5-0.5B-shaped synthetic model, generation, tok/s):

| | original | new, 1 thread | new, 2 threads | new, SSE2 only | new, portable only |
| --- | --- | --- | --- | --- | --- |
| q8 | 3.5 | 15.5 | 30 | 6.0 | 3.5 |
| q4 | 5.8 | 24 | 39 | 6.8 | 5.6 |

Prompt processing is 10-30x faster than before (about 110 tok/s q8, 180 tok/s q4 on the same machine).

### ZenOS

ZenOS is selected with a plain `zenos` cfg (no custom `target_os` needed): `RUSTFLAGS="--cfg=zenos --check-cfg=cfg(zenos) ..."`
(see `.cargo/config.toml.example` and the makefile snippet below). It turns off `mmap` / `sched_getaffinity` and the
thread pool, leaving only the libc symbols listed under Requirements. Add `--features zenos-threads` for threads.

**Use a hardware-float target.** `x86_64-unknown-none` is a soft-float target without SSE: all `f32` arithmetic is
emulated in software (this is what made NqM roughly 100x slower on ZenOS than on Linux) and 128-bit vectors cannot be
compiled at all. Build with the stable `x86_64-unknown-linux-gnu` target instead, keeping your own linker flags:

    TARGET = x86_64-unknown-linux-gnu
    RUSTFLAGS = --cfg=zenos --check-cfg=cfg(zenos) -C no-redzone=yes -C linker=ld.lld -C linker-flavor=ld.lld \
                -C relocation-model=pic -C link-arg=-pie ... (your usual mlibc sysroot / crt0 / -l:libc.so flags)

Nothing Linux-specific is linked: with `--cfg=zenos` the program imports only `malloc/free/realloc/calloc`,
`read/write/open/lseek/close`, `abort`, `clock_gettime`, `sinf/cosf/powf` and the compiler's `mem*` helpers.
`build.rs` prints a warning when it sees a target without SSE2, and the SIMD code is compiled out there (portable
soft-float fallback, slow but working).

Speed tiers on ZenOS, from `nqm-run --info` (`kernels:` line):

1. `avx2+fma+f16c` needs the kernel to enable AVX: `CR4.OSXSAVE`, `XCR0` = x87|SSE|AVX, and `xsave`/`xrstor` in the
   context switch. NqM only uses AVX when `cpuid` + `xgetbv` say the OS enabled it. Stock ZenOS used `fxsave` and never
   set OSXSAVE, so it reports `sse2`; the patch in `zenos-xsave-avx.patch` adds XSAVE/AVX (with `fxsave` fallback).
2. `sse2` is the baseline on every x86-64 CPU and needs nothing from the kernel beyond normal SSE state (already enabled).
3. `portable` is plain Rust (used only on soft-float targets or with `--no-simd`).

For threads, build with `--features zenos-threads` once mlibc provides `pthread_create` and `sched_yield`/`nanosleep`, then
pass `-j N`. Use `nqm-run --bench` to see memory bandwidth and token speed; a healthy VM reads 5-15 GB/s. If ZenOS
reports far less, suspect the kernel (uncached RAM mappings, 4 KiB demand faults, swapping) rather than the engine.

## Memory

Weight storage per parameter: q8 with group size 64 uses 1.0625 bytes, q4 with group size 32 uses 0.625 bytes. Embeddings are always q8 (or f32). For Qwen2.5-1.5B this gives roughly 1.6 GB (q8) and 1.1 GB (q4).

The KV cache holds `2 * layers * ctx * kv_heads * head_dim` elements, at 2 bytes each with `--kv f16` (default) or 4 bytes with `--kv f32`. For Qwen2.5-1.5B at a 2048-token context that is about 59 MB and 117 MB respectively.

The f16 cache changes logits slightly compared with f32 (observed differences of about 0.01 on logits of magnitude 15 in a synthetic test model). Use `--kv f32` when you need the reference numerics, for example with `--dump-logits`.

## Limitations

- Byte-level BPE tokenizers only (GPT-2, Llama 3, Qwen, SmolLM2). SentencePiece models (Llama 2, TinyLlama, Mistral) and Gemma/Phi are not supported; the converter rejects unknown tokenizers.
- No Unicode NFC normalisation. Non-NFC input may tokenize differently from Hugging Face while still decoding to the same text.
- No sliding-window attention, MoE or vision inputs. The only RoPE scaling supported is `llama3`.
- Prompt batches are 8 tokens (matrix x few vectors, not a full GEMM); the KV cache has a fixed size with no context shifting.
- SIMD kernels exist for x86-64 only; other architectures run the portable code.
- Little-endian targets only.

See [docs/PORTING.md](docs/PORTING.md) for porting to another OS and [docs/DEVLOG.md](docs/DEVLOG.md) for development notes.

## Development

```bash
cargo test --release --lib # tokenizer, f16, exp and int8 kernel tests
tools/selftest.sh          # end-to-end on synthetic models (tokenizer round trip, chat, all kernel tiers, threads)
python3 tools/gen_synthetic.py --nqm synth.nqm --preset qwen0.5b   # fake model for benchmarks, no download needed
python3 tools/gen_synthetic.py --hf ./synth-hf --preset tiny        # fake HF dir (config.json, tokenizer.json, safetensors)
python3 tools/gen_unicode.py src/unicode_tables.rs   # regenerate Unicode tables
```

## Roadmap

1. AVX-VNNI / AVX-512 VNNI and NEON `sdot` kernels
2. Larger prefill tiles (true GEMM)
3. Sliding context / context shifting
4. SentencePiece tokenizer (Llama 2 / TinyLlama / Mistral)

## License

<a href="https://opensource.org/license/mit">
  <img align="right" height="72" alt="MIT License" src="https://universoabierto.org/wp-content/uploads/2017/06/mit_license_logo_by_excaliburzero-d9ur2lg.png" />
</a>

NqM is licensed under the **MIT License**.

The full license text is available [here](https://opensource.org/license/mit) and is included in the [`LICENSE`](LICENSE) file in the repository.
