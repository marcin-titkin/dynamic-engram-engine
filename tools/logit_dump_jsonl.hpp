#pragma once
// PM ticket DEE-101b: JSONL writer for per-token top-N logits.
//
// One record per committed token, in the schema tools/quality_eval.py reads:
//     {"pos": 0, "next_id": 1234, "topk": [[id, logit], ...]}
// "topk" is sorted descending by logit (ties broken by ascending token id so two runs of the same
// engine are byte-identical), and "next_id" is the token the engine actually emitted at that step.
//
// Kept in its own header so the format can be exercised by a test without a 23 GB model file.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

namespace n100 {

// Writes one record. Returns false when the write failed (disk full, closed stream).
inline bool write_logit_record(std::FILE *fp, long pos, int32_t chosen, const float *logits, int V, int topn) {
    if (!fp || !logits || V <= 0) return false;
    const int n = std::clamp(topn, 1, 64);
    std::vector<std::pair<float, int32_t>> cand;
    cand.reserve(static_cast<std::size_t>(V) / 8 + 16);
    for (int i = 0; i < V; ++i) if (logits[i] > -1e8f) cand.push_back({logits[i], i});
    const std::size_t k = std::min<std::size_t>(cand.size(), static_cast<std::size_t>(n));
    std::partial_sort(cand.begin(), cand.begin() + static_cast<std::ptrdiff_t>(k), cand.end(),
                      [](const auto &a, const auto &b) {
                          if (a.first != b.first) return a.first > b.first;
                          return a.second < b.second;
                      });
    if (std::fprintf(fp, "{\"pos\":%ld,\"next_id\":%d,\"topk\":[", pos, static_cast<int>(chosen)) < 0) return false;
    for (std::size_t i = 0; i < k; ++i) {
        if (std::fprintf(fp, "%s[%d,%.6f]", (i == 0 ? "" : ","), static_cast<int>(cand[i].second),
                         static_cast<double>(cand[i].first)) < 0) return false;
    }
    if (std::fprintf(fp, "]}\n") < 0) return false;
    std::fflush(fp);
    return true;
}

}  // namespace n100
