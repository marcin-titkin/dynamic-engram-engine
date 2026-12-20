#pragma once
// Reference (pre-optimisation) tokenizer used as a differential oracle by
// tests/tokenizer_ids.test.cpp and as the baseline in tools/tokenizer_bench.cpp.
//
// It is a verbatim copy of the string-keyed algorithm that shipped before PM ticket DEE-113,
// including its quirks, so that the optimised encoder in src/qwen25_gguf_tokenizer.hpp can be
// proved to produce the exact same token IDs.

#include "qwen25_gguf_tokenizer.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace tokref {

// GPT-2 byte -> unicode mapping (the optimised class keeps this table private).
inline std::array<std::string, 256> byte_sym() {
    auto u8 = [](uint32_t cp) {
        std::string s;
        if (cp < 0x80) s.push_back(static_cast<char>(cp));
        else if (cp < 0x800) {
            s.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            s.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        return s;
    };
    bool direct[256]{};
    for (int b = 33; b <= 126; ++b) direct[b] = true;
    for (int b = 161; b <= 172; ++b) direct[b] = true;
    for (int b = 174; b <= 255; ++b) direct[b] = true;
    uint32_t extra = 256;
    std::array<std::string, 256> out;
    for (int b = 0; b < 256; ++b) out[static_cast<std::size_t>(b)] = u8(direct[b] ? static_cast<uint32_t>(b) : extra++);
    return out;
}

inline const std::array<std::string, 256> &byte_table() {
    static const std::array<std::string, 256> t = byte_sym();
    return t;
}

// Deterministic xorshift so the test and the benchmark build the identical vocab.
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed ? seed : 1) {}
    uint64_t next() {
        uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }
    int below(int n) { return static_cast<int>(next() % static_cast<uint64_t>(n)); }
};

struct VocabOptions {
    int word_types = 4000;
    bool add_specials = true;     // put <|im_start|>, <|im_end|>, <|endoftext|>, <think>, </think> in the vocab
    bool drop_merge_results = false;  // deliberately break the merge table (result missing from vocab)
};

// Remove one ordinary word token from the vocab while keeping every merge rule that builds it:
// the resulting table is "broken" exactly like a truncated GGUF, and the rule that yields the
// missing symbol is the one a silent-drop implementation trips over.
inline std::string drop_one_word_token(n100::GgufModelFile &tok) {
    for (const auto &w : tok.vocab) {
        if (w.size() < 6) continue;
        bool ascii = true;
        for (char c : w) if (c < 'a' || c > 'z') { ascii = false; break; }
        if (!ascii) continue;
        auto it = tok.token_to_id.find(w);
        if (it == tok.token_to_id.end()) continue;
        tok.token_to_id.erase(it);
        return w;
    }
    return {};
}

// Build a byte-level BPE table of realistic shape: 256 byte tokens, merged word tokens, and the
// rule set that constructs them. No GGUF file needed, so the check runs on any CI machine.
inline void build_synthetic_vocab(n100::GgufModelFile &tok, const VocabOptions &opt = {}) {
    const auto &bs = byte_table();
    int32_t next_id = 0;
    tok.vocab.clear();
    tok.token_to_id.clear();
    tok.merge_ranks.clear();
    for (int b = 0; b < 256; ++b) {
        tok.vocab.push_back(bs[static_cast<std::size_t>(b)]);
        tok.token_to_id[bs[static_cast<std::size_t>(b)]] = next_id++;
    }

    Rng rng(0xC0FFEEULL);
    const char *letters = "eeeeeeeeettttttaaaaaooooiiiiinnnsssshhhhhrrrrddddllllcccuuummmwwffggyyppbbvvkjxqz";
    const int nletters = static_cast<int>(std::strlen(letters));
    // A few multi-byte UTF-8 types: Polish, Greek, Cyrillic, CJK, emoji.
    const char *exotic[] = {"zażółć", "gęślą", "jaźń", "ŁÓDŹ", "привет", "γειά", "日本語", "🙂🙃",
                            "naïve", "café", "Ångström", "ﬁ"};
    const int n_exotic = static_cast<int>(sizeof(exotic) / sizeof(exotic[0]));

    std::vector<std::string> words;
    words.reserve(static_cast<std::size_t>(opt.word_types));
    for (int i = 0; i < opt.word_types; ++i) {
        if (i < n_exotic) { words.emplace_back(exotic[i]); continue; }
        std::string w;
        const int len = 3 + rng.below(10);
        for (int c = 0; c < len; ++c) w.push_back(letters[rng.below(nletters)]);
        words.push_back(std::move(w));
    }

    int32_t next_rank = 0;
    for (const auto &w : words) {
        std::string sym = bs[static_cast<unsigned char>(w[0])];
        for (std::size_t i = 1; i < w.size(); ++i) {
            const std::string &right = bs[static_cast<unsigned char>(w[i])];
            const std::string key = sym + " " + right;
            if (tok.merge_ranks.find(key) == tok.merge_ranks.end()) tok.merge_ranks[key] = next_rank++;
            sym += right;
            if (tok.token_to_id.find(sym) == tok.token_to_id.end()) {
                tok.token_to_id[sym] = next_id;
                tok.vocab.push_back(sym);
                ++next_id;
            }
        }
    }

    if (opt.drop_merge_results) {
        (void)drop_one_word_token(tok);
        // Remove one merged symbol from the vocab while keeping the rule that produces it:
        // exactly the broken-table case the fast path must survive without losing bytes.
        for (const auto &w : words) {
            if (w.size() < 4) continue;
            const auto it = tok.token_to_id.find(w);
            if (it == tok.token_to_id.end()) continue;
            tok.token_to_id.erase(it);
            break;
        }
    }

    if (opt.add_specials) {
        for (const char *sp : {"<|im_start|>", "<|im_end|>", "<|endoftext|>", "<think>", "</think>"}) {
            if (tok.token_to_id.find(sp) == tok.token_to_id.end()) {
                tok.token_to_id[sp] = next_id;
                tok.vocab.push_back(sp);
                ++next_id;
            }
        }
    }
}

// Deterministic Zipf-like text over the synthetic word list.
inline std::string synthetic_text(std::size_t bytes, uint64_t seed = 0x5EEDULL, int word_types = 4000) {
    // Rebuild the same word list the vocab used, so most words are encodable in few tokens.
    Rng rng(0xC0FFEEULL);
    const char *letters = "eeeeeeeeettttttaaaaaooooiiiiinnnsssshhhhhrrrrddddllllcccuuummmwwffggyyppbbvvkjxqz";
    const int nletters = static_cast<int>(std::strlen(letters));
    const char *exotic[] = {"zażółć", "gęślą", "jaźń", "ŁÓDŹ", "привет", "γειά", "日本語", "🙂🙃",
                            "naïve", "café", "Ångström", "ﬁ"};
    const int n_exotic = static_cast<int>(sizeof(exotic) / sizeof(exotic[0]));
    std::vector<std::string> words;
    words.reserve(static_cast<std::size_t>(word_types));
    for (int i = 0; i < word_types; ++i) {
        if (i < n_exotic) { words.emplace_back(exotic[i]); continue; }
        std::string w;
        const int len = 3 + rng.below(10);
        for (int c = 0; c < len; ++c) w.push_back(letters[rng.below(nletters)]);
        words.push_back(std::move(w));
    }

    Rng t(seed);
    std::string out;
    out.reserve(bytes + 128);
    int col = 0;
    while (out.size() < bytes) {
        const double u = static_cast<double>(t.below(1000000) + 1) / 1000000.0;
        const int idx = std::min(word_types - 1, static_cast<int>(u * u * static_cast<double>(word_types)));
        const std::string &w = words[static_cast<std::size_t>(idx)];
        out += w;
        col += static_cast<int>(w.size());
        if (t.below(100) < 12) { out += (t.below(3) == 0) ? ". " : ", "; col += 2; }
        else out += ' ';
        if (col > 78) { out += '\n'; col = 0; }
    }
    return out;
}

// Verbatim pre-DEE-113 encoder: std::string symbols, "left right" merge keys, erase-based splice,
// silent byte loss when a listed special tag is not in the vocab.
inline std::vector<int32_t> encode_legacy(const n100::GgufModelFile &tok, const std::string &text) {
    const auto &bs = byte_table();
    std::vector<int32_t> ids;
    static const char *SPECIALS[5] = {"<|im_start|>", "<|im_end|>", "<|endoftext|>", "<think>", "</think>"};

    auto encode_piece = [&](const std::string &piece) {
        if (piece.empty()) return;
        std::vector<std::string> syms;
        syms.reserve(piece.size());
        for (unsigned char ch : piece) syms.push_back(bs[ch]);
        while (syms.size() >= 2) {
            int32_t best_rank = 0x7FFFFFFF;
            std::size_t best_idx = syms.size();
            for (std::size_t i = 0; i + 1 < syms.size(); ++i) {
                std::string pair = syms[i] + " " + syms[i + 1];
                auto it = tok.merge_ranks.find(pair);
                if (it != tok.merge_ranks.end() && it->second < best_rank) {
                    best_rank = it->second;
                    best_idx = i;
                }
            }
            if (best_idx == syms.size()) break;
            syms[best_idx] += syms[best_idx + 1];
            syms.erase(syms.begin() + static_cast<std::ptrdiff_t>(best_idx + 1));
        }
        for (const auto &s : syms) {
            auto it = tok.token_to_id.find(s);
            if (it != tok.token_to_id.end()) ids.push_back(it->second);
        }
    };

    std::size_t pos = 0;
    while (pos < text.size()) {
        bool matched_special = false;
        for (const char *sp : SPECIALS) {
            const std::size_t slen = std::strlen(sp);
            if (text.compare(pos, slen, sp) == 0) {
                auto it = tok.token_to_id.find(sp);
                if (it != tok.token_to_id.end()) ids.push_back(it->second);
                pos += slen;
                matched_special = true;
                break;
            }
        }
        if (matched_special) continue;

        std::size_t next_sp = text.size();
        for (const char *sp : SPECIALS) {
            const std::size_t found = text.find(sp, pos);
            if (found != std::string::npos && found < next_sp) next_sp = found;
        }
        for (const auto &piece : n100::GgufModelFile::pretokenize_qwen_segment(text, pos, next_sp)) encode_piece(piece);
        pos = next_sp;
    }
    return ids;
}

}  // namespace tokref
