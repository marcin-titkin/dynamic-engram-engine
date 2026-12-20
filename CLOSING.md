# Closing the project honestly — a runbook

**Written 2026-12-20, before the attribution numbers exist.** That ordering is the point: this file fixes
*what evidence* and *which thresholds* will end the project, so the closing statement cannot be shaped
afterwards to fit whatever the last run happened to show. It is the same discipline Gate G1 used — the
verdict rule was written down before the measurement, which is why NARROW counts as a result and not as an
excuse.

The project is closed **honestly** when all five of these hold:

1. the decisive measurements exist (phase 0);
2. the thresholds were fixed in advance (phase 1);
3. every number in the repo is measured or withdrawn — no "unknown, blocking" left to rot (phase 2);
4. every open ticket is closed, withdrawn with a reason, or carried with an explicit reopen condition
   (phase 3);
5. a stranger with the same hardware can reproduce the negative result in about an hour (phase 4).

## 1. State of the evidence

| what | number | status |
|---|---|---|
| cache vs engine's own native path, teacher-forced, 200 positions | **worst 62.50 % top-1, KL 3.063** | MEASURED, gate failed (R-11) |
| what the cache buys | **≈3× decode, ≈8× prefill** (10.1–10.8 vs 3.3–3.6 tok/s) | MEASURED (R-15) |
| which stage costs the fidelity | unknown | **phase 0** |
| engine vs an independent implementation (`llama.cpp`) | unknown; the README's "~7.5 tok/s" has no `RESULTS.md` entry | **phase 0** |
| does the speed advantage over the best free alternative justify 24–38 points of fidelity? | **probably not** — see §1.1 | judgement, this file |

### 1.1 The comparison that decides the product question

The repo already claims `llama.cpp` hits ~7.5 tok/s on the same box with the same Q4_K_M (`PRODUCT.md` §3).
Against that anchor our headline "11.4 tok/s" is **≈1.5×, not 3×** — the 3× only appears when the reference
is our own native path (3.4 tok/s), which is itself slower than `llama.cpp`. A 1.5× speed advantage bought
with 24–38 points of top-1 is not a product; a 3× advantage over something we wrote badly is not a
measurement of anything. Either the anchor is confirmed (§2.2) and the speed claim collapses to "1.5× for a
third of the fidelity", or the anchor is wrong and it must be withdrawn from §3. Both outcomes are closures.

## 2. Phase 0 — the two measurements that must exist first

### 2.1 Attribution (~20–40 min, no rebuild, reuses `g1_work`)

```bash
export MODEL=~/modele/Qwen4-35B-A3B/UD-Q4_K_M/Qwen4-35B-A3B-UD-Q4_K_M-00001-of-00002.gguf
export ENGRAM=~/modele/Qwen4-35B-A3B/engram/Qwen4-35B-A3B-engram-Q8_0.gguf_file
./tools/gate_attrib.sh --work ./g1_work --cache hybrid --threads 4     # then --cache a2_8l
```

Produces `g1_work/attrib_<cache>/` with one row per variant (baseline, `--sieve-k 250000`, `--exact-q8-hc`,
both). Record the table in `RESULTS.md` as **R-18** whether or not it flatters the project.

### 2.2 Independent anchor (~20 min)

The whole of R-11 is relative to our own `--native` path. A reviewer is entitled to ask whether the 30-point
gap is the cache or the engine. One `llama.cpp` reference dump settles it (this is DEE-101c, promoted from
"later" because the closing statement depends on it):

```bash
# same prompt, same 200 tokens, temp 0
./llama-cli -m "$MODEL" -p "$(cat g1_work/prompt_en_tech.txt)" -n 200 --temp 0 \
    --save-all-logits --logits-file /tmp/lcpp_en_tech.jsonl
python3 tools/quality_eval.py --compare /tmp/lcpp_en_tech.jsonl g1_work/native_en_tech.jsonl \
    --topn 20 --skip-ref 0 --max-pos 199
```

Record as **R-17**. If `--native` is itself ≥ 5 points below `llama.cpp`, then G0 = 95 − 62.5 must be
recomputed against `llama.cpp`, and the closing claim narrows from "the cache costs 32 points" to "the engine
costs N points, of which the cache is M". Do not skip this step to make the story simpler.

## 3. Phase 1 — the decision rule, fixed now

Let **G0 = 32.5 points** (95 − 62.5, worst case) and **ΔR** = the top-1 recovered by the best single
attribution variant, both measured on the same replay scripts that produced R-11.

| outcome | condition | action | what the project says |
|---|---|---|---|
| **X1 · FIX** | ΔR ≥ 60 % of G0 (worst case ≥ **82 %** top-1) | one focused sprint on that single stage (DEE-116 or its equivalent), one re-run of `gate_g1.sh`, then apply this table again — **once**, not in a loop | "the cache is one bug away from the gate" |
| **X2 · PARK** | 20 % ≤ ΔR < 60 % (worst case 69–82 % top-1) | no sprint; the cache stays behind its flag with the measured cost in the docs, the layout is not developed further | "the cache is a documented speed/fidelity trade, not a quality-preserving path" |
| **X3 · RETIRE** | ΔR < 20 % for every variant *and* for the combination | delete the cache path from the default flow (keep the format code and its tests as the negative result), rewrite §3 around aperture instead of speed | "the cache format does not work; here is the evidence" |

Ties and surprises:

- If the combination recovers far more than either variant alone, the losses are additive and X2 applies to
  the *set*, not to one stage — say so explicitly instead of picking the flattering single number.
- If `--sieve-k 250000` alone recovers ≥ 60 %, that is the cheapest possible fix (DEE-116) and X1 applies.
- If the numbers are non-monotonic or noisy (variants worse than baseline), stop: the harness is not
  trustworthy and nothing else in this file may be used until it is. Re-run once with `--threads 4` on a
  quiet machine, then decide.

## 4. Phase 2 — what gets written, per outcome

Every outcome ends with the same three artefacts, differing only in verdict:

1. **`RESULTS.md`** — R-16 (verdict of record, one paragraph, the table, the rule from §3 quoted);
   R-17 (anchor); R-18 (attribution). R-11's status line changes from "FAILED / NARROW" to "FAILED / closed
   by R-16".
2. **`CLOSING.md`** — this file gains a verdict section at the top (≤ 15 lines, written for someone who will
   never read `RESULTS.md`): what was built, what it does, what it costs, what is withdrawn, what survives.
3. **`README.md`** — a two-line status banner directly under the title, since every other section is now
   historical: *"Status 2026-12-20: quality gate failed (R-11), closed with verdict X in CLOSING.md. The
   tokenizer fast path and the test/harness suite are the parts that survive."*

Additionally, §3 of `PRODUCT.md` must lose or source the `llama.cpp` comparison, and §4.5/§3 of the same file
must stop saying "we do not know what we lose" — we do know.

## 5. Phase 3 — the ticket ledger

Nothing may stay "open, blocking" after the closure. Three buckets only:

**Closed by this work:** DEE-101, 101b, 102, 103, 104, 108, 113, 114.

**Withdrawn, with the reason stated in `PRODUCT.md`:**

- **DEE-105** (MoE threading, 32 → 18 ms) — withdrawn *for the N100 target*: the decode path is already at
  13.0 GB/s of DRAM traffic, i.e. at the bandwidth wall, so a faster GEMV changes prefill latency only.
  Reopens if the target hardware has real bandwidth (≥ 50 GB/s).
- **DEE-109** (roof re-measurement on a non-L3-resident matrix) — withdrawn: it existed to size a speed
  claim the project is no longer making.
- **DEE-106 / DEE-107** (cache checksums, `mlock` and a memory budget) — withdrawn from the roadmap; they are
  hardening for a format that X3 retires and X2 stops developing. Carried as a single line in "Reopen if",
  below.

**Carried forward as a separate effort (with reopen conditions):**

- The tokenizer fast path (DEE-113) — independent of the cache, quality-neutral, 6–19×, tested. It can be
  merged on its own and used by anything that talks to a GGUF tokenizer.
- The measurement rig — `quality_eval.py`, `gate_g1.sh`, `gate_attrib.sh`, the JSONL dump, the numeric kernel
  tests. This is the reusable part: anyone doing quantisation work on this engine starts here.
- **Reopen the cache work only if** one of these becomes true: (a) target hardware reaches ≥ 50 GB/s of
  bandwidth, so the compute side stops being irrelevant; (b) the format is rebuilt without the 1-bit
  `lm_head` sieve *and* without the dense A2 packing of layers 0–3 (X3 says both are implicated before a
  rewrite is justified); (c) a spec-level fix for the SmoothQuant scales lands upstream.

## 6. Phase 4 — archive mechanics

1. Final package: patches from `e4620d4`, an `APPLY.md` that leads with the verdict rather than the features,
   the tree archive, `SHA256SUMS`, one zip — and the build re-verified from a clean clone (`git am` all
   patches, `cmake`, `ctest` 8/8). A closure package that does not build is not a closure.
2. `git tag -a narrow-2026-12 -m "Gate G1 failed; verdict in CLOSING.md"` on the final commit, and leave the
   branch as-is (do not force-push history away — the failed runs are part of the result).
3. A `REPRODUCE.md` (or a section in `CLOSING.md`) with three commands and the expected output: build the
   cache, run `gate_g1.sh`, read the same 62–77 % / KL 0.5–3.1. Someone must be able to confirm the negative
   result without reading 400 lines of justification.
4. `RESULTS.md` keeps its withdrawn entries (R-14, the free-running protocol) visible at the top of its
   history rather than deleted: a failed protocol that is documented is worth more than one that is erased.

## 7. What is explicitly *not* part of closing

- Any further throughput work on this hardware. There is nothing to win: the engine is at the memory wall and
  the only remaining lever is fewer bytes per token, which is exactly the fidelity that failed.
- A new model, a new cache format, a server, batching, tool-calling.
- Rewriting history so the failed runs disappear. The value of this repository after closure is that the
  negative result is legible, reproducible and honest.

## 8. The one-sentence criterion

> The project is closed when someone who has never met the author can read the verdict in fifteen lines,
> reproduce the failure in an hour, and find every earlier claim either measured or explicitly withdrawn —
> and when the parts that survive (tokenizer, harness, tests) can be used without believing any of the rest.
