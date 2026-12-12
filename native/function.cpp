#include "function.hpp"
#include "flow.hpp"
#include <bit>
#include <cmath>
#include <numeric>
#include <openssl/crypto.h>
#include <openssl/hmac.h>

namespace mark::fn {
namespace {
View kind(TSNode n) {
    return ts_node_is_null(n) ? View{} : ts_node_type(n);
}
bool definition(TSNode n) {
    auto k = kind(n);
    return k == "function_definition" || k == "function_declaration" || k == "method_definition" ||
           k == "generator_function_declaration" || k == "function_expression" || k == "arrow_function" ||
           k == "generator_function" || k == "lambda" || k == "lambda_expression";
}
bool writable(TSNode n) {
    auto k = kind(n);
    return (k == "function_definition" || k == "function_declaration") &&
           !ts_node_is_null(ts_node_child_by_field_name(n, "body", 4));
}
string mac(View key, View text) {
    string out(32, '\0');
    if (!HMAC(EVP_sha256(), key.data(), int(key.size()), reinterpret_cast<const Byte *>(text.data()),
              text.size(), reinterpret_cast<Byte *>(out.data()), nullptr))
        throw std::runtime_error("HMAC failed");
    return out;
}
string subkey(const Protocol &p, const Plan &q) {
    if (p.key.size() < 16 || p.key.size() > 4096 || (p.style != "flow" && p.style != "orbit"))
        throw std::invalid_argument("invalid function key or style");
    return mac(p.key, "CLLMark/fn/3/" + p.style + "/" + std::to_string(p.bits) + "/" +
                          std::to_string(q.bits) + "/" + std::to_string(p.tag) + "/" + std::to_string(q.n) +
                          "/" + p.context);
}
// The mask whitens systematic bits and distinguishes the all-zero codeword
// from an untouched source. No source path, manifest or expected ID is used.
Bytes unpack(View bytes, int n) {
    Bytes bits(n);
    for (int i = 0; i < n; ++i)
        bits[i] = (Byte(bytes[i / 8]) >> (i % 8)) & 1;
    return bits;
}
Bytes authentication(View key, int tag, uint32_t message, int selector) {
    string input = "id/";
    for (int i = 0; i < 4; ++i)
        input += char(message >> (8 * i));
    input += char(selector);
    return unpack(mac(key, input), tag);
}
struct Channel {
    Plan q;
    string key;
    Bytes mask;
    vector<size_t> order;
    Channel(const File &f, const Protocol &p, Plan layout)
        : q(layout), key(subkey(p, q)), mask(unpack(mac(key, "pad"), q.n)), order(f.sites.size()) {
        std::iota(order.begin(), order.end(), 0);
        // Only intrinsic, inverse-stable costs. Prefer cheap edits; don't
        // separate the two states of a multi-bit symbol by an unstable sort.
        std::stable_sort(order.begin(), order.end(),
                         [&](size_t a, size_t b) { return f.sites[a].cost < f.sites[b].cost; });
        order.resize(q.n);
    }
};
} // namespace

Inventory inventory(View source, View ext) {
    auto tree = parse_tree(source, ext);
    Inventory out;
    if (!tree)
        return out;
    out.parsed = true;
    vector<TSNode> stack{ts_tree_root_node(tree.get())};
    // Preorder: the next definition lies inside this one iff it is not a leaf.
    vector<TSNode> defs;
    while (!stack.empty()) {
        TSNode n = stack.back();
        stack.pop_back();
        if (definition(n))
            defs.push_back(n);
        for (unsigned i = ts_node_named_child_count(n); i; --i)
            stack.push_back(ts_node_named_child(n, i - 1));
    }
    out.definitions = defs.size();
    for (size_t i = 0; i < defs.size(); ++i) {
        auto n = defs[i];
        if (!writable(n) || (i + 1 < defs.size() && ts_node_start_byte(defs[i + 1]) < ts_node_end_byte(n)))
            continue;
        out.leaves.push_back({ts_node_start_byte(n), ts_node_end_byte(n)});
    }
    return out;
}
bool isolated(View source, View ext) {
    auto inv = inventory(source, ext);
    if (inv.definitions != 1 || inv.leaves.size() != 1)
        return false;
    auto r = inv.leaves[0];
    return source.substr(0, r.begin).find_first_not_of(" \t\r\n") == View::npos &&
           source.substr(r.end).find_first_not_of(" \t\r\n") == View::npos;
}
File observe(View source, View ext, View style) {
    if (!isolated(source, ext))
        throw std::invalid_argument("expected exactly one isolated function");
    return {"unit" + string(ext), string(source), scan(source, ext, style)};
}

Plan plan(size_t sites, int bits, int tag) {
    if (tag != 64 && tag != 32 && tag != 16)
        throw std::invalid_argument("tag: 64, 32 or 16");
    if (!bits) {
        for (int b : {32, 16, 8, 4})
            if (auto q = plan(sites, b, tag); q.bits)
                return q;
        return {};
    }
    if (bits != 32 && bits != 16 && bits != 8 && bits != 4)
        throw std::invalid_argument("bits: 32, 16, 8, 4 or auto");
    if (sites < size_t(bits + tag + 5))
        return {};
    // Enumerate true cyclotomic degrees, not m*t. Prefer the largest
    // guaranteed correction radius; use leftover capacity for shaping.
    Plan best;
    for (int field : {31, 63, 127, 255}) {
        int avail = int(std::min(sites, size_t(field)));
        if (avail <= bits + tag)
            continue;
        for (int t = 1; t <= 16 && 2 * t < field; ++t) {
            int r = redundancy(field, t), k = bits + tag + r;
            if (k > avail)
                break;
            int s = std::min(5, avail - k);
            if (t > best.t || (t == best.t && s > best.selector))
                best = {bits, field, t, r, s, k + s};
        }
    }
    return best;
}

std::optional<Frame> read(const File &f, const Protocol &p) {
    auto q = plan(f.sites.size(), p.bits, p.tag);
    if (!q.bits)
        return {};
    Channel channel(f, p, q);
    auto word = channel.mask;
    for (int i = 0; i < q.n; ++i)
        word[i] ^= f.sites[channel.order[i]].bit;
    if (bch(word, q.field, q.t, false) < 0)
        return {};
    uint32_t message = 0;
    int pos = q.parity;
    for (int i = 0; i < q.bits; ++i)
        message |= uint32_t(word[pos++]) << i;
    int selector = 0;
    for (int i = 0; i < q.selector; ++i)
        selector |= word[pos++] << i;
    auto check = authentication(channel.key, p.tag, message, selector);
    if (CRYPTO_memcmp(check.data(), word.data() + pos, check.size()))
        return {};
    return Frame{q, message};
}
// List decode the nonlinear concatenation. The message + shaping bits form
// an information set. Enumerate <=3 errors there and all contiguous runs in
// *observed* order, regenerate the exact codeword, then measure the whole
// word. No oracle, clean source, or known error offset enters this routine.
std::optional<Frame> repair(const File &f, const Protocol &p) {
    if (p.tag != 64)
        throw std::invalid_argument("soft recovery requires 64-bit tags");
    if (auto first = read(f, p))
        return first;
    auto q = plan(f.sites.size(), p.bits, p.tag);
    if (!q.bits)
        return {};
    Channel channel(f, p, q);
    auto received = channel.mask;
    for (int i = 0; i < q.n; ++i)
        received[i] ^= f.sites[channel.order[i]].bit;
    const int k = q.bits + q.selector;
    uint64_t observed = 0;
    vector<int> order(k);
    for (int j = 0; j < k; ++j) {
        order[j] = j;
        observed |= uint64_t(received[q.parity + j]) << j;
    }
    std::sort(order.begin(), order.end(),
              [&](int x, int y) { return channel.order[q.parity + x] < channel.order[q.parity + y]; });
    // For an independent uniform observation, union-bound the full set of
    // balls plus all inversion intervals, including unused-site projections.
    // This is deliberately weaker than strict authenticated verification.
    int radius = 0;
    double volume = 1 + q.n * (q.n + 1) / 2, choose = 1;
    for (int i = 1; i <= (q.n + 19) / 20; ++i) {
        choose *= double(q.n + 1 - i) / i;
        if (volume + choose > std::ldexp(1., q.n - k - 40))
            break;
        volume += choose;
        radius = i;
    }
    std::optional<Frame> accepted;
    bool ambiguous = false;
    auto consider = [&](uint64_t flips) {
        uint64_t candidate = observed ^ flips;
        uint32_t message = candidate & ((uint64_t(1) << q.bits) - 1);
        int selector = candidate >> q.bits;
        auto tag = authentication(channel.key, p.tag, message, selector);
        int diff = std::popcount(flips);
        size_t first = f.sites.size(), last = 0;
        auto mismatch = [&](int index) {
            first = std::min(first, channel.order[index]);
            last = std::max(last, channel.order[index]);
        };
        for (int i = 0; i < k; ++i)
            if ((flips >> i) & 1)
                mismatch(q.parity + i);
        const size_t span = (f.sites.size() + 9) / 10;
        for (int i = 0; i < p.tag; ++i) {
            int j = q.parity + k + i;
            if (tag[i] != received[j]) {
                ++diff;
                mismatch(j);
                if (diff > radius && last - first + 1 > span)
                    return;
            }
        }
        auto word = received;
        for (int j = 0; j < k; ++j)
            word[q.parity + j] = (candidate >> j) & 1;
        std::copy(tag.begin(), tag.end(), word.begin() + q.parity + k);
        bch(word, q.field, q.t, true);
        for (int j = 0; j < q.parity; ++j)
            if (word[j] != received[j]) {
                ++diff;
                mismatch(j);
            }
        if (diff > radius) {
            if (last - first + 1 > span)
                return;
            for (int j = 0; j < q.n; ++j) {
                size_t i = channel.order[j];
                if (i >= first && i <= last && word[j] == received[j])
                    return;
            }
        }
        if (accepted && accepted->message != message)
            ambiguous = true;
        accepted = Frame{q, message};
    };
    consider(0);
    for (int a = 0; a < k; ++a) {
        auto one = uint64_t(1) << a;
        consider(one);
        for (int b = 0; b < a; ++b) {
            auto two = one | (uint64_t(1) << b);
            consider(two);
            for (int c = 0; c < b; ++c)
                consider(two | (uint64_t(1) << c));
        }
        uint64_t run = 0;
        for (int b = a; b < k; ++b) {
            run |= uint64_t(1) << order[b];
            if (b - a >= 3)
                consider(run);
        }
    }
    // A formatter may erase redundant expression parentheses en bloc. Only
    // try this channel if every such position is unwrapped, enough independent
    // observations remain, and enumeration of missing information bits fits
    // a hard bound. Check every non-erased bit including transmitted parity.
    Bytes erased(q.n);
    int missing = 0;
    bool normalized = true;
    vector<int> unknown;
    for (int i = 0; i < q.n; ++i) {
        auto &site = f.sites[channel.order[i]];
        if (site.kind != Site::Group)
            continue;
        normalized &= !site.bit;
        erased[i] = 1;
        ++missing;
        if (i >= q.parity && i < q.parity + k)
            unknown.push_back(i - q.parity);
    }
    if (normalized && missing && unknown.size() <= 12 && q.n - k - missing >= 40) {
        for (unsigned guess = 0; guess < (1u << unknown.size()); ++guess) {
            uint64_t value = observed;
            for (size_t j = 0; j < unknown.size(); ++j)
                if ((guess >> j) & 1)
                    value ^= uint64_t(1) << unknown[j];
            uint32_t message = value & ((uint64_t(1) << q.bits) - 1);
            auto tag = authentication(channel.key, p.tag, message, value >> q.bits);
            bool match = true;
            for (int i = 0; i < p.tag; ++i) {
                int j = q.parity + k + i;
                if (!erased[j] && tag[i] != received[j]) {
                    match = false;
                    break;
                }
            }
            if (!match)
                continue;
            auto word = received;
            for (int i = 0; i < k; ++i)
                word[q.parity + i] = (value >> i) & 1;
            std::copy(tag.begin(), tag.end(), word.begin() + q.parity + k);
            bch(word, q.field, q.t, true);
            for (int i = 0; i < q.parity; ++i)
                if (!erased[i] && word[i] != received[i])
                    match = false;
            if (match) {
                if (accepted && accepted->message != message)
                    ambiguous = true;
                accepted = Frame{q, message};
            }
        }
    }
    if (ambiguous)
        return {};
    return accepted;
}
Encoding encode(const File &f, const Protocol &p, uint32_t message) {
    auto q = plan(f.sites.size(), p.bits, p.tag);
    if (!q.bits)
        throw NoSpace("insufficient frame capacity");
    if (p.bits == 0)
        message >>= 32 - q.bits;
    else if (q.bits < 32 && (message >> q.bits))
        throw std::invalid_argument("ID exceeds selected width");
    Channel channel(f, p, q);
    unsigned best = ~0u;
    size_t edits = 0;
    Bytes chosen;
    for (int s = 0; s < (1 << q.selector); ++s) {
        Bytes word(q.n);
        int pos = q.parity;
        for (int i = 0; i < q.bits; ++i)
            word[pos++] = (message >> i) & 1;
        for (int i = 0; i < q.selector; ++i)
            word[pos++] = (s >> i) & 1;
        auto tag = authentication(channel.key, p.tag, message, s);
        std::copy(tag.begin(), tag.end(), word.begin() + pos);
        bch(word, q.field, q.t, true);
        unsigned cost = 0;
        size_t changes = 0;
        for (int i = 0; i < q.n; ++i) {
            word[i] ^= channel.mask[i];
            auto &site = f.sites[channel.order[i]];
            if (site.bit != word[i]) {
                cost += site.cost;
                ++changes;
            }
        }
        if (cost < best) {
            best = cost;
            chosen = std::move(word);
            edits = changes;
        }
    }
    Bytes bits;
    bits.reserve(f.sites.size());
    for (auto &s : f.sites)
        bits.push_back(s.bit);
    for (int i = 0; i < q.n; ++i)
        bits[channel.order[i]] = chosen[i];
    return {{q, message, edits}, std::move(bits)};
}
Frame write(File &f, const Protocol &p, uint32_t message) {
    auto [frame, target] = encode(f, p, message);
    Cover work{f};
    rewrite(work, {std::move(target)}, p.style);
    auto &next = work.front();
    if (!isolated(next.text, fs::path(next.name).extension().string()))
        throw std::runtime_error("rewrite escaped the function");
    auto check = read(next, p);
    if (!check || check->message != frame.message || check->layout.bits != frame.layout.bits)
        throw std::runtime_error("function blind verification failed");
    f = std::move(next);
    return frame;
}
} // namespace mark::fn
