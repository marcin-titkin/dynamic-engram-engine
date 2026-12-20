#!/usr/bin/env bash
# PM ticket DEE-114 / Gate G1: measure whether the tiered SSD cache keeps output quality.
#
# Runs the engine in three configurations over the same prompts at temperature 0, dumps the top-N
# logits of every committed token, and compares each cache mode against the engine's own native
# GGUF path (the reference). Prints one row per prompt and the Gate G1 verdict.
#
#   ./tools/gate_g1.sh <core.gguf> <engram.gguf> [options]
#
# Options:
#   --work DIR        where caches and dumps live (default ./g1_work)
#   --gen N           tokens per prompt (default 200)
#   --topn N          logit depth per token (default 20)
#   --threads N       passed through to the engine (default 3)
#   --skip-build      reuse existing caches in --work
#   --compare-only    do not run the engine; score existing dumps in --work
#
# Gate G1 (pre-committed in PRODUCT.md §7, decided before any measurement):
#   top-1 >= 95 % and KL <= 0.05  -> keep the A2 cache, continue the roadmap
#   top-1 85-95 %                 -> ship only the A2-8L "safe" cache, hybrid stays experimental
#   top-1 < 85 %                  -> claims narrow to a research artefact; no product statement
#
# Exit codes: 0 = keep, 2 = safe-cache-only, 3 = narrow the claims, 1 = the run itself failed.

set -euo pipefail

MODEL=""
ENGRAM=""
WORK="g1_work"
GEN=200
TOPN=20
THREADS=3
SKIP_BUILD=0
COMPARE_ONLY=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --work) WORK="$2"; shift 2 ;;
        --gen) GEN="$2"; shift 2 ;;
        --topn) TOPN="$2"; shift 2 ;;
        --threads) THREADS="$2"; shift 2 ;;
        --skip-build) SKIP_BUILD=1; shift ;;
        --compare-only) COMPARE_ONLY=1; shift ;;
        -h|--help) sed -n '2,28p' "$0"; exit 0 ;;
        -*) echo "unknown option: $1" >&2; exit 1 ;;
        *) if [[ -z "$MODEL" ]]; then MODEL="$1"; elif [[ -z "$ENGRAM" ]]; then ENGRAM="$1"; else echo "unexpected argument: $1" >&2; exit 1; fi; shift ;;
    esac
done

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
CLI="$ROOT/build/dynamic_engram_cli"
EVAL="$HERE/quality_eval.py"

if [[ $COMPARE_ONLY -eq 0 ]]; then
    [[ -n "$MODEL" && -n "$ENGRAM" ]] || { echo "usage: $0 <core.gguf> <engram.gguf> [options]" >&2; exit 1; }
    [[ -x "$CLI" ]] || { echo "missing $CLI - build first: cmake --build build -j\$(nproc)" >&2; exit 1; }
    [[ -f "$MODEL" ]] || { echo "no such model: $MODEL" >&2; exit 1; }
    [[ -f "$ENGRAM" ]] || { echo "no such engram: $ENGRAM" >&2; exit 1; }
fi
mkdir -p "$WORK"

CACHE_HYBRID="$WORK/cache_hybrid.n100cache"
CACHE_SAFE="$WORK/cache_a2_8l.n100cache"

# ------------------------------------------------------------------ prompts (EN technical / PL / code)
PROMPTS=(en_tech pl_eng code)
write_prompt() {
    case "$1" in
        en_tech) cat > "$WORK/prompt_en_tech.txt" <<'EOF'
You are a maintenance engineer. Explain in five numbered steps how to torque the cylinder head
bolts of a small four-stroke engine, and state the consequences of over-torquing.
EOF
            ;;
        pl_eng) cat > "$WORK/prompt_pl_eng.txt" <<'EOF'
Jesteś serwisantem. Wyjaśnij w pięciu punktach, jak sprawdzić ciśnienie sprężania w silniku
spalinowym, jakie wartości są prawidłowe i co oznacza zbyt niskie ciśnienie w jednym cylindrze.
EOF
            ;;
        code) cat > "$WORK/prompt_code.txt" <<'EOF'
Write a C++20 function that reads a binary file in 4 KiB aligned blocks and returns the number of
blocks whose CRC32C does not match a checksum table. Include the error handling.
EOF
            ;;
    esac
    echo "$WORK/prompt_$1.txt"
}

# ------------------------------------------------------------------ 1. caches
if [[ $COMPARE_ONLY -eq 0 && $SKIP_BUILD -eq 0 ]]; then
    echo "== building caches (this writes ~10 GiB and ~12.3 GiB) =="
    echo "-- hybrid (edges A2-8L, core HYBRID_25B: the current default)"
    "$CLI" "$MODEL" --engram "$ENGRAM" --build-cache --expert-fmt auto   --cache "$CACHE_HYBRID"
    echo "-- safe (all 40 layers A2-8L)"
    "$CLI" "$MODEL" --engram "$ENGRAM" --build-cache --expert-fmt a2_8l  --cache "$CACHE_SAFE"
fi

# ------------------------------------------------------------------ 2. dumps
if [[ $COMPARE_ONLY -eq 0 ]]; then
    for p in "${PROMPTS[@]}"; do
        pf="$(write_prompt "$p")"
        for cfg in native cache_hybrid cache_safe; do
            out="$WORK/${cfg}_${p}.jsonl"
            echo "== $cfg / $p -> $out"
            args=(--prompt-file "$pf" --gen "$GEN" --temp 0 --no-mtp --threads "$THREADS"
                  --dump-logits-jsonl "$out" --dump-logits-topn "$TOPN")
            if [[ "$cfg" == "native" ]]; then
                args+=(--native)
            elif [[ "$cfg" == "cache_hybrid" ]]; then
                args+=(--cache "$CACHE_HYBRID")
            else
                args+=(--cache "$CACHE_SAFE")
            fi
            "$CLI" "$MODEL" --engram "$ENGRAM" "${args[@]}"
        done
    done
fi

# ------------------------------------------------------------------ 3. compare + verdict
echo
echo "== Gate G1: cache vs the engine's own native path (temp 0, $GEN tokens, top-$TOPN) =="
printf '%-14s %-9s %8s %8s %6s\n' "config" "prompt" "top1%" "KL" "gate"

worst_top1_hybrid=100.0; worst_top1_safe=100.0
max_kl_hybrid=0.0;       max_kl_safe=0.0

score() {  # $1 = config dump, $2 = prompt, $3 = metrics json, $4 = ref dump
    set +e
    python3 "$EVAL" --compare "$4" "$1" --topn "$TOPN" --max-pos "$GEN" \
        --min-top1 0.95 --max-kl 0.05 --json-out "$3" > "$3.log" 2>&1
    local rc=$?
    set -e
    if [[ ! -s "$3" ]]; then echo "  (no metrics: see $3.log)" >&2; return 1; fi
    python3 - "$3" <<'PY'
import json, sys
m = json.load(open(sys.argv[1]))
print(f"{100.0 * m['top1_agree']:.2f} {m['kl_topk']:.5f} {'pass' if m.get('pass') else 'FAIL'}")
PY
    return $rc
}

for p in "${PROMPTS[@]}"; do
    ref="$WORK/native_${p}.jsonl"
    for cfg in cache_hybrid cache_safe; do
        dump="$WORK/${cfg}_${p}.jsonl"
        metrics="$WORK/${cfg}_${p}.json"
        if [[ ! -f "$ref" || ! -f "$dump" ]]; then
            printf '%-14s %-9s %8s %8s %6s\n' "$cfg" "$p" "-" "-" "missing"
            continue
        fi
        line="$(score "$dump" "$p" "$metrics" "$ref" || true)"
        top1="$(echo "$line" | awk '{print $1}')"
        kl="$(echo "$line" | awk '{print $2}')"
        verdict="$(echo "$line" | awk '{print $3}')"
        printf '%-14s %-9s %8s %8s %6s\n' "$cfg" "$p" "$top1" "$kl" "$verdict"
        if [[ "$cfg" == "cache_hybrid" ]]; then
            worst_top1_hybrid="$(python3 -c "print(min($worst_top1_hybrid, $top1))")"
            max_kl_hybrid="$(python3 -c "print(max($max_kl_hybrid, $kl))")"
        else
            worst_top1_safe="$(python3 -c "print(min($worst_top1_safe, $top1))")"
            max_kl_safe="$(python3 -c "print(max($max_kl_safe, $kl))")"
        fi
    done
done

echo
echo "worst top-1: hybrid ${worst_top1_hybrid} %  (max KL ${max_kl_hybrid})"
echo "worst top-1: a2_8l  ${worst_top1_safe} %  (max KL ${max_kl_safe})"

verdict_for() {  # $1 = worst top1, $2 = max kl
    python3 - "$1" "$2" <<'PY'
import sys
top1, kl = float(sys.argv[1]), float(sys.argv[2])
if top1 >= 95.0 and kl <= 0.05:
    print("KEEP"); raise SystemExit(0)
if top1 >= 85.0:
    print("SAFE-ONLY"); raise SystemExit(2)
print("NARROW"); raise SystemExit(3)
PY
}

set +e
v_hybrid="$(verdict_for "$worst_top1_hybrid" "$max_kl_hybrid")"; rc_hybrid=$?
v_safe="$(verdict_for "$worst_top1_safe" "$max_kl_safe")"; rc_safe=$?
set -e
echo
echo "hybrid cache: $v_hybrid"
echo "a2_8l  cache: $v_safe"
echo
case "$rc_safe" in
    0) echo "GATE G1: KEEP - record this run in RESULTS.md (R-11) and continue the roadmap."; exit 0 ;;
    2) echo "GATE G1: SAFE-CACHE-ONLY - ship A2-8L, keep the hybrid layout experimental (PRODUCT.md §7)."; exit 2 ;;
    *) echo "GATE G1: NARROW - quality is not good enough; claims narrow to a research artefact."; exit 3 ;;
esac
