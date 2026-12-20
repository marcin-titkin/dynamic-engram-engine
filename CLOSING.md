# CLOSING — dynamic-engram-engine (SSD Cache v2 / MoE+Engram on Intel N100)

- **Decision:** **`X3 · RETIRE`** (closure of the SSD cache v2 format experiment).
- **Branch:** `pm-sprint-1`
- **Closure date:** 2026-12-20

## Summary of Facts
1. **Performance (confirmed upside):** `cache_hybrid` / `cache_safe` achieved ~10–11 tok/s and ~3.4–5.0 s prefill (vs ~3.3–3.6 tok/s and ~34–41 s for `--native`, at ~6.5–7.8 GiB RAM).
2. **Quality (reason for retirement):** Gate G1 v3 (`NARROW`, `EXIT=3`) and attribution `R-18` (`ppl ratio` ~2.53–2.65; top-1 62.50–76.50% depending on variant/run; persistent negative `d_top1_signed` and ~3.2–3.4 logit error at `pos=1` even under `1t, B=1, --exact-q8-hc, --sieve-k 250000`).
3. **Implementation / methodological bugs identified:**
   - Non-determinism / race in `CPU Batched B=4` (`schedule(dynamic, 1)` at `--threads 4`), producing ~1.2 logit drift at `pos=0` and 17/200 token differences across runs.
   - Deterministic thread-count sensitivity (`1t` vs `4t`) in the cache path.
   - Consequently, minor differences in `gate_attrib.sh` are not treated as reliable algorithmic gains.

## What We Will Not Do in This Repository
- We will not move gate thresholds or smooth over `R-18` results after the fact.
- We will not treat cache v2 as a drop-in replacement for `--native` where distribution fidelity matters.

## Conditions for Any Future Return (v3 — Separate Experiment)
Only on a new branch and with a separate working directory:
1. No secondary `A2-8L` compression on dense layers (`attn_*`, `ssm_out`, `sh_*`).
2. Isolated `SmoothQuant` ablation (`a=0.0` before `FWHT`) and removal of `B=4`/OpenMP noise before evaluating `KL` and `ppl ratio`.
