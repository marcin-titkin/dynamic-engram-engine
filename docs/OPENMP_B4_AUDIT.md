# OpenMP / B=4 Determinism Audit (Post-R-18)

## Observations
- `r1(4t)` vs `r2(4t)` on `CPU Batched B=4` (`--temp 0`): divergent logits (`|dlogit|` up to `1.0594` across the first 5 tokens; `17/200` tokens across the full replay).
- `--no-batch-prefill` (`B=1`):
  - `4t vs 4t`: `0.0000` across all 5 tokens (no race in decode itself).
  - `1t vs 1t`: `0.0000` across all 5 tokens.
  - `1t vs 4t`: deterministic divergence (`1.3566` at `pos=0` for `base` and `nosieve`; `0.7465` at `pos=1` for `--exact-q8-hc`).
- Combined mitigations (`1t`, `B=1`, `--exact-q8-hc`, `--sieve-k 250000`) vs `native`: `2/5` top-1, `3.24–3.37` logit error at `pos=1`.

## Relevant Code Locations
- `src/qwen4_moe_runtime.hpp`: `schedule(dynamic, 1)` loops (`2279`, `2805`, `2826`, `2840`, `3023`), `schedule(static, 1)` (`1443`), `build_cache_from_gguf` (`3500+`).
- `src/qwen4_kernels.hpp`: HC OpenMP parallel regions (`260`, `370`, `464`).
- `src/kernel_a2_4l_tile256.hpp`: A2-4L / A2-8L packing and GEMV OpenMP loops (`290`, `321`, `533`, `627`, `651`, `738`).
