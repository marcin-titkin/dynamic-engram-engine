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
#   --force-build     rebuild the caches even if the files exist
#   --reuse-dumps     keep existing dumps, only rescore them (no engine run)
#   --compare-only    do not run the engine and do not rebuild; score the dumps already in --work
#
# Gate G1 (pre-committed in PRODUCT.md §7, decided before any measurement):
#   top-1 >= 95 % and KL <= 0.05  -> keep the A2 cache, continue the roadmap
#   top-1 85-95 %                 -> ship only the A2-8L "safe" cache, hybrid stays experimental
#   top-1 < 85 %                  -> claims narrow to a research artefact; no product statement
#
# Exit codes: 0 = keep, 2 = safe-cache-only, 3 = narrow the claims, 1 = the run itself failed.
#
# Why teacher forcing: two engines generating freely at temp 0 diverge after the first differing
# token, and from that point every later position compares logits over *different prefixes* - the
# numbers look catastrophic but measure nothing. So the native run freely generates N tokens, its
# token sequence becomes a replay script, and each cache configuration is re-run as teacher forcing
# over that exact sequence. Only then are the dumps aligned position for position.
# Everything runs with --no-mtp --no-suffix (sequential decode), --ue-inject-chunks 0 (no user-engram
# context injection, whose state changes between runs) and --no-sysprompt-cache (identical prefix).

set -euo pipefail

MODEL=""
ENGRAM=""
WORK="g1_work"
GEN=200
TOPN=20
THREADS=3
FORCE_BUILD=0
REUSE_DUMPS=0
COMPARE_ONLY=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --work) WORK="$2"; shift 2 ;;
        --gen) GEN="$2"; shift 2 ;;
        --topn) TOPN="$2"; shift 2 ;;
        --threads) THREADS="$2"; shift 2 ;;
        --force-build) FORCE_BUILD=1; shift ;;
        --reuse-dumps) REUSE_DUMPS=1; shift ;;
        --compare-only) COMPARE_ONLY=1; REUSE_DUMPS=1; shift ;;
        -h|--help) sed -n '2,31p' "$0"; exit 0 ;;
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
PROMPTS=(en_tech pl_eng code)

# ------------------------------------------------------------------ prompts (EN technical / PL / code)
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
build_cache() {   # $1 = path, $2 = expert-fmt, $3 = label
    if [[ -f "$1" && $FORCE_BUILD -eq 0 ]]; then
        echo "-- reusing $3 cache ($(du -h "$1" | cut -f1)): $1"
        return
    fi
    echo "-- building $3 cache with --expert-fmt $2"
    rm -f "$1"
    "$CLI" "$MODEL" --engram "$ENGRAM" --build-cache --expert-fmt "$2" --cache "$1"
}

if [[ $COMPARE_ONLY -eq 0 && $REUSE_DUMPS -eq 0 ]]; then
    echo "== caches =="
    build_cache "$CACHE_HYBRID" auto  "hybrid"
    build_cache "$CACHE_SAFE"   a2_8l "a2_8l"
fi

# ------------------------------------------------------------------ 2. dumps
# --no-igpu keeps prefill on the same CPU path as the native reference: otherwise the comparison
# would mix "cache quantisation" with "iGPU DP4A prefill precision" in one number.
DETERMINISTIC=(--no-mtp --no-suffix --ue-inject-chunks 0 --no-sysprompt-cache --no-igpu)

if [[ $COMPARE_ONLY -eq 0 && $REUSE_DUMPS -eq 0 ]]; then
    for p in "${PROMPTS[@]}"; do
        pf="$(write_prompt "$p")"

        # 1) reference: free generation on the native GGUF, temp 0
        out="$WORK/native_${p}.jsonl"
        echo "== native / $p -> $out"
        "$CLI" "$MODEL" --engram "$ENGRAM" --native --prompt-file "$pf" --gen "$GEN" --temp 0 \
            --threads "$THREADS" --dump-logits-jsonl "$out" --dump-logits-topn "$TOPN" "${DETERMINISTIC[@]}" \
            > "$WORK/native_${p}.run.log" 2>&1 \
            || { echo "run failed, see $WORK/native_${p}.run.log" >&2; exit 1; }
        echo "   $(wc -l < "$out") records"

        # 2) the reference token sequence becomes the replay script
        replay="$WORK/replay_${p}.txt"
        python3 - "$out" "$replay" <<'PYREPLAY'
import json, sys
src, dst = sys.argv[1], sys.argv[2]
ids = []
for line in open(src, encoding="utf-8"):
    line = line.strip()
    if line:
        ids.append(int(json.loads(line)["next_id"]))
open(dst, "w", encoding="utf-8").write(" ".join(str(i) for i in ids) + "\n")
print(f"   replay script: {len(ids)} tokens")
PYREPLAY

        # 3) both caches replay that exact sequence
        for cfg in cache_hybrid cache_safe; do
            out="$WORK/${cfg}_${p}.jsonl"
            echo "== $cfg / $p (replay) -> $out"
            cache_path="$CACHE_HYBRID"; [[ "$cfg" == "cache_safe" ]] && cache_path="$CACHE_SAFE"
            "$CLI" "$MODEL" --engram "$ENGRAM" --cache "$cache_path" --prompt-file "$pf" \
                --replay-tokens "$replay" --temp 0 --threads "$THREADS" \
                --dump-logits-jsonl "$out" --dump-logits-topn "$TOPN" "${DETERMINISTIC[@]}" \
                > "$WORK/${cfg}_${p}.run.log" 2>&1 \
                || { echo "run failed, see $WORK/${cfg}_${p}.run.log" >&2; exit 1; }
            echo "   $(wc -l < "$out") records"
        done
    done
fi

# ------------------------------------------------------------------ 3. compare + verdict
echo
echo "== Gate G1: cache vs native, teacher-forced on the native token sequence (temp 0, top-$TOPN) =="

metrics_dir="$WORK/metrics"
mkdir -p "$metrics_dir"
missing=0
for p in "${PROMPTS[@]}"; do
    for cfg in cache_hybrid cache_safe; do
        ref="$WORK/native_${p}.jsonl"
        dump="$WORK/${cfg}_${p}.jsonl"
        json="$metrics_dir/${cfg}_${p}.json"
        rm -f "$json"
        if [[ ! -f "$ref" || ! -f "$dump" ]]; then
            echo "  missing input for $cfg/$p (ref=$([[ -f $ref ]] && echo yes || echo no) dump=$([[ -f $dump ]] && echo yes || echo no))" >&2
            missing=1
            continue
        fi
        # Compare the overlap only: if one side hit EOS earlier, truncate both to the shorter run
        # instead of failing the whole gate on a length mismatch.
        n_ref=$(wc -l < "$ref"); n_dump=$(wc -l < "$dump")
        n_common=$(( n_ref < n_dump ? n_ref : n_dump ))
        if [[ $n_common -lt $GEN ]]; then
            echo "  note: $cfg/$p compared over $n_common positions (ref $n_ref, dump $n_dump)" >&2
        fi
        set +e
        python3 "$EVAL" --compare "$ref" "$dump" --topn "$TOPN" --max-pos "$n_common" \
            --min-top1 0.95 --max-kl 0.05 --json-out "$json" > "$json.log" 2>&1
        rc=$?
        set -e
        if [[ ! -s "$json" ]]; then
            echo "  compare failed for $cfg/$p (exit $rc); $(grep -m1 -i 'error\\|differ\\|mismatch\\|need at least' "$json.log" || true)" >&2
            grep -m3 -i "position\\|differ\\|mismatch" "$json.log" >&2 || true
            missing=1
        fi
    done
done

python3 - "$metrics_dir" "$GEN" "$TOPN" "$missing" <<'PY'
import json, os, sys

mdir, gen, topn, missing = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
prompts = ["en_tech", "pl_eng", "code"]
cfgs = ["cache_hybrid", "cache_safe"]

rows = []
worst = {}
for cfg in cfgs:
    worst[cfg] = (100.0, 0.0, 0)   # top1, kl, count
    for p in prompts:
        path = os.path.join(mdir, f"{cfg}_{p}.json")
        if not os.path.exists(path):
            rows.append((cfg, p, None, None, None, None))
            continue
        m = json.load(open(path))
        top1, kl = 100.0 * m["top1_agree"], m["kl_topk"]
        rows.append((cfg, p, top1, kl, m.get("pass", False), m.get("ppl_ratio")))
        wt1, wkl, n = worst[cfg]
        worst[cfg] = (min(wt1, top1), max(wkl, kl), n + 1)

print(f"{'config':<14} {'prompt':<9} {'top1%':>8} {'KL':>8} {'ppl':>7} {'gate':>6}")
for cfg, p, top1, kl, ok, ppl in rows:
    if top1 is None:
        print(f"{cfg:<14} {p:<9} {'-':>8} {'-':>8} {'-':>7} {'n/a':>6}")
    else:
        ppl_s = f"{ppl:7.3f}" if ppl is not None else f"{'-':>7}"
        print(f"{cfg:<14} {p:<9} {top1:8.2f} {kl:8.5f} {ppl_s} {'pass' if ok else 'FAIL':>6}")

if missing:
    print("\nsome comparisons did not produce metrics - fix the runs above before trusting a verdict", file=sys.stderr)
    raise SystemExit(1)

for cfg in cfgs:
    t1, kl, n = worst[cfg]
    if n != len(prompts):
        print(f"\nincomplete results for {cfg}", file=sys.stderr)
        raise SystemExit(1)
    print(f"\nworst {cfg:<13}: top-1 {t1:6.2f} %  max KL {kl:.5f}")

def verdict(t1, kl):
    if t1 >= 95.0 and kl <= 0.05:
        return "KEEP", 0
    if t1 >= 85.0:
        return "SAFE-ONLY", 2
    return "NARROW", 3

t1, kl, _ = worst["cache_safe"]
v, code = verdict(t1, kl)
print(f"\na2_8l  cache: {v}")
t1h, klh, _ = worst["cache_hybrid"]
print(f"hybrid cache: {verdict(t1h, klh)[0]}")
print()
if code == 0:
    print("GATE G1: KEEP - record this run in RESULTS.md (R-11) and continue the roadmap.")
elif code == 2:
    print("GATE G1: SAFE-CACHE-ONLY - ship A2-8L, keep the hybrid layout experimental (PRODUCT.md §7).")
else:
    print("GATE G1: NARROW - quality is not good enough; claims narrow to a research artefact.")
raise SystemExit(code)
PY
