// PM ticket DEE-101b: the JSONL logit dump must be consumable by tools/quality_eval.py.
//
// Writes two dumps with the same writer the CLI uses, then runs the real gate on them:
//   * identical dump vs itself -> gate passes (a diff against itself has zero error)
//   * jittered dump           -> gate fails (proves the numbers are actually compared)
// No model file needed, so this runs in CI next to the kernel tests.

#include "logit_dump_jsonl.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool ok, const std::string &what) {
    std::printf("  %s %s\n", ok ? "[ ok ]" : "[FAIL]", what.c_str());
    if (!ok) ++g_failures;
}

// Fake but deterministic logits: one clear winner, a long tail of plausible candidates.
std::vector<float> make_logits(int V, long pos, float jitter) {
    std::vector<float> l(static_cast<std::size_t>(V));
    for (int i = 0; i < V; ++i) {
        const double phase = static_cast<double>((i * 37 + pos * 101) % 997) / 997.0;
        l[static_cast<std::size_t>(i)] = static_cast<float>(6.0 * std::cos(phase * 6.283) - 0.01 * i);
    }
    if (jitter != 0.0f) {
        for (int i = 0; i < V; ++i) {
            const double r = std::sin(static_cast<double>(i * (pos + 3)) * 0.7);
            l[static_cast<std::size_t>(i)] += jitter * static_cast<float>(r);
        }
    }
    return l;
}

int32_t argmax(const std::vector<float> &l) {
    int32_t best = 0;
    for (std::size_t i = 1; i < l.size(); ++i) if (l[i] > l[static_cast<std::size_t>(best)]) best = static_cast<int32_t>(i);
    return best;
}

bool write_dump(const char *path, int V, int n_pos, float jitter, int topn) {
    std::FILE *fp = std::fopen(path, "w");
    if (!fp) return false;
    for (int pos = 0; pos < n_pos; ++pos) {
        const auto logits = make_logits(V, pos, jitter);
        if (!n100::write_logit_record(fp, pos, argmax(logits), logits.data(), V, topn)) { std::fclose(fp); return false; }
    }
    std::fclose(fp);
    return true;
}

int run_gate(const std::string &eval_py, const std::string &a, const std::string &b, std::string &out) {
    const std::string cmd = "python3 '" + eval_py + "' --compare '" + a + "' '" + b + "' 2>&1";
    std::FILE *p = popen(cmd.c_str(), "r");
    if (!p) return -1;
    char buf[512];
    while (std::fgets(buf, sizeof(buf), p)) out += buf;
    const int rc = pclose(p);
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

}  // namespace

int main() {
    std::printf("== logit dump -> quality gate integration (DEE-101b) ==\n");

    // tools/quality_eval.py relative to this source file (tests/..)
    std::string src = __FILE__;
    const std::size_t slash = src.find_last_of('/');
    const std::string root = (slash == std::string::npos) ? "." : src.substr(0, slash) + "/..";
    const std::string eval_py = root + "/tools/quality_eval.py";

    const int V = 256, n_pos = 32, topn = 20;
    const std::string file_a = "logit_dump_selftest_a.jsonl";
    const std::string file_b = "logit_dump_selftest_b.jsonl";

    check(write_dump(file_a.c_str(), V, n_pos, 0.0f, topn), "wrote 32 records with the shared writer");
    check(write_dump(file_b.c_str(), V, n_pos, 0.45f, topn), "wrote the jittered twin");

    // 32 lines, one JSON object each, ascending "pos"
    {
        std::FILE *fp = std::fopen(file_a.c_str(), "r");
        int lines = 0, pos_ok = 1;
        char buf[4096];
        while (fp && std::fgets(buf, sizeof(buf), fp)) {
            long pos = -1;
            if (std::sscanf(buf, "{\"pos\":%ld", &pos) != 1 || pos != lines) pos_ok = 0;
            ++lines;
        }
        if (fp) std::fclose(fp);
        check(lines == n_pos, "line count = " + std::to_string(lines));
        check(pos_ok == 1, "pos field is 0..N-1 in order");
    }

    std::string out;
    const int rc_same = run_gate(eval_py, file_a, file_a, out);
    check(rc_same == 0, "gate passes a dump against itself (exit " + std::to_string(rc_same) + ")");
    check(out.find("PASS") != std::string::npos, "gate prints PASS for identical dumps");

    out.clear();
    const int rc_jit = run_gate(eval_py, file_a, file_b, out);
    check(rc_jit == 1, "gate fails the jittered dump (exit " + std::to_string(rc_jit) + ")");
    check(out.find("FAIL") != std::string::npos, "gate prints FAIL for the jittered dump");
    std::printf("%s", out.c_str());

    std::remove(file_a.c_str());
    std::remove(file_b.c_str());

    std::printf("== %s ==\n", g_failures == 0 ? "ALL PASS" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
