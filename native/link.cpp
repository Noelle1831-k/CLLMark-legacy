#include "mark.hpp"
#include <bitset>
#include <map>
#include <numeric>
#include <openssl/crypto.h>
#include <openssl/hmac.h>

namespace mark {
namespace {
constexpr int tag_size = 8, overhead = 1 + tag_size, reserve = 4;
constexpr std::array widths{64, 48, 32, 24, 20, 16, 14, 12, 10, 9, 8};
using Result = std::optional<string>;
using Codeword = std::array<Byte, 256>;
string mac(View key, View input) {
    string out(32, '\0');
    if (!HMAC(EVP_sha256(), key.data(), int(key.size()), reinterpret_cast<const Byte *>(input.data()),
              input.size(), reinterpret_cast<Byte *>(out.data()), nullptr))
        throw std::runtime_error("HMAC failed");
    return out;
}
string derive(const Options &opt, View mode) {
    if (opt.key.size() < 16 || opt.key.size() > 4096)
        throw std::invalid_argument("use a separate 16..4096 byte watermark key");
    if (opt.mode != "auto" && opt.mode != "voyager" && opt.mode != "rs" && opt.mode != "bch")
        throw std::invalid_argument("unknown mode");
    return mac(opt.key, "CLLMark/native/1/" + opt.style + "/" + string(mode) + "/" + opt.context);
}
// Coefficient zero is a free coset selector. Force a nonzero top coefficient
// so the polynomial degree gives the frame length without another byte.
Bytes frame(View key, View payload) {
    if (payload.empty() || payload.size() > 256 - overhead - reserve)
        throw NoSpace("payload must be 1..243 bytes");
    string tag;
    for (unsigned i = 0; tag.empty() || !tag[tag_size - 1]; ++i)
        tag = mac(key, "tag/" + std::to_string(i) + "/" + char(payload.size()) + string(payload));
    Bytes data{0};
    data.insert(data.end(), payload.begin(), payload.end());
    data.insert(data.end(), tag.begin(), tag.begin() + tag_size);
    return data;
}
Result verify(View key, const Byte *row, int k) {
    if (k <= overhead || k > 256 - reserve)
        return {};
    string payload(reinterpret_cast<const char *>(row + 1), k - overhead);
    auto check = frame(key, payload);
    if (CRYPTO_memcmp(check.data() + k - tag_size, row + k - tag_size, tag_size))
        return {};
    return payload;
}
Codeword evaluate(const Bytes &data) {
    Codeword out;
    cll_eval(data.data(), int(data.size()), out.data());
    return out;
}
// Independent file addressing: removal erases samples instead of shifting the
// remaining files. An odd stride permutes all 256 field points in one file.
struct Layout {
    vector<Bytes> xs;
    vector<string> keys;
    int distinct = 0;
    int survive = 0;
    Layout(const Cover &cover, View key, int width, bool voyager, size_t limit = SIZE_MAX) {
        std::array<int, 256> counts{};
        for (auto &f : cover) {
            auto &seed = keys.emplace_back(mac(key, "file/" + std::to_string(width) + "/" + f.name));
            auto &x = xs.emplace_back();
            size_t length = f.sites.size();
            for (size_t i = 0; i + (voyager ? 16 : 8) <= length && x.size() < 256; i += width) {
                x.push_back(Byte(Byte(seed[0]) + (Byte(seed[1]) | 1) * x.size()));
            }
        }
        // Optional sparse budget: round-robin by packet depth, breaking ties
        // with a key-dependent file order. Use a prefix of each file so the
        // original packet address remains known even if another file vanishes.
        if (limit != SIZE_MAX) {
            vector<size_t> order(xs.size()), keep(xs.size());
            std::iota(order.begin(), order.end(), 0);
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return keys[a] < keys[b]; });
            for (size_t depth = 0; depth < 256 && limit; depth++) {
                bool found = false;
                for (size_t i : order)
                    if (xs[i].size() > depth) {
                        ++keep[i];
                        found = true;
                        if (!--limit)
                            break;
                    }
                if (!found)
                    break;
            }
            for (size_t i = 0; i < xs.size(); i++)
                xs[i].resize(keep[i]);
        }
        for (auto &points : xs)
            for (Byte x : points)
                if (++counts[x] == 1)
                    ++distinct;
        survive = distinct;
        for (auto &x : xs)
            survive = std::min(survive, distinct - int(std::count_if(x.begin(), x.end(), [&](Byte p) {
                                            return counts[p] == 1;
                                        })));
    }
    int capacity() const { return std::max(0, distinct - overhead - reserve); }
};
struct Votes {
    std::array<Bytes, 256> bucket;
    Result decode(View key) const {
        Bytes xs, ys;
        for (int x = 0; x < 256; x++) {
            auto &v = bucket[x];
            if (v.empty())
                continue;
            int balance = 0;
            Byte top = 0;
            for (Byte y : v) {
                if (!balance)
                    top = y;
                balance += (top == y ? 1 : -1);
            }
            if (2 * std::count(v.begin(), v.end(), top) > int(v.size())) {
                xs.push_back(x);
                ys.push_back(top);
            }
        }
        int n = int(xs.size());
        if (n <= overhead)
            return {};
        std::array<Byte, 65536> rows;
        int found = cll_candidates(xs.data(), ys.data(), n, overhead + 1, rows.data());
        for (int i = 0; i < found; i++) {
            auto row = rows.data() + 256 * i;
            int k = n;
            while (k && !row[k - 1])
                --k;
            auto payload = verify(key, row, k);
            if (!payload)
                continue;
            Codeword word;
            cll_eval(row, k, word.data());
            int errors = 0;
            for (int j = 0; j < n; j++)
                errors += word[xs[j]] != ys[j];
            if (2 * errors <= n - k)
                return payload;
        }
        return {};
    }
};

// A deterministic keyed, file-local block interleaver. Reject the incomplete
// residue class to avoid modulo bias; don't depend on std::shuffle's ABI.
struct Interleaver {
    vector<int> pos;
    Bytes mask;
    Interleaver(View key, int n) : pos(n), mask(n) {
        size_t cursor = 0;
        string pool;
        int counter = 0;
        auto draw = [&]() -> unsigned {
            if (cursor == pool.size()) {
                pool = mac(key, "interleave/" + std::to_string(counter++));
                cursor = 0;
            }
            unsigned hi = Byte(pool[cursor++]);
            return hi * 256 + Byte(pool[cursor++]);
        };
        std::iota(pos.begin(), pos.end(), 0);
        for (unsigned j = n; j > 1; j--) {
            unsigned r;
            do {
                r = draw();
            } while (r >= 65536u - 65536u % j);
            std::swap(pos[j - 1], pos[r % j]);
        }
        for (int i = 0; i < n; i += 16) {
            auto r = draw();
            for (int j = 0; j < 16 && i + j < n; j++)
                mask[i + j] = (r >> j) & 1;
        }
    }
};
Result receive_flight(const Words &bits, View key, const Layout &layout) {
    if (layout.distinct <= overhead)
        return {};
    struct Symbol {
        Byte x, y;
        int residual;
    };
    vector<Symbol> symbols;
    Votes votes;
    for (size_t f = 0; f < bits.size(); f++) {
        auto &x = layout.xs[f];
        if (x.empty())
            continue;
        int n = int(16 * x.size());
        Interleaver perm(layout.keys[f], n);
        Bytes raw(n);
        for (int j = 0; j < n; j++)
            raw[j] = bits[f][perm.pos[j]] ^ perm.mask[j];
        Bytes data = viterbi(raw);
        auto expected = convolution(data);
        for (size_t j = 0; j < x.size(); j++) {
            votes.bucket[x[j]].push_back(data[j]);
            // Each input bit affects seven pairs. Score disagreement over the
            // circular support of the symbol, including its six-bit memory.
            int residual = 0;
            for (int i = 0; i < 28; i++) {
                size_t p = (j * 16 + i) % n;
                residual += raw[p] != expected[p];
            }
            symbols.push_back({x[j], data[j], residual});
        }
    }
    if (auto hit = votes.decode(key))
        return hit;
    // A bounded generalized-minimum-distance retry. This is a reliability
    // heuristic, not an exact posterior. Every retry must pass the same MAC.
    std::stable_sort(symbols.begin(), symbols.end(),
                     [](auto a, auto b) { return a.residual > b.residual; });
    for (size_t erase = 1; erase <= 16 && erase + overhead < symbols.size(); erase++) {
        auto [x, y, score] = symbols[erase - 1];
        if (!score)
            break;
        auto &pool = votes.bucket[x];
        pool.erase(std::find(pool.begin(), pool.end(), y));
        if (auto hit = votes.decode(key))
            return hit;
    }
    return {};
}
Report flight(const Cover &cover, View key, View payload, const Layout &layout) {
    auto data = frame(key, payload);
    auto word = evaluate(data);
    Report plan{"voyager", 16, layout.distinct, layout.distinct - int(data.size()), 0, read_bits(cover)};
    // A change to the RS constant adds the same byte to every symbol. The
    // tail-biting output delta therefore repeats every 16 bits. Accumulate
    // weighted mismatch counts once, then minimize over all 256 offsets.
    std::array<std::array<uint64_t, 2>, 16> cost{};
    vector<Interleaver> perms;
    for (size_t f = 0; f < cover.size(); f++) {
        Bytes values;
        for (Byte x : layout.xs[f])
            values.push_back(word[x]);
        Bytes enc = convolution(values);
        auto &perm = perms.emplace_back(layout.keys[f], int(enc.size()));
        for (size_t j = 0; j < enc.size(); j++) {
            int p = perm.pos[j];
            auto &slot = cover[f].sites[p];
            Byte b = enc[j] ^ perm.mask[j];
            plan.target[f][p] = b;
            cost[j % 16][b == slot.bit] += slot.cost;
        }
    }
    uint64_t best = UINT64_MAX;
    Bytes delta;
    for (int i = 0; i < 256; i++) {
        auto pattern = convolution(Bytes{Byte(i)});
        uint64_t total = 0;
        for (int j = 0; j < 16; j++)
            total += cost[j][pattern[j]];
        if (total < best) {
            best = total;
            delta = pattern;
        }
    }
    for (size_t f = 0; f < cover.size(); f++)
        for (size_t j = 0; j < perms[f].pos.size(); j++)
            plan.target[f][perms[f].pos[j]] ^= delta[j % 16];
    return plan;
}

struct Packet {
    Bytes cols;
    Byte observed;
    Packet(View seed, const Bytes &bits, size_t start, int width) {
        int n = std::min<size_t>(width, bits.size() - start);
        auto stream = mac(seed, "packet/" + std::to_string(start));
        observed = Byte(stream[0]);
        std::array<bool, 256> used{};
        used[0] = true;
        for (int j = 0; j < 8; j++) {
            cols.push_back(1 << j);
            used[1 << j] = true;
        }
        for (int i = 0; int(cols.size()) < n; i++) {
            for (Byte c : mac(stream, std::to_string(i)))
                if (!used[c]) {
                    used[c] = true;
                    cols.push_back(c);
                    if (int(cols.size()) == n)
                        break;
                }
        }
        for (int i = 0; i < n; i++)
            if (bits[start + i])
                observed ^= cols[i];
    }
};
Result receive_sparse(const Words &bits, View key, const Layout &layout, int width) {
    if (layout.distinct <= overhead)
        return {};
    Votes votes;
    for (size_t f = 0; f < bits.size(); f++)
        for (size_t j = 0; j < layout.xs[f].size(); j++) {
            Packet p(layout.keys[f], bits[f], j * width, width);
            votes.bucket[layout.xs[f][j]].push_back(p.observed);
        }
    return votes.decode(key);
}
Report sparse(const Cover &cover, View key, View payload, size_t limit) {
    auto data = frame(key, payload);
    auto word = evaluate(data);
    int width = 0;
    for (int w : widths) {
        Layout layout(cover, key, w, false, limit);
        if (layout.capacity() < int(payload.size()))
            continue;
        if (!width)
            width = w;
        if (layout.survive >= int(data.size())) {
            width = w;
            break;
        }
    }
    if (!width)
        throw NoSpace("not enough independent RS points");
    Layout layout(cover, key, width, false, limit);
    Report plan{"rs", width, layout.distinct, layout.distinct - int(data.size()), 0, read_bits(cover)};
    std::array<uint64_t, 256> totals{};
    vector<std::array<uint64_t, 256>> masks;
    for (size_t f = 0; f < cover.size(); f++)
        for (size_t j = 0; j < layout.xs[f].size(); j++) {
            size_t at = j * width;
            Packet p(layout.keys[f], plan.target[f], at, width);
            Bytes weights;
            for (size_t i = 0; i < p.cols.size(); i++)
                weights.push_back(cover[f].sites[at + i].cost);
            cll_table(p.cols.data(), weights.data(), int(weights.size()),
                      p.observed ^ word[layout.xs[f][j]], masks.emplace_back().data(), totals.data());
        }
    int bias = std::min_element(totals.begin(), totals.end()) - totals.begin();
    size_t k = 0;
    for (size_t f = 0; f < cover.size(); f++)
        for (size_t j = 0; j < layout.xs[f].size(); j++) {
            uint64_t flip = masks[k++][bias];
            for (int b = 0; flip; flip >>= 1, b++)
                plan.target[f][j * width + b] ^= flip & 1;
        }
    return plan;
}
int bch_length(const Cover &cover) {
    size_t n = 0;
    for (auto &f : cover)
        n += f.sites.size();
    return int(std::min<size_t>(n, 2047));
}
int bch_capacity(int n) {
    if (n < 80)
        return 0;
    return std::max(0, (n - cll_binary(nullptr, n, 0)) / 8 - overhead);
}
Bytes flatten(const Words &words, int n) {
    Bytes bits;
    for (auto &w : words) {
        size_t take = std::min(w.size(), size_t(n) - bits.size());
        bits.insert(bits.end(), w.begin(), w.begin() + take);
        if (int(bits.size()) == n)
            break;
    }
    return bits;
}
Result verify_binary(const Bytes &raw, View key, int r) {
    Bytes data((raw.size() - r) / 8);
    for (size_t i = 0; i < data.size() * 8; i++)
        data[i / 8] |= raw[r + i] << (i % 8);
    int k = overhead + data[0];
    if (k > int(data.size()))
        return {};
    return verify(key, data.data(), k);
}
// Interleaving turns a contiguous physical loss into scattered erasures.
// Column i of H is x^i mod g(x). A known erased interval can be recovered
// by solving H_E delta = H y. Refuse dependent columns rather than guessing.
template <size_t Size> struct Erasures {
    using Row = std::bitset<Size>;
    struct Equation {
        Row check, correction;
    };
    int r;
    const Interleaver &perm;
    vector<Row> col;
    vector<Equation> basis;
    Erasures(int n, int degree, const Interleaver &p) : r(degree), perm(p), col(n), basis(r) {
        const Byte *g = cll_generator(n);
        Row generator, rem;
        for (int i = 0; i <= r; i++)
            generator[i] = g[i];
        rem[0] = true;
        for (int i = 0; i < n; i++) {
            col[perm.pos[i]] = rem;
            rem <<= 1;
            if (rem[r])
                rem ^= generator;
        }
    }
    Result solve(View key, const Bytes &bits, int at, int lost, bool insert) {
        int n = int(col.size());
        Bytes raw(n);
        Row syndrome, solution;
        for (int i = 0; i < n; i++) {
            int j = perm.pos[i];
            Byte b = !insert ? bits[j] : j < at ? bits[j] : j < at + lost ? 0 : bits[j - lost];
            raw[i] = b ^ perm.mask[i];
            if (raw[i])
                syndrome ^= col[j];
        }
        std::fill(basis.begin(), basis.end(), Equation{});
        for (int j = 0; j < lost; j++) {
            Equation e{col[at + j], {}};
            e.correction[j] = true;
            int i = 0;
            for (; i < r; i++)
                if (e.check[i]) {
                    if (!basis[i].check[i]) {
                        basis[i] = e;
                        break;
                    }
                    e.check ^= basis[i].check;
                    e.correction ^= basis[i].correction;
                }
            if (i == r)
                return {};
        }
        for (int i = 0; i < r; i++)
            if (syndrome[i]) {
                if (!basis[i].check[i])
                    return {};
                syndrome ^= basis[i].check;
                solution ^= basis[i].correction;
            }
        for (int i = 0; i < n; i++) {
            int j = perm.pos[i] - at;
            if (j >= 0 && j < lost && solution[j])
                raw[i] ^= 1;
        }
        return verify_binary(raw, key, r);
    }
};
Result windows(View key, const Bytes &bits, const Interleaver &perm, int r, int lost,
               const vector<int> &starts, bool insert) {
    auto run = [&]<size_t Size>() -> Result {
        Erasures<Size> solver(int(perm.pos.size()), r, perm);
        for (int at : starts)
            if (auto hit = solver.solve(key, bits, at, lost, insert))
                return hit;
        return {};
    };
    if (r < 128)
        return run.operator()<128>();
    if (r < 256)
        return run.operator()<256>();
    if (r < 512)
        return run.operator()<512>();
    return run.operator()<2048>();
}
Result receive_binary(const Words &words, View key, int n) {
    if (!bch_capacity(n))
        return {};
    auto bits = flatten(words, n);
    Interleaver perm(key, n);
    Bytes raw(n);
    for (int i = 0; i < n; i++)
        raw[i] = bits[perm.pos[i]] ^ perm.mask[i];
    int r = cll_binary(nullptr, n, 0);
    if (cll_binary(raw.data(), n, 2) >= 0)
        if (auto result = verify_binary(raw, key, r))
            return result;
    // Half-overlapping windows cover every contiguous burst up to half a
    // window, regardless of the distribution of flipped bits inside it.
    int w = std::min(r - 8, n / 4);
    vector<int> starts;
    for (int i = 0; i < n - w; i += w / 2)
        starts.push_back(i);
    starts.push_back(n - w);
    return windows(key, bits, perm, r, w, starts, false);
}
Result repair_file(const Words &words, View key, int n) {
    if (n == 0 || n >= 2047)
        return {};
    auto bits = flatten(words, n);
    vector<int> starts{0};
    for (auto &w : words)
        if (!w.empty())
            starts.push_back(starts.back() + int(w.size()));
    // Keep CPU cost bounded on hostile directories. No original file name,
    // expected message, original length or actual deletion position is given.
    if (starts.size() > 65)
        return {};
    for (int lost = 1; lost <= 128 && n + lost <= 2047; lost++) {
        if (!bch_capacity(n + lost))
            continue;
        int r = cll_binary(nullptr, n + lost, 0);
        if (lost > r)
            continue;
        Interleaver perm(key, n + lost);
        if (auto hit = windows(key, bits, perm, r, lost, starts, true))
            return hit;
    }
    return {};
}
Report binary(const Cover &cover, View key, View payload, int n) {
    auto data = frame(key, payload);
    data[0] = Byte(payload.size());
    int r = cll_binary(nullptr, n, 0);
    Report plan{"bch", 1, n, r, 0, read_bits(cover)};
    auto bits = flatten(plan.target, n);
    Interleaver perm(key, n);
    Bytes raw(n);
    // Unused systematic bits carry the existing style rather than padding.
    for (int i = 0; i < n; i++)
        raw[i] = bits[perm.pos[i]] ^ perm.mask[i];
    for (size_t i = 0; i < 8 * data.size(); i++)
        raw[r + i] = (data[i / 8] >> (i % 8)) & 1;
    if (cll_binary(raw.data(), n, 1) < 0)
        throw std::runtime_error("BCH failed");
    for (int i = 0; i < n; i++)
        bits[perm.pos[i]] = raw[i] ^ perm.mask[i];
    size_t i = 0;
    for (auto &w : plan.target)
        for (auto &b : w)
            if (i < bits.size())
                b = bits[i++];
    return plan;
}
} // namespace
namespace {
Capacity capacity_one(const Cover &cover, const Options &opt) {
    Capacity cap{Layout(cover, derive(opt, "voyager"), 16, true).capacity(), 0,
                 bch_capacity(bch_length(cover))};
    auto key = derive(opt, "rs");
    for (int w : widths)
        cap.rs = std::max(cap.rs, Layout(cover, key, w, false, opt.packets).capacity());
    return cap;
}
Result extract_one(const Cover &cover, const Options &opt) {
    auto bits = read_bits(cover);
    auto key = derive(opt, "voyager");
    if (opt.mode == "auto" || opt.mode == "voyager")
        if (auto result = receive_flight(bits, key, Layout(cover, key, 16, true)))
            return result;
    if (opt.mode == "auto" || opt.mode == "bch")
        if (auto result = receive_binary(bits, derive(opt, "bch"), bch_length(cover)))
            return result;
    if (opt.mode == "auto" || opt.mode == "rs") {
        key = derive(opt, "rs");
        for (int w : widths)
            if (auto result = receive_sparse(bits, key, Layout(cover, key, w, false, opt.packets), w))
                return result;
    }
    if (opt.repair && (opt.mode == "auto" || opt.mode == "bch"))
        return repair_file(bits, derive(opt, "bch"), bch_length(cover));
    return {};
}
Report plan_one(const Cover &cover, const Options &opt, View payload) {
    if (payload.empty() || payload.size() > 243)
        throw NoSpace("payload must be 1..243 bytes");
    string mode = opt.mode;
    auto key = derive(opt, "voyager");
    Layout layout(cover, key, 16, true);
    int n = bch_length(cover);
    Report plan;
    if ((mode == "auto" || mode == "voyager") && layout.capacity() >= int(payload.size()))
        plan = flight(cover, key, payload, layout);
    else if ((mode == "auto" || mode == "bch") && bch_capacity(n) >= int(payload.size()))
        plan = binary(cover, derive(opt, "bch"), payload, n);
    else if (mode == "auto" || mode == "rs")
        plan = sparse(cover, derive(opt, "rs"), payload, opt.packets);
    else
        throw NoSpace("insufficient carriers for this mode");
    return plan;
}
// Stripes are contiguous, equal-fraction slices *within* every file. Deleting
// another file never changes a surviving file's stripe boundaries. No map is
// serialized. The final stripe carries a column-wise XOR of the data stripes.
constexpr int header = 10;
void validate(const Options &opt) {
    if (opt.packets != SIZE_MAX && (opt.mode != "rs" || !opt.packets))
        throw std::invalid_argument("--packets requires --mode rs and a positive limit");
    if (opt.stripes < 1 || opt.stripes > 64)
        throw std::invalid_argument("stripes must be 1..64");
    if (opt.style != "syntax" && opt.style != "subtle" && opt.style != "dense")
        throw std::invalid_argument("unknown style");
}
Options subkey(const Options &opt, int i) {
    Options part = opt;
    part.stripes = 1;
    part.key = mac(derive(opt, "stripes"), string{char(opt.stripes), char(i)});
    return part;
}
Cover slice(const Cover &cover, int i, int n) {
    Cover out;
    out.reserve(cover.size());
    for (auto &f : cover) {
        auto &v = f.sites;
        out.push_back(
            {f.name, {}, vector<Site>(v.begin() + v.size() * i / n, v.begin() + v.size() * (i + 1) / n)});
    }
    return out;
}
string stamp(const Options &opt, View payload) {
    return mac(derive(opt, "bundle"), string(payload)).substr(0, 8) + char(payload.size() >> 8) +
           char(payload.size());
}
Report striped(const Cover &cover, const Options &opt, View payload) {
    int k = opt.stripes - 1;
    if (payload.empty() || payload.size() > size_t(k) * (243 - header))
        throw NoSpace("payload outside stripe limits");
    auto id = stamp(opt, payload);
    size_t width = (payload.size() + k - 1) / k;
    vector<string> rows(opt.stripes, id + string(width, 0));
    for (size_t j = 0; j < payload.size(); ++j) {
        rows[j % k][header + j / k] = payload[j];
        rows[k][header + j / k] ^= payload[j];
    }
    Report plan{"striped", 0, 0, 0, 0, read_bits(cover)};
    for (int i = 0; i < opt.stripes; i++) {
        auto p = plan_one(slice(cover, i, opt.stripes), subkey(opt, i), rows[i]);
        for (size_t f = 0; f < cover.size(); f++) {
            auto &v = plan.target[f];
            std::copy(p.target[f].begin(), p.target[f].end(), v.begin() + v.size() * i / opt.stripes);
        }
    }
    return plan;
}
} // namespace
Capacity capacity(const Cover &cover, const Options &opt) {
    validate(opt);
    if (opt.stripes == 1)
        return capacity_one(cover, opt);
    Capacity out{243, 243, 243};
    for (int i = 0; i < opt.stripes; i++) {
        auto c = capacity_one(slice(cover, i, opt.stripes), subkey(opt, i));
        out.voyager = std::min(out.voyager, c.voyager);
        out.bch = std::min(out.bch, c.bch);
        out.rs = std::min(out.rs, c.rs);
    }
    for (int *v : {&out.voyager, &out.bch, &out.rs})
        *v = std::max(0, *v - header) * (opt.stripes - 1);
    return out;
}
Result extract(const Cover &cover, const Options &opt) {
    validate(opt);
    if (opt.stripes == 1)
        return extract_one(cover, opt);
    int k = opt.stripes - 1, missing = -1;
    string id;
    vector<string> rows(opt.stripes);
    for (int i = 0; i < opt.stripes; i++) {
        auto msg = extract_one(slice(cover, i, opt.stripes), subkey(opt, i));
        if (!msg) {
            if (missing != -1)
                return {};
            missing = i;
            continue;
        }
        if (msg->size() <= header)
            return {};
        if (id.empty())
            id = msg->substr(0, header);
        if (!msg->starts_with(id))
            return {};
        rows[i] = msg->substr(header);
    }
    size_t bytes = Byte(id[8]) * 256 + Byte(id[9]);
    if (!bytes)
        return {};
    size_t width = (bytes + k - 1) / k;
    for (int i = 0; i <= k; i++)
        if (i != missing && rows[i].size() != width)
            return {};
    if (missing >= 0 && missing < k) {
        rows[missing] = rows[k];
        for (int i = 0; i < k; i++)
            if (i != missing)
                for (size_t j = 0; j < width; j++)
                    rows[missing][j] ^= rows[i][j];
    }
    string msg(bytes, 0);
    for (size_t j = 0; j < bytes; j++)
        msg[j] = rows[j % k][j / k];
    if (stamp(opt, msg) != id)
        return {};
    return msg;
}
Report embed(Cover &cover, const Options &opt, View payload) {
    validate(opt);
    Report plan = opt.stripes == 1 ? plan_one(cover, opt, payload) : striped(cover, opt, payload);
    for (size_t i = 0; i < cover.size(); i++)
        for (size_t j = 0; j < cover[i].sites.size(); j++)
            plan.edits += plan.target[i][j] != cover[i].sites[j].bit;
    if (plan.edits > opt.max_edits)
        throw NoSpace("edit budget exceeded");
    auto work = cover;
    rewrite(work, plan.target, opt.style);
    if (extract(work, opt) != payload)
        throw std::logic_error("independent readback failed");
    cover.swap(work);
    return plan;
}
} // namespace mark
