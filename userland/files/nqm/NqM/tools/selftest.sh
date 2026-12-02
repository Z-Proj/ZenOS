#!/usr/bin/env bash
# End-to-end self test using synthetic models (no downloads needed).
#   tools/selftest.sh [path/to/nqm-run]
# Checks, for qwen2 / qwen3 / llama style models in q8 and q4:
#   * tokenizer round trip (encode -> decode == input)
#   * chat template produces ids
#   * every kernel mode (default, --no-simd, -j 1, --kv f32) loads and generates
#   * fast int8-activation logits stay close to the --exact f32-activation reference
set -u
cd "$(dirname "$0")/.."
BIN=${1:-./target/release/nqm-run}
[ -x "$BIN" ] || { echo "build first: cargo build --release" >&2; exit 2; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
fail=0
ok() { echo "  ok   $*"; }
bad() { echo "  FAIL $*"; fail=1; }

for spec in "qwen2 q8" "qwen3 q4" "llama q4" "llama q8"; do
  set -- $spec; arch=$1; q=$2
  m=$T/$arch-$q.nqm
  echo "== $arch $q"
  python3 tools/gen_synthetic.py --nqm "$m" --preset small --layers 3 --vocab 4096 --arch "$arch" --quant "$q" >/dev/null || { bad generate; continue; }

  txt='The quick brown fox, def fib(n): 12345 éè ok'
  ids=$("$BIN" "$m" --encode "$(printf '%b' "$txt")" 2>/dev/null)
  back=$("$BIN" "$m" --decode "$(echo $ids | tr ' ' ',')" 2>/dev/null)
  [ "$back" = "$(printf '%b' "$txt")" ] && ok "tokenizer round trip" || bad "tokenizer round trip: '$back'"

  [ -n "$("$BIN" "$m" --chat-ids hello --system sys 2>/dev/null)" ] && ok "chat template" || bad "chat template"

  "$BIN" "$m" --ids 5,6,7,8,9,10,11,12,13,14,15 -n 0 --kv f32 --exact --dump-logits "$T/ref.bin" >/dev/null 2>&1
  for mode in "" "--no-avx" "--no-simd" "-j 1" "-j 2"; do
    "$BIN" "$m" --ids 5,6,7,8,9,10,11,12,13,14,15 -n 0 --kv f32 $mode --dump-logits "$T/new.bin" >/dev/null 2>&1
    python3 - "$T/ref.bin" "$T/new.bin" "$mode" <<'EOF' && ok "logits [${mode:-default}]" || bad "logits [${mode:-default}]"
import sys, numpy as np
a = np.fromfile(sys.argv[1], "<f4"); b = np.fromfile(sys.argv[2], "<f4")
assert a.size == b.size and a.size > 0
rel = np.sqrt(((a - b) ** 2).mean() / (a ** 2).mean())
print(f"      rel-rms vs exact: {rel:.4f}", file=sys.stderr)
sys.exit(0 if rel < 0.05 else 1)
EOF
  done
  # prompt batching must equal token-by-token processing (same numerics path)
  g1=$("$BIN" "$m" --ids 5,6,7,8,9,10,11,12,13,14,15,16,17,18,19 -n 12 -t 0 -j 1 2>/dev/null | od -An -c | tr -d ' \n')
  g2=$("$BIN" "$m" --ids 5,6,7,8,9,10,11,12,13,14,15,16,17,18,19 -n 12 -t 0 -j 2 2>/dev/null | od -An -c | tr -d ' \n')
  [ "$g1" = "$g2" ] && ok "greedy output identical for -j 1 / -j 2" || bad "thread count changes greedy output"
done
[ $fail = 0 ] && echo "ALL OK" || { echo "SOME TESTS FAILED"; exit 1; }
