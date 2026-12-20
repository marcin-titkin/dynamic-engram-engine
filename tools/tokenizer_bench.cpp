// PM ticket DEE-113: tokenizer throughput benchmark.
//
// Compares the reference (pre-optimisation) encoder with the current one on the same synthetic
// vocab and text, and verifies that both produce identical token IDs. No model file is required.
//
// Usage: dynamic_engram_tokenizer_bench [megabytes]

#include "tokenizer_reference.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using Clock = std::chrono::steady_clock;

static double ms_since(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

int main(int argc, char **argv) {
    const double mb = (argc > 1) ? std::atof(argv[1]) : 4.0;

    n100::GgufModelFile tok;
    tokref::build_synthetic_vocab(tok, tokref::VocabOptions{30000, true, false});
    const std::string text = tokref::synthetic_text(static_cast<std::size_t>(mb * 1024.0 * 1024.0));
    const double mib = static_cast<double>(text.size()) / 1048576.0;

    std::printf("vocab=%zu merges=%zu corpus=%.2f MiB\n", tok.vocab.size(), tok.merge_ranks.size(), mib);

    std::vector<int32_t> ref;
    double best_ref = 1e9;
    for (int r = 0; r < 3; ++r) {
        const auto t0 = Clock::now();
        ref = tokref::encode_legacy(tok, text);
        best_ref = std::min(best_ref, ms_since(t0));
    }

    std::vector<int32_t> fast;
    double best_fast = 1e9, best_cold = 1e9;
    for (int r = 0; r < 3; ++r) {
        const auto t0 = Clock::now();
        fast = tok.encode(text);
        best_fast = std::min(best_fast, ms_since(t0));
    }
    {
        // Cold-start cost: a fresh encoder with an empty piece cache.
        n100::GgufModelFile cold;
        tokref::build_synthetic_vocab(cold, tokref::VocabOptions{30000, true, false});
        const auto t0 = Clock::now();
        const auto ids = cold.encode(text);
        best_cold = ms_since(t0);
        if (ids != ref) std::printf("WARNING: cold run differs from reference\n");
    }

    const double chars_per_token = static_cast<double>(text.size()) / static_cast<double>(ref.size());
    std::printf("tokens=%zu (%.2f chars/token)\n", ref.size(), chars_per_token);
    std::printf("reference (string keys) : %8.1f ms  %6.2f MiB/s  %6.3f us/token\n",
                best_ref, mib / (best_ref / 1000.0), best_ref * 1000.0 / static_cast<double>(ref.size()));
    std::printf("current   (warm cache)  : %8.1f ms  %6.2f MiB/s  %6.3f us/token  speedup %.2fx  identical=%s\n",
                best_fast, mib / (best_fast / 1000.0), best_fast * 1000.0 / static_cast<double>(ref.size()),
                best_ref / best_fast, (fast == ref) ? "yes" : "NO");
    std::printf("current   (cold cache)  : %8.1f ms  %6.2f MiB/s  %6.3f us/token  speedup %.2fx\n",
                best_cold, mib / (best_cold / 1000.0), best_cold * 1000.0 / static_cast<double>(ref.size()),
                best_ref / best_cold);
    if (fast != ref) {
        std::printf("FAIL: token IDs differ from the reference encoder\n");
        return 1;
    }
    return 0;
}
