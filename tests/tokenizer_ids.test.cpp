// PM ticket DEE-113: differential test for the tokenizer fast path.
//
// The optimised encoder in src/qwen25_gguf_tokenizer.hpp must return exactly the token IDs of the
// reference implementation (tests/tokenizer_reference.hpp), case for case. The only intended
// difference is the broken-vocabulary behaviour: the reference drops input bytes when a listed
// special tag is missing from the vocab or when a merge result has no vocab entry, the optimised
// path preserves them.
//
// No model file is needed: the vocab/merge table is generated deterministically.

#include "tokenizer_reference.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool ok, const std::string &what) {
    std::printf("  %s %s\n", ok ? "[ ok ]" : "[FAIL]", what.c_str());
    if (!ok) ++g_failures;
}

// Rebuild the raw bytes a token stream covers, using the GPT-2 byte-level reverse map.
std::size_t covered_bytes(const n100::GgufModelFile &tok, const std::vector<int32_t> &ids) {
    static std::unordered_map<std::string, std::string> rev = [] {
        std::unordered_map<std::string, std::string> m;
        const auto &bs = tokref::byte_table();
        for (int b = 0; b < 256; ++b) m[bs[static_cast<std::size_t>(b)]] = std::string(1, static_cast<char>(b));
        return m;
    }();
    std::size_t total = 0;
    for (int32_t id : ids) {
        if (id < 0 || static_cast<std::size_t>(id) >= tok.vocab.size()) continue;
        const std::string &s = tok.vocab[static_cast<std::size_t>(id)];
        if (s.size() >= 2 && s.front() == '<' && s.back() == '>') { total += s.size(); continue; }  // special
        std::size_t i = 0;
        while (i < s.size()) {
            const unsigned char c0 = static_cast<unsigned char>(s[i]);
            std::size_t len = 1;
            uint32_t cp = c0;
            if ((c0 & 0xE0) == 0xC0) { len = 2; cp = static_cast<uint32_t>(c0 & 0x1F) << 6; }
            else if ((c0 & 0xF0) == 0xE0) { len = 3; cp = static_cast<uint32_t>(c0 & 0x0F) << 12; }
            else if ((c0 & 0xF8) == 0xF0) { len = 4; cp = static_cast<uint32_t>(c0 & 0x07) << 18; }
            for (std::size_t k = 1; k < len && i + k < s.size(); ++k)
                cp |= static_cast<uint32_t>(static_cast<unsigned char>(s[i + k]) & 0x3F) << (6 * (len - 1 - k));
            (void)cp;
            const auto it = rev.find(s.substr(i, len));
            total += (it == rev.end()) ? len : it->second.size();
            i += len;
        }
    }
    return total;
}

}  // namespace

int main() {
    std::printf("== tokenizer differential test (DEE-113) ==\n");

    // ---------------------------------------------------------------- 1. valid vocab, hard cases
    {
        std::printf("[1] same IDs as the reference encoder\n");
        n100::GgufModelFile tok;
        tokref::build_synthetic_vocab(tok);

        const std::vector<std::string> cases = {
            "",
            "a",
            " ",
            "\n",
            "\r\n\r\n",
            "hello world",
            "  leading and trailing  ",
            "it's a test, isn't it? we'd've said so",
            "Zażółć gęślą jaźń. ŁÓDŹ 2026!",
            "привет γειά 日本語 🙂🙃",
            "3.1415926535 42 0x1F 1,000,000",
            "a\nb\r\nc\td\ve\ff",
            "------------------------------------",
            "test@example.com https://example.org/a?b=c&d=e",
            "supercalifragilisticexpialidocioussupercalifragilisticexpialidocious",
            "1234567890",
            "   \n\n   ",
            "word. Word, word; word: word!",
            "<|im_start|>user\nhi<|im_end|>\n",
            "<|im_start|>assistant\n<think></think>ok<|im_end|>",
            "<|endoftext|>",
            "<think>",
            "</think>",
            "<|im_start|><|im_start|><|im_end|>",
            "text before <|im_start|> text after <|im_end|> tail",
            "'s 't 're 've 'm 'll 'd 'S 'T",
            "naïve café Ångström ﬁ",
            "\xe2\x80\x8b zero width space and \xc2\xa0 nbsp",
        };

        int mismatches = 0;
        for (const auto &c : cases) {
            const auto got = tok.encode(c);
            const auto want = tokref::encode_legacy(tok, c);
            if (got != want) {
                ++mismatches;
                std::printf("  [FAIL] case \"%.40s...\" got %zu ids, want %zu\n", c.c_str(), got.size(), want.size());
            }
        }
        check(mismatches == 0, "hard cases (" + std::to_string(cases.size()) + " inputs, 0 mismatches)");

        const std::string bulk = tokref::synthetic_text(200 * 1024, 0x1234ULL);
        const auto got = tok.encode(bulk);
        const auto want = tokref::encode_legacy(tok, bulk);
        check(got == want, "200 KiB synthetic corpus (" + std::to_string(got.size()) + " tokens) ID-identical");

        const auto again = tok.encode(bulk);
        check(again == got, "second encode of the same text is stable (piece cache hit path)");

        const auto diag = tok.token_diagnostics();
        check(diag.specials_active == diag.specials_declared, "all 5 special tags resolved in this vocab");
        check(diag.merges_bad_side == 0 && diag.merges_bad_result == 0, "merge table consistent");
        check(diag.merges_usable > 1000, "usable merges: " + std::to_string(diag.merges_usable));
        check(diag.bytes_without_token == 0, "no byte lost");
    }

    // ------------------------------------------- 2. special tag missing from vocab must not vanish
    {
        std::printf("[2] absent special tag is encoded as text, not dropped\n");
        n100::GgufModelFile tok;
        tokref::VocabOptions opt;
        opt.add_specials = false;   // <think> and friends are ordinary text here
        tokref::build_synthetic_vocab(tok, opt);

        const std::string text = "<think>abc";
        const auto legacy = tokref::encode_legacy(tok, text);
        const auto fixed = tok.encode(text);

        check(covered_bytes(tok, legacy) == 3, "reference loses 7 bytes: covered " +
                                                   std::to_string(covered_bytes(tok, legacy)) + " of 10");
        check(covered_bytes(tok, fixed) == text.size(), "fast path covers all 10 bytes");
        check(fixed.size() > legacy.size(), "fast path emits more tokens than the truncating reference");

        const auto diag = tok.token_diagnostics();
        check(diag.specials_active == 0, "no special tag is active in this vocab");
    }

    // ---------------------------------------- 3. merge rule without a vocab entry must not lose text
    {
        std::printf("[3] merge with a missing vocab entry keeps the children\n");
        n100::GgufModelFile tok;
        tokref::VocabOptions opt;
        opt.drop_merge_results = true;
        tokref::build_synthetic_vocab(tok, opt);

        // Text built from the word whose token was removed, so the loss is unambiguous.
        const std::string broken = tokref::drop_one_word_token(tok);
        std::string text;
        for (int i = 0; i < 200; ++i) { text += broken; text += ' '; }
        text += tokref::synthetic_text(8 * 1024, 0x99ULL);
        const auto fixed = tok.encode(text);
        const auto diag = tok.token_diagnostics();
        check(diag.merges_bad_result >= 1, "broken merge reported: " + std::to_string(diag.merges_bad_result) +
                                               " rule(s) with no vocab entry");
        check(covered_bytes(tok, fixed) == text.size(), "all " + std::to_string(text.size()) +
                                                            " bytes recovered despite the broken table");
        const auto legacy = tokref::encode_legacy(tok, text);
        check(covered_bytes(tok, legacy) < text.size(), "reference loses bytes on the same input (covered " +
                                                            std::to_string(covered_bytes(tok, legacy)) + ")");
    }

    // --------------------------------------------------------------- 4. token count sanity on plain text
    {
        std::printf("[4] token density on plain ASCII text\n");
        n100::GgufModelFile tok;
        tokref::build_synthetic_vocab(tok);
        const std::string text = "the quick brown fox jumps over the lazy dog. ";
        const auto ids = tok.encode(text);
        check(!ids.empty(), "non-empty output");
        const double chars_per_token = static_cast<double>(text.size()) / static_cast<double>(ids.size());
        check(chars_per_token >= 1.0, "chars/token = " + std::to_string(chars_per_token));
    }

    std::printf("== %s ==\n", g_failures == 0 ? "ALL PASS" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
