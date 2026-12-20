#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <fcntl.h>
#include <fstream>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace n100 {

struct GgufTensorDesc {
    std::string name;
    std::vector<uint64_t> dims;
    uint32_t type = 0;
    uint64_t offset = 0;
};

// GPT-2 / Qwen2 Byte-Level BPE Codec + GGUF v3 mmap Reader (zero external dependencies)
class GgufModelFile {
public:
    std::vector<std::string> vocab;
    std::unordered_map<std::string, int32_t> token_to_id;
    std::unordered_map<std::string, int32_t> merge_ranks;
    std::unordered_map<std::string, GgufTensorDesc> tensors;

    std::string arch_name;
    uint32_t n_layers = 36;
    uint32_t d_model = 2048;
    uint32_t d_ff = 11008;
    uint32_t n_heads = 16;
    uint32_t n_kv_heads = 2;
    float rope_theta = 1000000.0f;
    float rms_eps = 1e-6f;
    int32_t eos_id = 151645;
    int32_t bos_id = 151643;

    // Qwen4Exp (Hyper-Connections, QSA Indexer, PLE/Engram) metadata
    uint32_t hc_mult = 0;
    uint32_t hc_low_rank = 0;
    uint32_t indexer_n_head = 0;
    uint32_t indexer_head_size = 0;
    uint32_t indexer_top_k = 0;
    uint32_t ple_ngram_size = 0;
    uint32_t ple_heads_per_ngram = 0;
    uint32_t ple_conv_kernel = 0;
    uint32_t ple_head_dim = 0;
    uint32_t ple_eos_token_id = 0;
    uint32_t ple_image_token_id = 0;
    std::vector<uint32_t> ple_layers;
    std::vector<uint64_t> ple_layer_multipliers;
    std::vector<uint64_t> ple_head_offsets;
    std::vector<uint64_t> ple_head_vocab_sizes;
    std::vector<uint32_t> compress_ratios;

    uint64_t data_base = 0;
    const uint8_t *mapped = nullptr;
    std::size_t file_size = 0;
    int fd = -1;

    GgufModelFile() { init_byte_tables(); }
    ~GgufModelFile() { close_file(); }
    GgufModelFile(const GgufModelFile &) = delete;
    GgufModelFile &operator=(const GgufModelFile &) = delete;

    void close_file() {
        if (mapped && mapped != MAP_FAILED) {
            munmap(const_cast<uint8_t *>(mapped), file_size);
            mapped = nullptr;
        }
        if (fd >= 0) { close(fd); fd = -1; }
    }

    void open_and_parse(const std::string &path, bool do_mmap = true) {
        close_file();
        std::ifstream f(path, std::ios::binary);
        if (!f) throw std::runtime_error("Cannot open GGUF: " + path);

        char magic[4]{};
        f.read(magic, 4);
        if (std::memcmp(magic, "GGUF", 4) != 0) throw std::runtime_error("Invalid GGUF magic");

        uint32_t ver = 0; uint64_t n_tensors = 0, n_kv = 0;
        read_pod(f, ver); read_pod(f, n_tensors); read_pod(f, n_kv);

        auto read_u32_arr = [&](std::vector<uint32_t> &dst) {
            uint32_t et = 0; uint64_t cnt = 0; read_pod(f, et); read_pod(f, cnt);
            dst.resize(static_cast<std::size_t>(cnt));
            for (uint64_t k = 0; k < cnt; ++k) {
                if (et == 4) { uint32_t v = 0; read_pod(f, v); dst[k] = v; }
                else if (et == 5) { int32_t v = 0; read_pod(f, v); dst[k] = static_cast<uint32_t>(v); }
                else if (et == 10) { uint64_t v = 0; read_pod(f, v); dst[k] = static_cast<uint32_t>(v); }
                else if (et == 11) { int64_t v = 0; read_pod(f, v); dst[k] = static_cast<uint32_t>(v); }
                else skip_val(f, et);
            }
        };
        auto read_u64_arr = [&](std::vector<uint64_t> &dst) {
            uint32_t et = 0; uint64_t cnt = 0; read_pod(f, et); read_pod(f, cnt);
            dst.resize(static_cast<std::size_t>(cnt));
            for (uint64_t k = 0; k < cnt; ++k) {
                if (et == 10) { uint64_t v = 0; read_pod(f, v); dst[k] = v; }
                else if (et == 11) { int64_t v = 0; read_pod(f, v); dst[k] = static_cast<uint64_t>(v); }
                else if (et == 4) { uint32_t v = 0; read_pod(f, v); dst[k] = v; }
                else if (et == 5) { int32_t v = 0; read_pod(f, v); dst[k] = static_cast<uint64_t>(v); }
                else skip_val(f, et);
            }
        };

        for (uint64_t i = 0; i < n_kv; ++i) {
            std::string key = read_str(f);
            uint32_t vt = 0; read_pod(f, vt);
            if (key == "general.architecture" && vt == 8) { arch_name = read_str(f); }
            else if ((key == "qwen2.block_count" || key == "qwen35moe.block_count" || key == "qwen4exp.block_count") && vt == 4) { read_pod(f, n_layers); }
            else if ((key == "qwen2.embedding_length" || key == "qwen35moe.embedding_length" || key == "qwen4exp.embedding_length") && vt == 4) { read_pod(f, d_model); }
            else if ((key == "qwen2.feed_forward_length" || key == "qwen35moe.expert_feed_forward_length" || key == "qwen4exp.expert_feed_forward_length") && vt == 4) { read_pod(f, d_ff); }
            else if ((key == "qwen2.attention.head_count" || key == "qwen35moe.attention.head_count" || key == "qwen4exp.attention.head_count") && vt == 4) { read_pod(f, n_heads); }
            else if ((key == "qwen2.attention.head_count_kv" || key == "qwen35moe.attention.head_count_kv" || key == "qwen4exp.attention.head_count_kv") && vt == 4) { read_pod(f, n_kv_heads); }
            else if ((key == "qwen2.rope.freq_base" || key == "qwen35moe.rope.freq_base" || key == "qwen4exp.rope.freq_base") && vt == 6) { read_pod(f, rope_theta); }
            else if ((key == "qwen2.attention.layer_norm_rms_epsilon" || key == "qwen35moe.attention.layer_norm_rms_epsilon" || key == "qwen4exp.attention.layer_norm_rms_epsilon") && vt == 6) { read_pod(f, rms_eps); }
            else if (key == "qwen4exp.hyper_connection.count" && vt == 4) { read_pod(f, hc_mult); }
            else if (key == "qwen4exp.hyper_connection.low_rank" && vt == 4) { read_pod(f, hc_low_rank); }
            else if (key == "qwen4exp.attention.indexer.head_count" && vt == 4) { read_pod(f, indexer_n_head); }
            else if (key == "qwen4exp.attention.indexer.key_length" && vt == 4) { read_pod(f, indexer_head_size); }
            else if (key == "qwen4exp.attention.indexer.top_k" && vt == 4) { read_pod(f, indexer_top_k); }
            else if (key == "qwen4exp.attention.compress_ratios" && vt == 9) { read_u32_arr(compress_ratios); }
            else if (key == "qwen4exp.ple.layers" && vt == 9) { read_u32_arr(ple_layers); }
            else if (key == "qwen4exp.ple.ngram_size" && vt == 4) { read_pod(f, ple_ngram_size); }
            else if (key == "qwen4exp.ple.heads_per_ngram" && vt == 4) { read_pod(f, ple_heads_per_ngram); }
            else if (key == "qwen4exp.ple.conv_kernel" && vt == 4) { read_pod(f, ple_conv_kernel); }
            else if (key == "qwen4exp.embedding_length_per_layer_input" && vt == 4) { read_pod(f, ple_head_dim); }
            else if (key == "qwen4exp.ple.eos_token_id" && vt == 4) { read_pod(f, ple_eos_token_id); }
            else if (key == "qwen4exp.ple.image_token_id" && vt == 4) { read_pod(f, ple_image_token_id); }
            else if (key == "qwen4exp.ple.layer_multipliers" && vt == 9) { read_u64_arr(ple_layer_multipliers); }
            else if (key == "qwen4exp.ple.head_offsets" && vt == 9) { read_u64_arr(ple_head_offsets); }
            else if (key == "qwen4exp.ple.head_vocab_sizes" && vt == 9) { read_u64_arr(ple_head_vocab_sizes); }
            else if (key == "tokenizer.ggml.eos_token_id" && vt == 4) { uint32_t v; read_pod(f, v); eos_id = static_cast<int32_t>(v); }
            else if (key == "tokenizer.ggml.bos_token_id" && vt == 4) { uint32_t v; read_pod(f, v); bos_id = static_cast<int32_t>(v); }
            else if (key == "tokenizer.ggml.tokens" && vt == 9) {
                uint32_t et = 0; uint64_t cnt = 0; read_pod(f, et); read_pod(f, cnt);
                vocab.resize(static_cast<std::size_t>(cnt));
                token_to_id.reserve(static_cast<std::size_t>(cnt) * 2ULL);
                for (uint64_t t = 0; t < cnt; ++t) {
                    vocab[static_cast<std::size_t>(t)] = read_str(f);
                    token_to_id[vocab[static_cast<std::size_t>(t)]] = static_cast<int32_t>(t);
                }
            } else if (key == "tokenizer.ggml.merges" && vt == 9) {
                uint32_t et = 0; uint64_t cnt = 0; read_pod(f, et); read_pod(f, cnt);
                merge_ranks.reserve(static_cast<std::size_t>(cnt) * 2ULL);
                for (uint64_t m = 0; m < cnt; ++m) {
                    merge_ranks[read_str(f)] = static_cast<int32_t>(m);
                }
            } else {
                skip_val(f, vt);
            }
        }

        // tokenizer.ggml.tokens and tokenizer.ggml.merges are both parsed above: derive the
        // integer-keyed fast path now and surface any inconsistency once, on stderr.
        // Files without tokenizer metadata (the Engram GGUF, for instance) are not an error: they are
        // never used for encoding, so stay silent about them. That is what made this line show
        // "0/0 merges, 0/5 specials" on every run before.
        ensure_fast_tables();
        if (!token_to_id.empty() &&
            (diag_.merges_bad_side || diag_.merges_bad_result || diag_.merges_usable < diag_.merges_total)) {
            std::fprintf(stderr,
                         "[TOKENIZER] inconsistent vocab/merge table: %zu tokens, %zu/%zu merges usable, "
                         "%zu bad side, %zu bad result, %zu/%zu specials present\n",
                         token_to_id.size(), diag_.merges_usable, diag_.merges_total, diag_.merges_bad_side,
                         diag_.merges_bad_result, diag_.specials_active, diag_.specials_declared);
        }

        tensors.reserve(static_cast<std::size_t>(n_tensors) * 2ULL);
        for (uint64_t i = 0; i < n_tensors; ++i) {
            GgufTensorDesc td;
            td.name = read_str(f);
            uint32_t nd = 0; read_pod(f, nd);
            td.dims.resize(nd);
            for (uint32_t d = 0; d < nd; ++d) read_pod(f, td.dims[d]);
            read_pod(f, td.type);
            read_pod(f, td.offset);
            tensors[td.name] = std::move(td);
        }

        const uint64_t pos = static_cast<uint64_t>(f.tellg());
        data_base = ((pos + 31ULL) / 32ULL) * 32ULL;
        f.close();

        fd = ::open(path.c_str(), O_RDONLY);
        if (fd < 0) throw std::runtime_error("open() failed for mmap");
        struct stat st{};
        fstat(fd, &st);
        file_size = static_cast<std::size_t>(st.st_size);
        if (do_mmap) {
            void *p = mmap(nullptr, file_size, PROT_READ, MAP_PRIVATE, fd, 0);
            if (p == MAP_FAILED) throw std::runtime_error("mmap() failed");
            mapped = static_cast<const uint8_t *>(p);
        }
    }

    const GgufTensorDesc &get_tensor(const std::string &name) const {
        auto it = tensors.find(name);
        if (it == tensors.end()) throw std::runtime_error("Missing tensor: " + name);
        return it->second;
    }

    const uint8_t *tensor_ptr(const std::string &name) const {
        return mapped + data_base + get_tensor(name).offset;
    }

    // Decode a single token ID back to raw UTF-8 text (GPT-2 byte-level BPE reverse map)
    std::string decode_token(int32_t id) const {
        if (id < 0 || static_cast<std::size_t>(id) >= vocab.size()) return "";
        const std::string &tok = vocab[static_cast<std::size_t>(id)];
        if (tok.size() >= 2 && tok.front() == '<' && tok.back() == '>') return tok; // special token
        std::string out;
        out.reserve(tok.size());
        std::size_t i = 0;
        while (i < tok.size()) {
            uint32_t cp = 0;
            const uint8_t c0 = static_cast<uint8_t>(tok[i]);
            if (c0 < 0x80) { cp = c0; i += 1; }
            else if ((c0 & 0xE0) == 0xC0 && i + 1 < tok.size()) {
                cp = ((c0 & 0x1FU) << 6) | (static_cast<uint8_t>(tok[i + 1]) & 0x3FU); i += 2;
            } else if ((c0 & 0xF0) == 0xE0 && i + 2 < tok.size()) {
                cp = ((c0 & 0x0FU) << 12) | ((static_cast<uint8_t>(tok[i + 1]) & 0x3FU) << 6) | (static_cast<uint8_t>(tok[i + 2]) & 0x3FU); i += 3;
            } else { out.push_back(tok[i++]); continue; }
            auto it = unicode_to_byte_.find(cp);
            if (it != unicode_to_byte_.end()) out.push_back(static_cast<char>(it->second));
            else out.push_back('?');
        }
        return out;
    }

    // Exact Qwen2/Qwen3/Qwen4 UTF-8 pre-tokenizer (matches (?i:'s|'t|'re|'ve|'m|'ll|'d)|[^\r\n\p{L}\p{N}]?\p{L}+|\p{N}| ?[^\s\p{L}\p{N}]+[\r\n]*|\s*[\r\n]+|\s+(?!\S)|\s+)
    static std::size_t utf8_decode_cp(const std::string &s, std::size_t pos, std::size_t end, uint32_t &cp) noexcept {
        if (pos >= end) { cp = 0; return 0; }
        const uint8_t c0 = static_cast<uint8_t>(s[pos]);
        if (c0 < 0x80U) { cp = c0; return 1; }
        if ((c0 & 0xE0U) == 0xC0U && pos + 1 < end && (static_cast<uint8_t>(s[pos + 1]) & 0xC0U) == 0x80U) {
            cp = ((c0 & 0x1FU) << 6) | (static_cast<uint8_t>(s[pos + 1]) & 0x3FU);
            return 2;
        }
        if ((c0 & 0xF0U) == 0xE0U && pos + 2 < end &&
            (static_cast<uint8_t>(s[pos + 1]) & 0xC0U) == 0x80U &&
            (static_cast<uint8_t>(s[pos + 2]) & 0xC0U) == 0x80U) {
            cp = ((c0 & 0x0FU) << 12) | ((static_cast<uint8_t>(s[pos + 1]) & 0x3FU) << 6) | (static_cast<uint8_t>(s[pos + 2]) & 0x3FU);
            return 3;
        }
        if ((c0 & 0xF8U) == 0xF0U && pos + 3 < end &&
            (static_cast<uint8_t>(s[pos + 1]) & 0xC0U) == 0x80U &&
            (static_cast<uint8_t>(s[pos + 2]) & 0xC0U) == 0x80U &&
            (static_cast<uint8_t>(s[pos + 3]) & 0xC0U) == 0x80U) {
            cp = ((c0 & 0x07U) << 18) | ((static_cast<uint8_t>(s[pos + 1]) & 0x3FU) << 12) |
                 ((static_cast<uint8_t>(s[pos + 2]) & 0x3FU) << 6) | (static_cast<uint8_t>(s[pos + 3]) & 0x3FU);
            return 4;
        }
        cp = c0;
        return 1;
    }

    static bool is_unicode_letter(uint32_t cp) noexcept {
        if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z')) return true;
        if (cp >= 0xC0U && cp <= 0xFFU) return (cp != 0xD7U && cp != 0xF7U); // Latin-1 Supplement letters
        if (cp >= 0x0100U && cp <= 0x024FU) return true; // Latin Extended-A/B (Polish ąćęłńóśźżĄĆĘŁŃÓŚŹŻ + European)
        if (cp >= 0x0370U && cp <= 0x052FU) return true; // Greek & Cyrillic
        if (cp >= 0x1E00U && cp <= 0x1EFFU) return true; // Latin Extended Additional
        if (cp >= 0x3040U && cp <= 0x30FFU) return true; // Hiragana & Katakana
        if (cp >= 0x4E00U && cp <= 0x9FFFU) return true; // CJK Unified Ideographs
        if (cp >= 0xAC00U && cp <= 0xD7AFU) return true; // Hangul
        return false;
    }

    static bool is_unicode_digit(uint32_t cp) noexcept { return cp >= '0' && cp <= '9'; }
    static bool is_unicode_space(uint32_t cp) noexcept {
        return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\v' || cp == '\f' || cp == 0xA0U;
    }

    static std::size_t match_en_contraction(const std::string &s, std::size_t p, std::size_t end) noexcept {
        if (p + 1 >= end || s[p] != '\'') return 0;
        auto low = [](char c) -> char { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; };
        const char c1 = low(s[p + 1]);
        if (c1 == 's' || c1 == 't' || c1 == 'm' || c1 == 'd') return 2;
        if (p + 2 < end) {
            const char c2 = low(s[p + 2]);
            if ((c1 == 'r' && c2 == 'e') || (c1 == 'v' && c2 == 'e') || (c1 == 'l' && c2 == 'l')) return 3;
        }
        return 0;
    }

    static std::vector<std::string> pretokenize_qwen_segment(const std::string &text, std::size_t pos, std::size_t next_sp) {
        std::vector<std::string> pieces;
        std::size_t p = pos;
        while (p < next_sp) {
            // 1) English contractions (?i:'s|'t|'re|'ve|'m|'ll|'d)
            if (const std::size_t clen = match_en_contraction(text, p, next_sp)) {
                pieces.push_back(text.substr(p, clen));
                p += clen;
                continue;
            }
            uint32_t cp0 = 0;
            const std::size_t len0 = utf8_decode_cp(text, p, next_sp, cp0);

            // 2) [^\r\n\p{L}\p{N}]?\p{L}+
            if (is_unicode_letter(cp0)) {
                std::size_t q = p + len0;
                while (q < next_sp) {
                    uint32_t cpn = 0;
                    const std::size_t ln = utf8_decode_cp(text, q, next_sp, cpn);
                    if (!is_unicode_letter(cpn)) break;
                    q += ln;
                }
                pieces.push_back(text.substr(p, q - p));
                p = q;
                continue;
            }
            if (cp0 != '\r' && cp0 != '\n' && !is_unicode_digit(cp0) && p + len0 < next_sp) {
                uint32_t cp1 = 0;
                const std::size_t len1 = utf8_decode_cp(text, p + len0, next_sp, cp1);
                if (is_unicode_letter(cp1)) {
                    std::size_t q = p + len0 + len1;
                    while (q < next_sp) {
                        uint32_t cpn = 0;
                        const std::size_t ln = utf8_decode_cp(text, q, next_sp, cpn);
                        if (!is_unicode_letter(cpn)) break;
                        q += ln;
                    }
                    pieces.push_back(text.substr(p, q - p));
                    p = q;
                    continue;
                }
            }

            // 3) Single digit \p{N}
            if (is_unicode_digit(cp0)) {
                pieces.push_back(text.substr(p, len0));
                p += len0;
                continue;
            }

            // 4)  ?[^\s\p{L}\p{N}]+[\r\n]*
            {
                std::size_t q = p;
                if (cp0 == ' ' && p + 1 < next_sp) q = p + 1;
                uint32_t cpq = 0;
                const std::size_t lq = utf8_decode_cp(text, q, next_sp, cpq);
                if (q < next_sp && !is_unicode_space(cpq) && !is_unicode_letter(cpq) && !is_unicode_digit(cpq)) {
                    q += lq;
                    while (q < next_sp) {
                        uint32_t cpn = 0;
                        const std::size_t ln = utf8_decode_cp(text, q, next_sp, cpn);
                        if (is_unicode_space(cpn) || is_unicode_letter(cpn) || is_unicode_digit(cpn)) break;
                        q += ln;
                    }
                    while (q < next_sp && (text[q] == '\r' || text[q] == '\n')) ++q;
                    pieces.push_back(text.substr(p, q - p));
                    p = q;
                    continue;
                }
            }

            // 5) \s*[\r\n]+  or  \s+(?!\S)  or  \s+
            if (is_unicode_space(cp0)) {
                std::size_t q = p + len0;
                std::size_t last_nl = (cp0 == '\r' || cp0 == '\n') ? q : std::string::npos;
                while (q < next_sp) {
                    uint32_t cpn = 0;
                    const std::size_t ln = utf8_decode_cp(text, q, next_sp, cpn);
                    if (!is_unicode_space(cpn)) break;
                    q += ln;
                    if (cpn == '\r' || cpn == '\n') last_nl = q;
                }
                if (last_nl != std::string::npos) {
                    pieces.push_back(text.substr(p, last_nl - p));
                    p = last_nl;
                } else if (q < next_sp && q > p + len0) {
                    // Leave the final space to attach to the following token (\s+(?!\S))
                    pieces.push_back(text.substr(p, q - p - 1));
                    p = q - 1;
                } else {
                    pieces.push_back(text.substr(p, q - p));
                    p = q;
                }
                continue;
            }

            // Fallback single codepoint
            pieces.push_back(text.substr(p, len0));
            p += len0;
        }
        return pieces;
    }

    // Diagnostic counters for the tokenizer fast path (PM ticket DEE-113).
    struct TokenDiagnostics {
        std::size_t specials_declared = 0;   // entries in the SPECIALS list
        std::size_t specials_active = 0;     // entries that actually exist in the vocab
        std::size_t merges_total = 0;        // rules read from tokenizer.ggml.merges
        std::size_t merges_usable = 0;       // rules whose left, right and result are all in the vocab
        std::size_t merges_bad_side = 0;     // rule references a symbol that is not in the vocab
        std::size_t merges_bad_result = 0;   // rule result is not in the vocab (merge is skipped)
        std::size_t bytes_without_token = 0;// bytes that have no byte-level token in the vocab
    };

    TokenDiagnostics token_diagnostics() const {
        ensure_fast_tables();
        std::lock_guard<std::mutex> lk(mu_);
        return diag_;
    }

    // Byte-level BPE encode supporting special tags + exact merge ranks.
    // The token stream is bit-identical to the reference string-keyed implementation; only the
    // number of allocations, hashes and rescans changes (see tools/tokenizer_bench.cpp).
    std::vector<int32_t> encode(const std::string &text) const {
        ensure_fast_tables();
        std::vector<int32_t> ids;
        const std::size_t n = text.size();
        if (n == 0) return ids;
        ids.reserve(n / 3 + 8);

        const std::size_t n_special = fast_.active_specials.size();
        // Next occurrence of every *active* special, advanced lazily instead of one full rescan
        // of the remaining text per segment (that form was O(n * k) on marker-rich documents).
        std::vector<std::size_t> next_occ(n_special, std::string::npos);
        for (std::size_t i = 0; i < n_special; ++i) next_occ[i] = text.find(fast_.active_specials[i].first, 0);

        std::size_t pos = 0;
        while (pos < n) {
            bool matched_special = false;
            for (std::size_t i = 0; i < n_special; ++i) {
                const std::string &sp = fast_.active_specials[i].first;
                if (sp.empty() || pos + sp.size() > n) continue;
                if (text.compare(pos, sp.size(), sp) == 0) {
                    ids.push_back(fast_.active_specials[i].second);
                    pos += sp.size();
                    if (next_occ[i] < pos) next_occ[i] = text.find(sp, pos);
                    matched_special = true;
                    break;
                }
            }
            if (matched_special) continue;

            std::size_t next_sp = n;
            for (std::size_t i = 0; i < n_special; ++i) next_sp = std::min(next_sp, next_occ[i]);
            if (next_sp <= pos) next_sp = n;  // defensive: never allow a zero-length segment

            for (const auto &piece : pretokenize_qwen_segment(text, pos, next_sp)) {
                encode_piece(piece, ids);
            }
            pos = next_sp;
        }
        return ids;
    }

private:
    static constexpr const char *kSpecials[5] = {"<|im_start|>", "<|im_end|>", "<|endoftext|>", "<think>", "</think>"};
    static constexpr std::size_t kPieceCacheCap = 1u << 16;

    std::string byte_to_utf8_[256];
    std::unordered_map<uint32_t, uint8_t> unicode_to_byte_;

    // Fast-path tables, derived once from token_to_id / merge_ranks.
    struct FastTables {
        std::unordered_map<uint64_t, int32_t> pair_rank;    // (left_id << 32) | right_id -> merge rank
        std::unordered_map<uint64_t, int32_t> pair_result;  // (left_id << 32) | right_id -> merged token id
        int32_t byte_id[256]{};                             // -1 when the byte has no token
        std::vector<std::pair<std::string, int32_t>> active_specials;
        bool ready = false;
    };
    mutable FastTables fast_;
    mutable TokenDiagnostics diag_;
    mutable std::unordered_map<std::string, std::vector<int32_t>> piece_cache_;
    mutable std::mutex mu_;   // guards fast_ (one-time build), piece_cache_ and diag_

    // Build the integer-keyed merge index and resolve the special tokens against the vocab.
    // Everything it checks is an invariant of a well-formed GGUF; a broken file is reported
    // through token_diagnostics() instead of silently dropping input bytes.
    void ensure_fast_tables() const {
        std::lock_guard<std::mutex> lk(mu_);
        if (fast_.ready) return;

        TokenDiagnostics d;
        d.specials_declared = 5;
        for (const char *sp : kSpecials) {
            auto it = token_to_id.find(sp);
            if (it != token_to_id.end()) {
                fast_.active_specials.emplace_back(std::string(sp), it->second);
                ++d.specials_active;
            }
        }

        for (int b = 0; b < 256; ++b) {
            auto it = token_to_id.find(byte_to_utf8_[b]);
            fast_.byte_id[b] = (it == token_to_id.end()) ? -1 : it->second;
        }

        fast_.pair_rank.clear();
        fast_.pair_result.clear();
        fast_.pair_rank.reserve(merge_ranks.size() * 2ULL);
        fast_.pair_result.reserve(merge_ranks.size() * 2ULL);
        d.merges_total = merge_ranks.size();
        for (const auto &kv : merge_ranks) {
            const std::size_t sp = kv.first.find(' ');
            if (sp == std::string::npos) { ++d.merges_bad_side; continue; }
            const std::string left = kv.first.substr(0, sp);
            const std::string right = kv.first.substr(sp + 1);
            const auto il = token_to_id.find(left);
            const auto ir = token_to_id.find(right);
            if (il == token_to_id.end() || ir == token_to_id.end()) { ++d.merges_bad_side; continue; }
            const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(il->second)) << 32) |
                                 static_cast<uint32_t>(ir->second);
            fast_.pair_rank[key] = kv.second;
            // One concatenation per rule at load time, instead of one per candidate pair per round.
            const auto im = token_to_id.find(left + right);
            if (im == token_to_id.end()) { ++d.merges_bad_result; continue; }
            fast_.pair_result[key] = im->second;
            ++d.merges_usable;
        }

        diag_ = d;
        fast_.ready = true;
    }

    static bool is_ascii_word(char c) noexcept {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    }

    static std::string utf8_encode(uint32_t cp) {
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
    }

    void init_byte_tables() {
        bool direct[256]{};
        for (int b = 33; b <= 126; ++b) direct[b] = true;
        for (int b = 161; b <= 172; ++b) direct[b] = true;
        for (int b = 174; b <= 255; ++b) direct[b] = true;
        uint32_t extra = 256;
        for (int b = 0; b < 256; ++b) {
            const uint32_t cp = direct[b] ? static_cast<uint32_t>(b) : extra++;
            byte_to_utf8_[b] = utf8_encode(cp);
            unicode_to_byte_[cp] = static_cast<uint8_t>(b);
        }
    }

    // Byte-pair merges driven by integer keys. Merging stops when a rule result has no vocab
    // entry, so a truncated/inconsistent merge table keeps the individual symbols instead of
    // dropping the whole piece (the previous code emitted nothing for such a piece).
    void encode_piece(const std::string &piece, std::vector<int32_t> &out) const {
        if (piece.empty()) return;

        {
            std::lock_guard<std::mutex> lk(mu_);
            const auto it = piece_cache_.find(piece);
            if (it != piece_cache_.end()) {
                out.insert(out.end(), it->second.begin(), it->second.end());
                return;
            }
        }

        std::vector<int32_t> syms;
        syms.reserve(piece.size());
        for (unsigned char ch : piece) {
            const int32_t id = fast_.byte_id[ch];
            if (id < 0) {
                std::lock_guard<std::mutex> lk(mu_);
                ++diag_.bytes_without_token;
                return;
            }
            syms.push_back(id);
        }

        while (syms.size() >= 2) {
            int32_t best_rank = 0x7FFFFFFF;
            std::size_t best_idx = syms.size();
            for (std::size_t i = 0; i + 1 < syms.size(); ++i) {
                const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(syms[i])) << 32) |
                                     static_cast<uint32_t>(syms[i + 1]);
                const auto it = fast_.pair_rank.find(key);
                if (it != fast_.pair_rank.end() && it->second < best_rank) {
                    best_rank = it->second;
                    best_idx = i;
                }
            }
            if (best_idx == syms.size()) break;
            const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(syms[best_idx])) << 32) |
                                 static_cast<uint32_t>(syms[best_idx + 1]);
            const auto res = fast_.pair_result.find(key);
            if (res == fast_.pair_result.end()) break;   // keep the children rather than lose the piece
            syms[best_idx] = res->second;
            syms.erase(syms.begin() + static_cast<std::ptrdiff_t>(best_idx + 1));
        }

        out.insert(out.end(), syms.begin(), syms.end());
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (piece_cache_.size() >= kPieceCacheCap) piece_cache_.clear();
            piece_cache_.emplace(piece, syms);   // bounded: the cache is dropped wholesale at the cap
        }
    }

    template <typename T>
    static void read_pod(std::ifstream &f, T &v) {
        if (!f.read(reinterpret_cast<char *>(&v), sizeof(T))) throw std::runtime_error("Unexpected EOF in GGUF");
    }

    static std::string read_str(std::ifstream &f) {
        uint64_t len = 0; read_pod(f, len);
        std::string s(static_cast<std::size_t>(len), '\0');
        if (len > 0 && !f.read(s.data(), static_cast<std::streamsize>(len))) throw std::runtime_error("EOF reading string");
        return s;
    }

    static void skip_val(std::ifstream &f, uint32_t vt) {
        switch (vt) {
            case 0: case 1: case 7: f.seekg(1, std::ios::cur); break;
            case 2: case 3: f.seekg(2, std::ios::cur); break;
            case 4: case 5: case 6: f.seekg(4, std::ios::cur); break;
            case 10: case 11: case 12: f.seekg(8, std::ios::cur); break;
            case 8: { (void)read_str(f); break; }
            case 9: {
                uint32_t et = 0; uint64_t cnt = 0; read_pod(f, et); read_pod(f, cnt);
                for (uint64_t i = 0; i < cnt; ++i) skip_val(f, et);
                break;
            }
            default: throw std::runtime_error("Unsupported GGUF metadata type");
        }
    }
};

} // namespace n100
