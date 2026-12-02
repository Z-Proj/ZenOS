#!/usr/bin/env python3
"""
Synthetic model generator for NqM: random weights + a real (tiny) byte-level BPE tokenizer.

It is meant for benchmarking, kernel/regression testing and bring-up on new targets (ZenOS...) when no real
model is at hand. The weights are random, so the text it produces is gibberish, but every code path (tokenizer,
chat template, GQA, biases, q/k-norm, RoPE scaling, q8/q4 kernels, KV cache) runs exactly like a real model.

  # a .nqm directly (Qwen2.5-0.5B shaped, q8):
  python3 tools/gen_synthetic.py --nqm synth.nqm

  # a Hugging Face style directory (config.json, tokenizer.json, model.safetensors) to feed tools/convert.py:
  python3 tools/gen_synthetic.py --hf ./synth-hf --preset tiny
  python3 tools/convert.py ./synth-hf synth.nqm --quant q8

  # both from the very same tensors:
  python3 tools/gen_synthetic.py --hf ./synth-hf --nqm synth.nqm --quant q4 --arch llama

Presets: tiny (a few MB, instant), small (~25M params), qwen0.5b (Qwen2.5-0.5B shape), qwen1.5b (Qwen2.5-1.5B shape).
Architectures: qwen2 (qkv bias, ChatML), qwen3 (q/k norm, ChatML), llama (llama3 chat template, rope scaling).
Requires numpy.
"""
import argparse, json, os, re, struct, sys
import numpy as np

PRESETS = {
    #            dim  hidden layers heads kv  hd   vocab   maxseq
    "tiny":     (64,  192,   2,     4,    2,  16,  1024,   512),
    "small":    (384, 1024,  8,     6,    2,  64,  32000,  2048),
    "qwen0.5b": (896, 4864,  24,    14,   2,  64,  151936, 4096),
    "qwen1.5b": (1536, 8960, 28,    12,   2,  128, 151936, 4096),
}

CORPUS = """
The quick brown fox jumps over the lazy dog. NqM runs small language models on the CPU, with nothing but libc
and libm underneath. def fib(n): return n if n < 2 else fib(n - 1) + fib(n - 2)
#include <stdio.h>
int main(void) { printf("Hello, world!\\n"); return 0; }
Biryani is a mixed rice dish made with spices, rice and meat or vegetables. Kerala has backwaters, coconut trees,
and very good food. An operating system manages hardware and provides services for programs: scheduling, memory
management, file systems, drivers and system calls. It is 2026 and it works: 1234567890.
for i in range(10): print(i, i * i, "squares are fun")  # a comment
fn main() { let v: Vec<u32> = (0..10).collect(); println!("{:?}", v); }
User: what is the capital of France? Assistant: The capital of France is Paris. Thanks! You're welcome, don't mention it.
"""


# ------------------------------------------------------------------------------------------------ tokenizer

def bytes_to_unicode():
    bs = list(range(ord("!"), ord("~") + 1)) + list(range(0xA1, 0xAD)) + list(range(0xAE, 0x100))
    cs = bs[:]
    n = 0
    for b in range(256):
        if b not in bs:
            bs.append(b)
            cs.append(256 + n)
            n += 1
    return {b: chr(c) for b, c in zip(bs, cs)}


def train_bpe(text, n_merges):
    """Tiny byte-level BPE trainer. Returns merges as [(left_bytes, right_bytes)] in rank order."""
    words = {}
    for w in re.findall(r" ?\w+| ?[^\w\s]+|\s+", text):
        key = tuple(bytes([b]) for b in w.encode("utf-8"))
        words[key] = words.get(key, 0) + 1
    merges = []
    for _ in range(n_merges):
        pairs = {}
        for w, c in words.items():
            for a, b in zip(w, w[1:]):
                pairs[(a, b)] = pairs.get((a, b), 0) + c
        if not pairs:
            break
        best = max(pairs.items(), key=lambda kv: (kv[1], kv[0]))[0]
        merges.append(best)
        new = {}
        for w, c in words.items():
            out, i = [], 0
            while i < len(w):
                if i + 1 < len(w) and (w[i], w[i + 1]) == best:
                    out.append(w[i] + w[i + 1])
                    i += 2
                else:
                    out.append(w[i])
                    i += 1
            new[tuple(out)] = new.get(tuple(out), 0) + c
        words = new
    return merges


class Tok:
    def __init__(self, arch, vocab_size):
        self.arch = arch
        if arch == "llama":
            self.specials = ["<|begin_of_text|>", "<|end_of_text|>", "<|start_header_id|>", "<|end_header_id|>", "<|eot_id|>"]
        else:
            self.specials = ["<|endoftext|>", "<|im_start|>", "<|im_end|>"]
        n_merges = max(0, min(vocab_size - 256 - len(self.specials) - 8, 600))
        merges = train_bpe(CORPUS * 3, n_merges)
        self.tokens = [bytes([b]) for b in range(256)]
        self.merges = []
        index = {t: i for i, t in enumerate(self.tokens)}
        for a, b in merges:
            if a + b in index:
                continue
            index[a + b] = len(self.tokens)
            self.merges.append((index[a], index[b], len(self.tokens)))
            self.tokens.append(a + b)
        self.special_ids = {}
        for s in self.specials:
            self.special_ids[s] = len(self.tokens)
            self.tokens.append(s.encode())
        # unused filler tokens up to the model's vocab size (unique, never produced by merges)
        i = 0
        while len(self.tokens) < vocab_size:
            self.tokens.append(b"\xff" + bytes([(i >> 16) & 255, (i >> 8) & 255, i & 255]))
            i += 1
        self.vocab = len(self.tokens)

    def hf_json(self):
        b2u = bytes_to_unicode()
        enc = lambda bs: "".join(b2u[x] for x in bs)
        vocab = {}
        for i, t in enumerate(self.tokens):
            if t.decode("latin-1") in self.specials or i >= 256 + len(self.merges) + len(self.specials):
                if i >= 256 + len(self.merges) + len(self.specials):
                    vocab[f"<|unused_{i}|>"] = i
                else:
                    vocab[t.decode()] = i
            else:
                vocab[enc(t)] = i
        merges = [f"{enc(self.tokens[a])} {enc(self.tokens[b])}" for a, b, _ in self.merges]
        added = [
            {"id": i, "content": s, "single_word": False, "lstrip": False, "rstrip": False, "normalized": False, "special": True}
            for s, i in self.special_ids.items()
        ]
        return {
            "version": "1.0",
            "added_tokens": added,
            "normalizer": None,
            "pre_tokenizer": {"type": "ByteLevel", "add_prefix_space": False, "trim_offsets": False, "use_regex": True},
            "post_processor": None,
            "decoder": {"type": "ByteLevel", "add_prefix_space": False, "trim_offsets": False, "use_regex": True},
            "model": {"type": "BPE", "dropout": None, "unk_token": None, "byte_fallback": False, "vocab": vocab, "merges": merges},
        }


# ------------------------------------------------------------------------------------------------ weights

class Shape:
    def __init__(self, a):
        p = PRESETS[a.preset]
        d = dict(zip(("dim", "hidden", "layers", "heads", "kv", "hd", "vocab", "maxseq"), p))
        for k in d:
            v = getattr(a, k, None)
            if v:
                d[k] = v
        self.__dict__.update(d)
        self.arch = a.arch
        self.bias = a.arch == "qwen2"
        self.qknorm = a.arch == "qwen3"
        self.tied = not a.untied
        self.qd = self.heads * self.hd
        self.kd = self.kv * self.hd


def tensors(sh, seed):
    """Yield (hf_name, ndarray float32) in the order NqM needs them."""
    rng = np.random.default_rng(seed)
    g = lambda *s, std=0.02: (rng.standard_normal(s, dtype=np.float32) * std)
    yield "model.embed_tokens.weight", g(sh.vocab, sh.dim)
    for l in range(sh.layers):
        p = f"model.layers.{l}."
        yield p + "input_layernorm.weight", np.ones(sh.dim, np.float32)
        yield p + "self_attn.q_proj.weight", g(sh.qd, sh.dim)
        yield p + "self_attn.k_proj.weight", g(sh.kd, sh.dim)
        yield p + "self_attn.v_proj.weight", g(sh.kd, sh.dim)
        yield p + "self_attn.o_proj.weight", g(sh.dim, sh.qd)
        if sh.bias:
            yield p + "self_attn.q_proj.bias", g(sh.qd)
            yield p + "self_attn.k_proj.bias", g(sh.kd)
            yield p + "self_attn.v_proj.bias", g(sh.kd)
        if sh.qknorm:
            yield p + "self_attn.q_norm.weight", np.ones(sh.hd, np.float32)
            yield p + "self_attn.k_norm.weight", np.ones(sh.hd, np.float32)
        yield p + "post_attention_layernorm.weight", np.ones(sh.dim, np.float32)
        yield p + "mlp.gate_proj.weight", g(sh.hidden, sh.dim)
        yield p + "mlp.up_proj.weight", g(sh.hidden, sh.dim)
        yield p + "mlp.down_proj.weight", g(sh.dim, sh.hidden)
    yield "model.norm.weight", np.ones(sh.dim, np.float32)
    if not sh.tied:
        yield "lm_head.weight", g(sh.vocab, sh.dim)


def quantize(w, qt, gs):
    """Row-major absmax group quantization. Returns (data bytes, scales float32)."""
    rows, cols = w.shape
    wg = w.reshape(rows, cols // gs, gs)
    amax = np.abs(wg).max(axis=2)
    if qt == "q8":
        s = np.where(amax > 0, amax / 127.0, 1.0).astype(np.float32)
        q = np.clip(np.rint(wg / s[:, :, None]), -127, 127).astype(np.int8).reshape(rows, cols)
        return q.tobytes(), s
    s = np.where(amax > 0, amax / 7.0, 1.0).astype(np.float32)
    q = (np.clip(np.rint(wg / s[:, :, None]), -8, 7).astype(np.int16) + 8).astype(np.uint8).reshape(rows, cols)
    packed = (q[:, 0::2] | (q[:, 1::2] << 4)).astype(np.uint8)
    return packed.tobytes(), s


# ------------------------------------------------------------------------------------------------ writers

def write_hf(sh, tok, a, path):
    os.makedirs(path, exist_ok=True)
    cfg = {
        "architectures": ["Qwen2ForCausalLM" if sh.arch == "qwen2" else "Qwen3ForCausalLM" if sh.arch == "qwen3" else "LlamaForCausalLM"],
        "model_type": {"qwen2": "qwen2", "qwen3": "qwen3", "llama": "llama"}[sh.arch],
        "hidden_size": sh.dim, "intermediate_size": sh.hidden, "num_hidden_layers": sh.layers,
        "num_attention_heads": sh.heads, "num_key_value_heads": sh.kv, "head_dim": sh.hd,
        "vocab_size": sh.vocab, "max_position_embeddings": sh.maxseq, "rms_norm_eps": 1e-6,
        "rope_theta": 500000.0 if sh.arch == "llama" else 1000000.0, "tie_word_embeddings": sh.tied,
        "hidden_act": "silu", "torch_dtype": "bfloat16",
        "bos_token_id": tok.special_ids.get("<|begin_of_text|>", tok.special_ids.get("<|endoftext|>")),
        "eos_token_id": tok.special_ids.get("<|eot_id|>", tok.special_ids.get("<|im_end|>")),
    }
    if sh.arch == "qwen2":
        cfg["attention_bias"] = True
    if sh.arch == "llama" and a.rope_scaling:
        cfg["rope_scaling"] = {"rope_type": "llama3", "factor": 32.0, "low_freq_factor": 1.0,
                               "high_freq_factor": 4.0, "original_max_position_embeddings": 8192}
        cfg["max_position_embeddings"] = max(sh.maxseq, 8192 * 2)
    json.dump(cfg, open(os.path.join(path, "config.json"), "w"), indent=2)
    json.dump(tok.hf_json(), open(os.path.join(path, "tokenizer.json"), "w"), ensure_ascii=False)
    tc = {"model_max_length": sh.maxseq, "tokenizer_class": "PreTrainedTokenizerFast"}
    if sh.arch == "llama":
        tc.update(bos_token="<|begin_of_text|>", eos_token="<|eot_id|>")
    else:
        tc.update(eos_token="<|im_end|>", pad_token="<|endoftext|>")
    json.dump(tc, open(os.path.join(path, "tokenizer_config.json"), "w"), indent=2)

    # safetensors, streamed: header first (needs sizes), then the tensors again from the same seed
    dt = {"f32": ("F32", 4), "bf16": ("BF16", 2), "f16": ("F16", 2)}[a.dtype]
    header, off = {}, 0
    for name, arr in tensors(sh, a.seed):
        n = arr.size * dt[1]
        header[name] = {"dtype": dt[0], "shape": list(arr.shape), "data_offsets": [off, off + n]}
        off += n
        del arr
    hj = json.dumps(header, separators=(",", ":")).encode()
    hj += b" " * ((-len(hj)) % 8)
    with open(os.path.join(path, "model.safetensors"), "wb") as f:
        f.write(struct.pack("<Q", len(hj)))
        f.write(hj)
        for name, arr in tensors(sh, a.seed):
            if a.dtype == "f32":
                f.write(arr.astype("<f4").tobytes())
            elif a.dtype == "f16":
                f.write(arr.astype("<f2").tobytes())
            else:
                f.write((arr.astype("<f4").view("<u4") >> 16).astype("<u2").tobytes())
    print(f"wrote HF-style dir {path} ({off / 1e6:.1f} MB of weights)")


def write_nqm(sh, tok, a, path):
    qt = a.quant
    gs_body = a.gs or (32 if qt == "q4" else 64)
    gs_embed = 64
    q_embed = "f32" if a.embed_f32 else "q8"
    for n, nm in ((sh.dim, "dim"), (sh.qd, "q_dim"), (sh.hidden, "hidden")):
        if qt != "f32" and n % gs_body:
            sys.exit(f"{nm}={n} is not a multiple of group size {gs_body}")
    if q_embed == "q8" and sh.dim % gs_embed:
        sys.exit(f"dim={sh.dim} is not a multiple of the embedding group size {gs_embed}; use --embed-f32")
    f2u = lambda x: struct.unpack("<I", struct.pack("<f", x))[0]
    H = [0] * 128
    H[0], H[1], H[2] = 0x314D514E, 1, 512
    H[3] = (1 if sh.tied else 0) | (2 if sh.bias else 0) | (4 if sh.qknorm else 0)
    H[4:12] = [sh.dim, sh.hidden, sh.layers, sh.heads, sh.kv, sh.hd, sh.vocab, sh.maxseq]
    H[12] = f2u(500000.0 if sh.arch == "llama" else 1000000.0)
    H[13] = f2u(1e-6)
    if sh.arch == "llama" and a.rope_scaling:
        H[14], H[15], H[16], H[17], H[18] = 1, f2u(32.0), f2u(1.0), f2u(4.0), 8192
    H[19] = {"f32": 0, "q8": 1, "q4": 2}[qt]
    H[20] = {"f32": 0, "q8": 1}[q_embed]
    H[21], H[22] = gs_body, gs_embed
    H[23] = 1 if sh.arch == "llama" else 2           # pretok: llama3 / qwen2
    H[24] = 1 if sh.arch == "llama" else 0           # ignore_merges (tiktoken style)
    H[25] = len(tok.merges)
    blob_bytes = sum(len(t) for t in tok.tokens)
    H[26] = blob_bytes
    sid = tok.special_ids
    if sh.arch == "llama":
        H[27] = sid["<|begin_of_text|>"]
        stops = [sid["<|eot_id|>"], sid["<|end_of_text|>"], -1, -1]
        H[32], tpl = 1, [sid["<|start_header_id|>"], sid["<|end_header_id|>"], sid["<|eot_id|>"], -1]
    else:
        H[27] = 0xFFFFFFFF
        stops = [sid["<|im_end|>"], sid["<|endoftext|>"], -1, -1]
        H[32], tpl = 2, [sid["<|im_start|>"], sid["<|im_end|>"], -1, -1]
    for i in range(4):
        H[28 + i] = stops[i] & 0xFFFFFFFF
        H[33 + i] = tpl[i] & 0xFFFFFFFF
    name = f"synthetic-{sh.arch}-{qt}".encode()[:31].ljust(32, b"\0")

    out = open(path, "wb")
    out.write(b"\0" * 512)
    pad = lambda: out.write(b"\0" * ((-out.tell()) % 64))
    off_tok = out.tell()
    out.write(np.array([len(t) for t in tok.tokens], "<u4").tobytes())
    out.write(b"".join(tok.tokens))
    out.write(b"\0" * ((-out.tell()) % 4))
    out.write(np.array(tok.merges, "<u4").tobytes() if tok.merges else b"")
    pad()
    off_w = out.tell()

    def emit_mat(w, kind, gs):
        if kind == "f32":
            out.write(np.ascontiguousarray(w, "<f4").tobytes()); pad()
            return
        rows = w.shape[0]
        step = max(1, (64 << 20) // (w.shape[1] * 4))
        datas, scs = [], []
        for r in range(0, rows, step):
            d, s = quantize(w[r:r + step], kind, gs)
            datas.append(d); scs.append(s)
        for d in datas:
            out.write(d)
        pad()
        out.write(np.concatenate(scs).astype("<f4").tobytes()); pad()

    for name_, w in tensors(sh, a.seed):
        if w.ndim == 1:
            out.write(w.astype("<f4").tobytes()); pad()
        elif name_ == "model.embed_tokens.weight" or name_ == "lm_head.weight":
            emit_mat(w, q_embed, gs_embed)
        else:
            emit_mat(w, qt, gs_body)
    size = out.tell()
    H[38], H[39], H[40], H[41] = off_tok & 0xFFFFFFFF, off_tok >> 32, off_w & 0xFFFFFFFF, off_w >> 32
    H[42], H[43] = size & 0xFFFFFFFF, size >> 32
    hb = bytearray(struct.pack("<128I", *H))
    hb[44 * 4:44 * 4 + 32] = name
    out.seek(0); out.write(bytes(hb)); out.close()
    print(f"wrote {path} ({size / 1e6:.1f} MB, {qt}, {sh.arch}, gs {gs_body}, {len(tok.merges)} merges)")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--nqm", help="write a .nqm file here")
    ap.add_argument("--hf", help="write a Hugging Face style directory here")
    ap.add_argument("--preset", default="qwen0.5b", choices=PRESETS)
    ap.add_argument("--arch", default="qwen2", choices=["qwen2", "qwen3", "llama"])
    ap.add_argument("--quant", default="q8", choices=["q8", "q4", "f32"])
    ap.add_argument("--gs", type=int, default=0, help="body group size (default 64 for q8, 32 for q4)")
    ap.add_argument("--dtype", default="bf16", choices=["bf16", "f16", "f32"], help="safetensors dtype (--hf)")
    ap.add_argument("--untied", action="store_true", help="separate lm_head instead of tied embeddings")
    ap.add_argument("--embed-f32", action="store_true", help=".nqm: keep embeddings in f32 instead of q8")
    ap.add_argument("--rope-scaling", action="store_true", help="llama arch: add llama3 rope scaling")
    ap.add_argument("--seed", type=int, default=1)
    for k in ("dim", "hidden", "layers", "heads", "kv", "hd", "vocab", "maxseq"):
        ap.add_argument("--" + k, type=int, default=0, help=f"override preset {k}")
    a = ap.parse_args()
    if not a.nqm and not a.hf:
        ap.error("give --nqm and/or --hf")
    sh = Shape(a)
    if sh.heads % sh.kv:
        ap.error("heads must be a multiple of kv")
    tok = Tok(a.arch, sh.vocab)
    if tok.vocab != sh.vocab:
        ap.error(f"vocab {sh.vocab} is too small for the tokenizer ({tok.vocab})")
    if a.hf:
        write_hf(sh, tok, a, a.hf)
    if a.nqm:
        write_nqm(sh, tok, a, a.nqm)


if __name__ == "__main__":
    main()
