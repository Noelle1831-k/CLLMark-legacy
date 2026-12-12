// CLLMark blind channel: GF(256) evaluation code, Gao rational reconstruction,
// and a shortest-path solver for a weighted 8-bit matrix syndrome.
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace {
using Byte = unsigned char;
using Poly = std::vector<Byte>; // coefficient of X^i at index i, empty = zero

struct Field {
    Byte exp[510]{}, log[256]{};
    Field() {
        unsigned x = 1;
        for (int i = 0; i < 255; ++i) {
            exp[i] = exp[i + 255] = static_cast<Byte>(x);
            log[x] = static_cast<Byte>(i);
            x <<= 1;
            if (x & 256)
                x ^= 0x11d;
        }
    }
    Byte mul(Byte x, Byte y) const { return x && y ? exp[log[x] + log[y]] : 0; }
    Byte div(Byte x, Byte y) const { return x ? exp[log[x] + 255 - log[y]] : 0; }
} const gf;

Byte evaluate(const Byte *c, int size, Byte x) {
    Byte y = 0;
    while (size)
        y = gf.mul(y, x) ^ c[--size];
    return y;
}
void trim(Poly &p) {
    while (!p.empty() && !p.back())
        p.pop_back();
}
void add_scaled(Poly &a, const Poly &b, Byte scale, size_t shift = 0) {
    if (!scale)
        return;
    if (a.size() < b.size() + shift)
        a.resize(b.size() + shift);
    for (size_t j = 0; j < b.size(); ++j)
        a[j + shift] ^= gf.mul(b[j], scale);
    trim(a);
}
// Replace a by its remainder. Optionally apply the same row operations to t.
void reduce(Poly &a, const Poly &b, Poly *t = nullptr, const Poly *u = nullptr) {
    while (a.size() >= b.size()) {
        const size_t shift = a.size() - b.size();
        const Byte factor = gf.div(a.back(), b.back());
        add_scaled(a, b, factor, shift);
        if (t)
            add_scaled(*t, *u, factor, shift);
    }
}
} // namespace

extern "C" void cll_eval(const Byte *data, int size, Byte *out) {
    for (int x = 0; x < 256; ++x)
        out[x] = evaluate(data, size, static_cast<Byte>(x));
}

// Return candidate frames, padded to 256 bytes each. The caller checks the
// embedded length, actual distance and MAC; a polynomial fit is NOT a match.
extern "C" int cll_candidates(const Byte *xs, const Byte *ys, int n, int min_k, Byte *out) {
    if (n < min_k || min_k < 1 || n > 256)
        return 0;
    Poly g{1}, r;
    for (int i = 0; i < n; ++i) {
        Byte x = xs[i], d = evaluate(g.data(), int(g.size()), x);
        if (!d)
            return 0; // duplicate abscissa
        add_scaled(r, g, gf.div(ys[i] ^ evaluate(r.data(), int(r.size()), x), d));
        Poly next{0};
        next.insert(next.end(), g.begin(), g.end());
        add_scaled(next, g, x);
        g.swap(next);
    }
    // g vanishes at every x, r interpolates the readings. At every step
    // r = locator * interpolant (mod g_original). Sweep possible error counts
    // so the decoder need not be told the message length or parity budget.
    Poly prev, locator{1};
    int count = 0;
    while (!r.empty() && !locator.empty()) {
        int errors = int(locator.size()) - 1;
        if (2 * errors + min_k > n)
            break;
        if (int(r.size()) + errors <= n && r.size() >= locator.size()) {
            Poly remainder = r, candidate, one{1};
            reduce(remainder, locator, &candidate, &one);
            if (remainder.empty()) {
                Byte *row = out + 256 * count++;
                std::fill_n(row, 256, 0);
                std::copy(candidate.begin(), candidate.end(), row);
            }
        }
        reduce(g, r, &prev, &locator);
        g.swap(r);
        prev.swap(locator);
    }
    return count;
}

// For each column choose keep or flip. Distortion is additive; states s and
// s XOR column form a disjoint pair, so one in-place layer suffices.
extern "C" void cll_table(const Byte *columns, const Byte *cost, int n, Byte goal, uint64_t *masks,
                          uint64_t *totals) {
    if (n < 8 || n > 64)
        return;
    std::array<int, 256> dist;
    std::array<uint64_t, 256> bits{};
    dist.fill(1 << 20);
    dist[0] = 0;
    for (int i = 0; i < n; ++i) {
        const int col = columns[i];
        const uint64_t bit = uint64_t(1) << i;
        for (int a = 0; a < 256; ++a) {
            const int b = a ^ col;
            if (a >= b)
                continue;
            if (dist[a] + cost[i] < dist[b]) {
                dist[b] = dist[a] + cost[i];
                bits[b] = bits[a] | bit;
            } else if (dist[b] + cost[i] < dist[a]) {
                dist[a] = dist[b] + cost[i];
                bits[a] = bits[b] | bit;
            }
        }
    }
    // The RS constant coefficient is free. It shifts every target by the
    // same byte. Accumulate costs for all 256 choices with one DP pass.
    for (int bias = 0; bias < 256; ++bias) {
        masks[bias] = bits[goal ^ bias];
        totals[bias] += dist[goal ^ bias];
    }
}
