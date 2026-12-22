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
- **Protocol (v4, after the 2026-12-20 review):** two asymmetries in v3 are removed.
  (a) `--native` sets `use_batch_prefill = false` unconditionally, so the reference prefilled at
  sequential B=1 while the cache prefilled at CPU B=4 (`--no-igpu` only moves prefill off the iGPU). The
  gate now also passes `--no-batch-prefill`, so both sides run B=1; **R-11 was measured under v3 and
  therefore carries that difference**, which is why the close-out re-measures the cache against the
  existing native dumps (`gate_g1.sh --reuse-native`) before anything is attributed.
  (b) `--sieve-k` and `--exact-q8-hc` are runtime flags that affect `--native` too, so disabling them on
  the cache alone measures the cache against a still-approximated reference. `gate_attrib.sh --symmetric`
  replays the same tokens on the native GGUF with the same flags and scores each variant against its own
  reference; `--print-only` prints the commands first.
- **Status:** TOOLING VERIFIED, and since **R-11** the numbers themselves exist. `tests/logit_dump.test.cpp`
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

## R-18 · Gate G1 attribution, first pass (asymmetric, protocol v3 — provisional)
- **Value (hybrid cache, N100, 4 threads, teacher-forced, three prompts × 200 positions, 2026-12-20):**

  | variant | en_tech | pl_eng | code | worst top-1 | max KL | ppl ratio |
  |---|---|---|---|---|---|---|
  | baseline | 60.50 | 65.00 | 75.50 | **60.50** | 3.144 | 2.635 |
  | `--sieve-k 250000` (no 1-bit `lm_head` screen) | 61.50 | 65.50 | 77.00 | 61.50 | 2.764 | 2.540 |
  | `--exact-q8-hc` (Hyper-Connections in Q8_0) | 63.00 | 68.50 | 77.50 | 63.00 | 2.838 | 2.529 |
  | both | 63.00 | 68.00 | 78.50 | 63.00 | 2.855 | 2.645 |

- **Status:** MEASURED but **provisional**, twice over. (a) It ran on the pre-`0013` script: asymmetric
  (the variant flags also change the native path, so the cache is scored against a still-approximated
  reference) and without `--no-batch-prefill` (cache B=4 vs native B=1). (b) The baseline itself is 2.0
  points below R-11's 62.50 for the same configuration, which sets the run-to-run band at **≈2 points**.
  `./tools/gate_attrib.sh --symmetric` on commit `0013` is the authoritative version of this table.
- **What it already says, and it is unlikely to reverse:**
  1. The best single variant recovers **+2.50 points** (baseline 60.50 → 63.00), i.e. **7.7 % of the
     32.5-point gap** to the 95 % bar — below the 20 % floor fixed in `CLOSING.md` §3, which makes this
     an **X3 · RETIRE** signature rather than X1/X2.
  2. The two candidates are **not additive**: `nosieve_q8hc` lands on exactly the same worst-case top-1 as
     `q8hc` alone (63.00), so what little movement there is does not decompose into two independent terms.
  3. **KL and perplexity barely move** (3.144 → 2.764; ppl ratio 2.635 → 2.529). A 2.5-point top-1 move
     with a 2.5× perplexity ratio is the signature of "fluent but a different distribution", not of a
     stage that is nearly right.
  4. The effect is the same size as the noise band measured in (b). Treating +2.50 as real would be
     quoting a signal that is at best marginally above run-to-run drift.
- **Conclusion so far:** the 1-bit `lm_head` sieve and the Q4_0 Hyper-Connection path are **not** where
  the fidelity goes — together they explain well under a tenth of it. The remaining ~92 % sits in
  something both layouts share: the A2 expert/dense packing, the SmoothQuant scales, or the runtime stages
  that are identical in both paths (INT8 KV, FP16 DeltaNet state) over 200 positions.
- **The next test costs nothing and needs no engine run.** `quality_eval.py --by-window N` rescores the
  dumps already on disk one window at a time. A loss that is *per token* (weights wrong everywhere) is
  flat across windows; a loss that *accumulates* (quantised KV, drifting recurrent state) gets worse with
  position. Both produce the same aggregate — which is why the aggregate has been uninformative:

  ```bash
  for p in en_tech pl_eng code; do
      python3 tools/quality_eval.py --compare g1_work/native_$p.jsonl \
          g1_work/attrib_hybrid/baseline_$p.jsonl --by-window 50
  done
  ```

  If top-1 decays over the four windows, the weight packing is fine and the loss is state/KV; if it is
  flat, the packing is the problem and the cache format is what X3 retires.
- **Not available in this build:** `--dn-state fp32` does not exist — `dn_state` is a hard-coded
  `AlignedBuffer<uint16_t>` and the flag is only listed as a future option in `PRODUCT.md`. Exonerating
  the FP16 recurrent state therefore requires code, so the window analysis comes first.
- **Commands:** `MODEL=… ENGRAM=… ./tools/gate_attrib.sh --work ./g1_work --cache hybrid --threads 4`
  (this run), then `--symmetric` on `0013` for the authoritative table, then `--cache a2_8l`.

---

## R-19 · Position-resolved accuracy: the loss accumulates with depth
- **Value (R-11 dumps, top-1 % per position window, N100, 2026-12-20):**

  | prompt | cache | all | pos 0–9 | 10–49 | 50–199 | ref token in top-5 | in top-20 | median abs dlogit |
  |---|---|---|---|---|---|---|---|---|
  | en_tech | hybrid | 62.5 | 60.0 | 85.0 | **56.7** | 87.0 | 93.5 | 4.76 |
  | en_tech | a2_8l | 65.5 | 70.0 | 90.0 | **58.7** | 87.5 | 97.0 | 4.39 |
  | pl_eng | hybrid | 66.0 | 80.0 | 85.0 | **60.0** | 85.0 | 91.5 | 4.12 |
  | pl_eng | a2_8l | 69.5 | 80.0 | 87.5 | **64.0** | 85.5 | 91.5 | 3.35 |
  | code | hybrid | 76.0 | 100.0 | 95.0 | **69.3** | 96.0 | 99.5 | 2.19 |
  | code | a2_8l | 76.5 | 100.0 | 97.5 | **69.3** | 96.5 | 99.5 | 1.71 |

- **Status:** MEASURED (derived from the R-11 dumps; `quality_eval.py --by-window` reproduces it).
- **What it settles:** the loss is **not flat**, so it is not "the weights are wrong by the same amount
  everywhere". At positions 10–49 the cache reproduces the reference next token 85–97.5 % of the time; past
  position 50 that falls to 57–69 % in every single configuration. Whatever the cache does wrong initially
  (~10–15 points) is **amplified by the shared state** as the sequence grows.
- **Why the early window is the best, not the worst:** the reference prefills at B=1 and the cache at B=4
  (protocol v3), so the prefill boundary is the noisiest place — yet positions 10–49 score highest. Batching
  is therefore not what produces the decay, and `--no-batch-prefill` (v4) can at most move a constant offset.
- **The ranking is nearly right, the ordering is not:** the reference token stays inside the cache's top-20
  for 91.5–99.5 % of positions, and a median |Δlogit| of 1.7–4.8 reorders the head of the distribution. This
  is the signature of a large but structured perturbation, not of garbage logits.
- **Mechanism this points at:** KV is re-quantised to int8 per 4-element group on every token
  (`q4_quantize_kv_head_i8`, `src/qwen4_moe_runtime.hpp`), in both paths and with no flag, and the DeltaNet
  state is FP16 (`dn_state`, hard-coded `uint16`). Both are shared, both are *feedback* channels: a small
  difference in a hidden state lands in a coarser KV entry, which feeds a larger difference into the next
  token. That is how a 10-point per-token packing error becomes a 35-point error by position 200, and it
  explains why turning off the 1-bit sieve or the Q4_0 HC path (per-token perturbations of similar size, not
  amplifiers) recovered under 8 % of the gap.
- **What it does not say:** it does not identify the amplifier. Separating KV from the recurrent state needs
  code — a KV-precision switch and `--dn-state fp32` — neither of which exists in this build.
- **Consequence for the product claim:** the cache is usable-ish for *short* generations and not for long
  ones. "~87–97 % top-1 for the first 50 generated tokens, ~60 % beyond" is a far more useful sentence than
  "62.5 %", and it is what the retirement note says instead of a single average.

## R-20 · Determinism audit — bit-reproducible, except the B=4 prefill
- **Value (cache hybrid, same replay script, same prompt, 5 positions dumped, N100, 2026-12-20):**

  | conditions | two runs of the same configuration, per-position abs dlogit | verdict |
  |---|---|---|
  | 4 threads, batched B=4 prefill | 0.154, **1.059**, 0.649, 0.633, 0.385 | **not reproducible** |
  | 1 thread, batched B=4 prefill | 0.000, 0.000, 0.000, 0.000, 0.000 | bit-identical |
  | 4 threads, `--no-batch-prefill` (B=1) | 0.000, 0.000, 0.000, 0.000, 0.000 | bit-identical |
  | 1 thread vs 4 threads (B=4) | 0.949, 0.319, 0.573, 0.863, 0.149 | thread count is a numeric variable |
  | 1 thread vs 4 threads (B=1) | 1.357, 0.126, 0.346, 0.056, 0.330 | same |
  | B=4 vs B=1 prefill (both 1 thread) | 0.079, 0.623, 0.042, 0.239, 0.346 | prefill batching is a numeric variable |
  | cache (1 thread, B=1) vs native dump | top-1 2/5, ≥0.29 on the first position | with everything matched, the gap is **real, not noise** |

- **Status:** MEASURED (2026-12-20). The earlier provisional wording ("the engine is not bit-reproducible")
  was **too strong and is withdrawn**: the engine is exactly reproducible at 1 thread, and at 4 threads as
  long as the batched prefill is off. The single nondeterministic component is the **CPU batched B=4 prefill
  path used together with more than one thread**.
- **The hypothesis in the first version was falsified by the logs:** both compared runs preloaded
  `144/256` hot experts with the same `[HOT-PROFILE]` and no `[MEM-GUARD]` capping, so residency is not the
  cause. The cause is inside the batched prefill scheduling.
- **Consequences for the protocol (this is why the entry matters):**
  1. `--no-batch-prefill` is not cosmetic. Protocol v4 (commit `0013`) makes the gate reproducible; protocol
     v3, under which R-11 was measured, ran the cache with 4 threads *and* B=4 prefill, i.e. on the
     nondeterministic path. The exact R-11 figures can move by the observed re-run spread (~2 points of
     top-1: 60.50 vs 62.50 for the same hybrid baseline); the verdict cannot, because the gap is 32.5
     points and the noise is ~1 logit against a 1.7–4.8 logit signal (R-19).
  2. Any future comparison must fix both variables explicitly: **`--threads N --no-batch-prefill`**, the
     same N on both sides. A run at 1 thread compared with a run at 4 threads measures the thread count.
  3. The cleanest setting for a hard measurement is `--threads 1 --no-batch-prefill` (bit-exact, ~4× slower);
     `--threads 4 --no-batch-prefill` is bit-exact too and is what the gate uses.
- **Still open, and not needed for the closure:** the batched prefill is nondeterministic, which also means a
  *single* generation is not repeatable run to run at default settings. Worth a bug entry in any successor
  project; it does not affect the X3 verdict.

## R-16 · Gate G1 verdict of record — X3: the cache format is retired
- **Verdict:** **X3 · RETIRE**, by the rule fixed in `CLOSING.md` §3 before any attribution was run.
- **Evidence chain:**
  1. Gate G1 failed: worst 62.50 % top-1 / KL 3.063 against a pre-committed 95 % / 0.05 bar (R-11).
  2. No single stage explains it: the best variant recovers +2.50 points, **7.7 % of the 32.5-point gap**,
     below the 20 % floor (R-18). The two stages do not add, and KL/ppl barely move.
  3. The loss is **position-dependent**, which rules out "uniformly wrong weights" and points at an
     amplifier in the shared state (R-19).
  4. Robustness of the verdict: R-18 was measured asymmetrically and without matched prefill batching. For
     X3 to flip to X1 the symmetric re-run would have to more than double the recovery (from 7.7 % to
     ≥ 60 %) — the rule is applied on the number we have, and the caveat is recorded rather than used.
- **What is withdrawn:** `PRODUCT.md` §3's speed-first framing, the README's "11.4 tok/s" as a product
  headline, and any sentence implying Q4_K_M-class quality. The ~7.5 tok/s `llama.cpp` comparison is
  withdrawn too, for the independent reason that it has no `RESULTS.md` entry and cannot be reproduced
  (R-17 N/A pending preflight).
- **What survives:** the tokenizer fast path (DEE-113), the measurement rig (`quality_eval.py`,
  `gate_g1.sh`, `gate_attrib.sh`, the JSONL dump, the model-free test suite), and this negative result.
- **Reopen only if:** (a) KV and DeltaNet state precision become configurable and the R-19 decay is shown to
  be the amplifier; (b) target hardware reaches ≥ 50 GB/s so the compute side matters again; (c) the A2
  packing is rebuilt and re-measured under v4 with matched prefill.

## R-21 · Native VNNI 1-barrier dynamic MoE pool, linear-stream HC `w_up`, and `Q4_0_SoA_tiled8` (commit `503f275`)
- **Status:** `MEASURED` (2026-12-22, `cooling_profile=external_fan`, `dTh=0`, `main` fast-forward merge from `feat/native-vnni-soatiled8-pool`).
- **Changes verified:**
  1. `src/qwen4_moe_runtime.hpp` + `src/kernel_gguf_qk.hpp` (`gemv_ggml_vnni_preq_1t`): replaced 27 sequential OpenMP forks/layer (`1080/tok`) and 18 redundant `mixed_x` quantizations/layer (`720/tok`) in `--native` MoE with a **1-barrier dynamic 9-expert pool** (`schedule(dynamic, 1)`, single `mixed_x` quantize/layer, deterministic `0..8` reduction).
  2. `src/qwen4_kernels.hpp`: converted native `Q8_0` `qwen4_hc_mix` `w_up` loop to **64-d tiled linear streaming**, eliminating `557 KiB` cross-branch stride jumps.
  3. `src/kernel_gguf_qk.hpp` + `tests/kernel_numeric.test.cpp`: ported 64B-aligned 8-row **`Q4_0_SoA_tiled8`** (`d = vmax / -8.0f`) with unit parity test (`rel err = 2.46e-07`, `PASS`).
- **Measured results:**

| Metric / Gate | Baseline (`3fc6f56` / `db8f1d7`) | Commit `503f275` | Status |
|---|---:|---:|---|
| `ctest` model-free suite (`build/`) | 8/8 PASS | **8/8 PASS** (`Q4_0_SoA_tiled8` `rel err 2.46e-07`) | `MEASURED` |
| `--native` MoE (`4T PASSIVE`, 30 tok `en_tech`, warm) | `277.2 ms/tok` (`2.07 tok/s`) | **`176.6 ms/tok` (`1.57×` faster MoE; `2.46 tok/s`, `+18.8%`)** | `MEASURED` |
| `--native` 30-tok logit parity vs `3fc6f56` (`quality_eval.py`) | Reference | **`100.00%` top-1, `100.00%` top-20, `KL = 0.00000`, `PPL_rat = 1.0000`** | `MEASURED` |
| `--native` `3T ACTIVE` (`en_tech`: 200-tok replay / 30-tok gen) | — | **`3.70 tok/s` replay (`54.1 s`) / `3.87 tok/s` avg (`5.78 tok/s` BEST)** (`dense 91.8 + hc 26.7 + moe 133.8 + lm 4.4 ms`) | `MEASURED` |
| **Gate G1 `en_tech` (200 tok vs `g1_work/native_en_tech.jsonl`)** | `97.50%` / `KL 0.04837` | **`97.50%` top-1, `KL = 0.04837`, `PPL_rat = 1.0335`** (bit-exact with `db8f1d7`) | **`MEASURED` (`PASS`)** |
| *Reverted experiment:* `Q4_0_SoA_tiled8` on 80 HC gates in `--native` | `hc 26.7 ms`, `3.87 tok/s` | `hc 15.4 ms` (`1.73×`), `4.51 tok/s`, **but Gate G1 FAIL 3/3** (`en_tech 85.5%/KL 0.222`, `pl_eng 84.5%/KL 0.513`, `code 89.5%/KL 0.059`) | **`FALSIFIED` (reverted)** |

- **Caveat:** Measured with `cooling_profile=external_fan`; sustained `stock_closed` (6 W PL1 without external fan) remains `PENDING`.

---

## What is deliberately absent

- Any number without a reproduction command.
- Any "should be faster" without an on-device measurement.
- Any comparison against `llama.cpp` — until DEE-101b lands.
