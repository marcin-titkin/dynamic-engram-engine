# RESULTS.md — the single source of truth for every number

**Rule:** every figure that appears in the README, in BENCHMARK.md or in a conversation about the project must have a row here with a **status** and a **reproduction command**. Statuses:

| Status | Meaning |
|---|---|
| **MEASURED** | measured, configuration known, result reproducible (±spread given) |
| **PENDING** | measured, but the configuration is incomplete or stale — re-measure before quoting |
| **WITHDRAWN** | the claim has been withdrawn — do not quote it |
| **UNMEASURED** | no measurement exists; only an expectation does |

Reference machine: GMKtec NucBox G3, Intel N100 (4C/4T Gracemont), 1× DDR4-3200 16 GB, NVMe, case fan at maximum, machine idle.

---

## R-01 · Decoder, `PURE_AR`, `--gen 400`, `-t4`
- **Value:** 87.7 ms/t → **11.4 tok/s**; aggregate **1142 MB/token**, 13.0 GB/s; spread 1.7 % (3 runs)
- **Status:** MEASURED (2026-12-19/20)
- **Reproduction:** `README.md` §Benchmarking (full command + throttle and clock checks)
- **Caveat:** valid **only** on a machine with no background load.

## R-02 · Stage breakdown (sum = R-01)
| Stage | MB/token | ms/t | GB/s (derived) |
|---|---:|---:|---:|
| dense | 549 | 39.6 | 13.9 |
| hc | 190 | 13.9 | 13.7 |
| moe | 350 | 32.0 | **10.9** |
| lm_head | 38.6 | 3.3 | 11.7 |
| ple | 4.7 | 1.0 | 4.7 |
- **Status:** MEASURED (banner counters); GB/s is derived from nominal bytes over time
- **Caveat:** "GB/s" here is an **average over nominal bytes**, not a measured memory-controller utilisation. It can understate real traffic (speculative reads, prefetch) — treat it as an indicator, not a hardware measurement.

## R-03 · Thread scaling `-t1 → -t4`
- **Value:** 2.32× (220.8 → 95.0 ms/t); one core 5.17 GB/s, four cores 12.02 GB/s
- **Status:** PENDING — both runs were taken with background load; the direction is certain, the ratio needs re-measuring (a clean `-t4` run is 87.7 ms/t)

## R-04 · Sensitivity to background load
- **Value:** 87.7 → 150–232 ms/t with a browser open (1.7–2.7×), no swap, flat `VmRSS`
- **Status:** MEASURED
- **Product consequence:** the non-goal "runs alongside a browser" (PRODUCT.md §4.3)

## R-05 · Thermals / throttling
- **Value:** `thermal_throttle` counter delta **0**, 48 → 66 °C, clock 2781 MHz (`-t4`) vs 2964 MHz (`-t1`)
- **Status:** MEASURED (2026-12-20, fan at maximum)
- **WITHDRAWN:** the earlier claim of "continuous decode above 72 °C with EC/DPTF clock cycling" **did not survive measurement**. Section 1 of `BENCHMARK.md` (91 °C, 132 s above 72 °C) describes runs **with background load and the top lid removed** — do not quote it as current.
- **Reproduction:** the `thr()` helper in `README.md` §Benchmarking.

## R-06 · Memory read ceiling
- **Value:** STREAM AVX2, 512 MiB × 6: `copy` 12.18 GB/s, `triad` 10.15 GB/s (with background load); an earlier clean read: **21.67 GB/s** (`2T` 21.51 / `3T` 21.65 / `4T` 20.92)
- **Status:** PENDING — two conflicting sets; one clean run is required
- **Decision:** until that run exists, 21.67 GB/s is described neither as a "theoretical peak" nor as "the decoder's roof". The decoder reaches 13.0 GB/s (R-01) — that is its own measured figure.

## R-07 · "Standalone GEMV kernel 19.7 GB/s"
- **Status:** **UNMEASURED in context** — the repository records neither the matrix size nor the working set of that probe. On an N100 (6 MB L3) a matrix of ≲ 6 MB measures cache, not DDR4.
- **Action:** DEE-109 (the same kernel on a ≥ 51 MB matrix). Until then this is **not** a target for the decoder.

## R-08 · `lm_head` 1-bit sieve (`4096 → 1024`)
- **Value:** −19.7 % ms/t (4.962 → 3.986), Top-1 160/160, Top-20 19.97/20
- **Status:** MEASURED (160 positions, one technical prompt)
- **Risk:** 160 positions are not enough to claim "no regression on rare tokens" (Polish/code). Expand under DEE-101.

## R-09 · `ple_key`/`ple_value` `Q8_0 → Q4_0 VNNI`
- **Value:** −10.00 MiB RAM, ~−40.3 % ms/t (2.621 → 1.564 at matched clock)
- **Status:** MEASURED (256 tok, 3/3 recall)

## R-10 · Swap / memory
- **Value:** `VmSwap` 0 MiB, `VmRSS` 6.96–6.98 GiB (`152/256` hot experts, `PURE_AR`)
- **Status:** MEASURED

## R-11 · **Output quality (K1–K3 from PRODUCT.md) — MEASURED, GATE FAILED**
- **Value (Gate G1, 2026-12-20, N100, 4 threads, teacher-forced, 200 positions per prompt):**

  | cache | prompt | top-1 | KL(ref‖test) |
  |---|---:|---:|---:|
  | hybrid (auto) | en_tech | 62.50 % | 2.486 |
  | hybrid (auto) | pl_eng | 66.00 % | 3.063 |
  | hybrid (auto) | code | 76.00 % | 0.667 |
  | A2-8L (safe) | en_tech | 65.50 % | 1.593 |
  | A2-8L (safe) | pl_eng | 69.50 % | 2.959 |
  | A2-8L (safe) | code | 76.50 % | 0.540 |

  Worst case: **62.5 % top-1 / 3.06 KL** (hybrid), **65.5 % / 2.96 KL** (A2-8L).
- **Status:** MEASURED (2026-12-20, `feat/tokenizer-fast-path` + `tools/gate_g1.sh` v3).
- **Verdict: NARROW.** The criterion was fixed before measuring (`PRODUCT.md` §7): top-1 ≥ 95 % → keep the
  cache, 85–95 % → ship only A2-8L, **< 85 % → the cache is a research artefact, not a product path.** Both
  layouts land far below 85 %, so the tiered A2 cache cannot be described as quality-preserving.
- **Command:** `./tools/gate_g1.sh <core.gguf> <engram.gguf> --work ./g1_work --threads 4`
  (log `g1_run3.log`; metrics JSONs in `g1_work/metrics/`).
- **Method:** reference is the engine's own `--native` GGUF path. The native run generates 200 tokens at
  temp 0; that sequence is replayed by each cache configuration (`--replay-tokens`), logits are dumped
  before every forced token, and everything runs with `--no-mtp --no-suffix --ue-inject-chunks 0
  --no-sysprompt-cache --no-igpu`. Free-running comparison was tried first and is invalid: after the first
  differing token the engines are no longer on the same prefix (artefact: top-1 1–26 %, KL 18–25; see R-14).
- **Attribution is open and it is the interesting part:** going from 2.40 bpw experts in 34 of 40 layers
  to 3.06 bpw in all 40 buys only **+3 points** of top-1 and −0.1 KL. Expert quantisation is therefore
  *not* the dominant term — the damage is dominated by a component shared by both layouts: the 1-bit
  `lm_head` candidate sieve, the Q4_0 Hyper-Connection path, the dense A2-8L packing, SmoothQuant scales or
  the INT8 KV path. `tools/gate_attrib.sh` (DEE-115) re-runs the same replay with one of those pushed back
  to exact arithmetic at a time; until it runs, no claim about *which* approximation costs the quality.
- **What this does not say:** it is not a comparison against `llama.cpp` (that is DEE-101c), and it does not
  say the engine is unusable for chat — it says the numbers that justify the cache do not exist.

## R-12 · Kernel numeric tests
- **Value:** `ctest -R kernel_numeric` → 8/8 PASS; A2-4L/A2-8L GEMV agrees with an independently decoded reference to **5–9 × 10⁻⁹** (relative error, with and without FWHT); packer SNR: **9.28 dB** (A2-4L) / **14.30 dB** (A2-8L)
- **Status:** MEASURED (2026-12-20, this branch)
- **Meaning:** the "format + algebra" layers lose no precision; the whole quality cost sits in weight quantisation (R-11), not in the kernel.

## R-13 · Tokenizer throughput (DEE-113)
- **Value:** 4 MiB synthetic corpus, 2 066 404 tokens (2.03 chars/token), six runs on 2 vCPU
  - reference string-keyed encoder: **1.26–1.57 s** — 2.5–3.2 MiB/s, 0.61–0.76 µs/token
  - current encoder, cold piece cache: **183–223 ms** — **6.1–7.3×**, 0.09–0.11 µs/token
  - current encoder, warm piece cache: **70–85 ms** — **16.0–19.4×**, 0.034–0.041 µs/token
  - 1 MiB corpus: 405 ms → 145 ms cold (2.8×) / 16 ms warm (24.7×)
  - token IDs **identical** in every run (`identical=yes`)
  - spread between runs is up to ~20 % on a shared 2-vCPU sandbox; read the ratio, not the last digit
- **Status:** MEASURED (2026-12-20, branch `feat/tokenizer-fast-path`)
- **Commands:** `./build/dynamic_engram_tokenizer_bench 4.0`, `ctest -R tokenizer_ids`
- **What changed:** merge rules resolved once at load into `(left_id << 32) | right_id`
  keys; symbols carried as int32 ids instead of `std::string`; bounded per-encoder
  pretoken cache (65 536 entries); special tags located with one lazily advanced cursor
  per tag instead of five `text.find()` rescans per segment.
- **Caveat:** the benchmark builds a synthetic byte-level BPE (144 573 tokens /
  144 312 merges) shaped like a real one and a Zipf corpus, because the real GGUF is
  23 GB and this sandbox cannot hold it. Absolute MiB/s is device- and text-dependent;
  the ratio and the ID-identity are what transfer. Tokenisation is **not** on the
  interactive critical path: a 2048-token prompt costs ~1.4 ms before and ~0.06 ms
  after, against 87 ms per generated token. The win matters for bulk ingest.
- **Defects fixed in the same change:** an absent special tag is no longer consumed
  and dropped (`<think>abc` lost 7 bytes, now 0); a merge whose result has no vocab
  entry keeps its children instead of emitting nothing for the whole pretoken;
  `token_diagnostics()` plus one stderr line at load report an inconsistent table.

## R-14 · Gate G1 harness (tooling, not a measurement)
- **Value:** the engine can now emit the exact input the gate needs: `--dump-logits-jsonl <path>` writes
  `{"pos","next_id","topk":[[id,logit],…]}` per committed token (raw logits, no temperature, no
  penalties), MTP draft/verify calls are excluded, and `--build-cache --expert-fmt a2_8l` produces the
  reference-safe all-A2-8L cache (+~2.3 GiB) while `--expert-fmt auto` reproduces the historical layout.
  `tools/gate_g1.sh` runs three configurations × three prompts × 200 tokens at temp 0 and prints the
  pre-committed verdict (KEEP / SAFE-ONLY / NARROW, exit 0 / 2 / 3).
- **Protocol (v2, 2026-12-20):** **teacher forcing**. The native run freely generates N tokens at
  temp 0; that token sequence becomes a replay script (`--replay-tokens`); each cache configuration is
  re-run on that exact sequence and dumps the logits *before* every forced token. Free-running
  comparison was tried first and is invalid: after the first differing token the two runs are no longer
  on the same prefix, so every later KL/top-1 compares distributions over different contexts. The first
  N100 run produced exactly that artefact (top-1 1-26 %, KL 18-25); those numbers are **not** a quality
  measurement and must not be quoted. The gate now runs with `--no-mtp --no-suffix --ue-inject-chunks 0
  --no-sysprompt-cache --no-igpu` so the only variable left is the cache.
- **Status:** TOOLING VERIFIED, QUALITY STILL **UNMEASURED** (2026-12-20). `tests/logit_dump.test.cpp`
  writes 32 records with the same writer the CLI uses, runs `quality_eval.py --compare` on them and
  checks that identical dumps pass while a jittered twin fails; `quality_eval.py --self-test` covers the
  new `--skip-ref/--skip-test/--max-pos` slicing. The verdict logic was exercised on synthetic dumps
  (both the KEEP and the SAFE-ONLY branch).
- **Not verified here:** the numbers themselves. They require the 60 GB model on the target machine; this
  sandbox cannot hold it, so R-11 stays UNMEASURED and blocks v1.0.
- **Commands:** `./build/dynamic_engram_logit_dump`, `python3 tools/quality_eval.py --self-test`,
  `./tools/gate_g1.sh <core.gguf> <engram.gguf>`

## R-15 · Native vs tiered cache throughput (same runs as R-11)
- **Value (N100, 4 threads, 144/256 hot experts, three prompts, measured twice on 2026-12-20):**
  - native GGUF (`--native`, B=1): **3.31–3.56 tok/s**, prefill 33.9–41.1 s for a 271–285-token prompt
  - tiered cache: **10.07–10.78 tok/s**, prefill 3.38–5.04 s for the same prompts
  - per-stage (cache): dense 38–40 + hc 13–14 + ple 1 + moe 29–36 + io 2–5 + lm 3.3 ms/token
- **Status:** MEASURED (2026-12-20). This is the honest upside of the cache: **≈3× decode, ≈8× prefill**.
- **Meaning:** the cache buys real speed and costs real fidelity (R-11). Both numbers now exist, which is the
  point of the exercise: the product decision is a trade-off with data on both sides, not a claim.

---

## What is deliberately absent

- Any number without a reproduction command.
- Any "should be faster" without an on-device measurement.
- Any comparison against `llama.cpp` — until DEE-101b lands.

### R-18 — Gate Attribution (`gate_attrib.sh`, hybrid) & OpenMP/B=4 Determinism Audit
- **Date:** 2026-12-20
- **Status:** Closed — **verdict `X3 · RETIRE`** (with an explicit methodological caveat regarding `B=4`/OpenMP noise).
- **Configuration:** `cache_hybrid.n100cache`, 200-token teacher-forcing replay (`en_tech`, `pl_eng`, `code`), variants `baseline`, `--sieve-k 250000`, `--exact-q8-hc`, and both combined; plus 5-token diagnostic logit checks (`--temp 0`, `1t` vs `4t`, `B=1` vs `B=4`).
- **Attribution findings (with noise caveat):**
  - Disabling the `lm_head` sieve (`--sieve-k 250000`), using higher-precision HC gates (`--exact-q8-hc`), or combining both does not eliminate the primary quality loss (`ppl ratio` ~2.53–2.65; attribution top-1 up to 63.00% max).
  - **Methodological caveat (discovered post-run):** Two runs of the same input (`cache_hybrid_en_tech.jsonl` vs `attrib_hybrid/baseline_en_tech.jsonl`, `--threads 4`, `B=4`) diverged on **17/200 tokens (8.5%)** with `|dlogit| = 1.1652` at `pos=0`. Short 5-token checks confirmed:
    - `--no-batch-prefill` (`B=1`): `4t vs 4t` = `0.0000` (no race inside decode itself),
    - `1t vs 1t`: `0.0000` (deterministic on a single thread),
    - `1t vs 4t` (`B=1`): deterministic divergence (e.g., `1.3566` at `pos=0` for `base` and `nosieve`; `0.7465` at `pos=1` for `--exact-q8-hc`),
    - Even with all 4 mitigations enabled together (`1t`, `B=1`, `--exact-q8-hc`, `--sieve-k 250000`), top-1 agreement with `native` over 5 tokens is **2/5**, and error at `pos=1` is **3.24–3.37** logits.
- **Root-cause diagnosis (code + format math):**
  - Seed alignment (`q4_layer_seed(l, 0..8)`) and `SmoothQuant` vectors (`inv_s_*`) between `build_cache_from_gguf` and the inference path were verified consistent.
  - The primary loss stems from the v2 cache design: secondary quantization of dense layers (`attn_q/k/v/o`, `attn_qkv_gate`, `ssm_out`, `sh_*`) into `A2-8L` and `SmoothQuant` (`a=0.80`, `clamp(0.05, 20.0)`) prior to block-256 `FWHT`, paired with systematic downward shifts in winner logits (negative `d_top1_signed` across all 24 buckets).
  - Deltas on the order of `+1.0` to `+2.5` pts in `gate_attrib.sh` sit at the run-to-run noise floor and **do not** establish meaningful quality recovery.
- **Final verdict:** `X3 · RETIRE` for the v2 cache format on Intel N100.
