// Shortened primitive binary BCH. Bits and polynomial coefficients are LSB first.
// Syndrome decoding here; interleaved burst and missing-file recovery in link.cpp.
#include <algorithm>
#include <map>
#include <stdexcept>
#include <vector>

namespace {
using Bits = std::vector<unsigned char>;
using Poly = std::vector<int>;

struct BCH {
    int order, t;
    Poly exp, log;
    Bits generator;

    explicit BCH(int n, int radius = 0) : order(255), t(radius ? radius : (n + 19) / 20) {
        int primitive = 0x11d;
        if (radius && n <= 31) {
            order = 31;
            primitive = 0x25;
        } else if (radius && n <= 63) {
            order = 63;
            primitive = 0x43;
        } else if (radius && n <= 127) {
            order = 127;
            primitive = 0x89;
        } else if (n > 1023) {
            order = 2047;
            primitive = 0x805;
        } else if (n > 511) {
            order = 1023;
            primitive = 0x409;
        } else if (n > 255) {
            order = 511;
            primitive = 0x211;
        }
        exp.resize(2 * order);
        log.resize(order + 1);
        int x = 1;
        for (int i = 0; i < order; ++i) {
            exp[i] = exp[i + order] = x;
            log[x] = i;
            x <<= 1;
            if (x > order)
                x ^= primitive;
        }
        // Close roots alpha^1 ... alpha^(2t) under Frobenius conjugation.
        Bits seen(order);
        Poly g{1};
        for (int i = 1; i <= 2 * t; ++i) {
            for (int j = i; !seen[j]; j = (2 * j) % order) {
                seen[j] = 1;
                g.push_back(0);
                for (int a = int(g.size()) - 1; a >= 0; --a)
                    g[a] = mul(g[a], exp[j]) ^ (a ? g[a - 1] : 0);
            }
        }
        generator.assign(g.begin(), g.end());
    }
    int mul(int x, int y) const { return x && y ? exp[log[x] + log[y]] : 0; }
    int parity() const { return int(generator.size()) - 1; }

    void encode(unsigned char *bits, int n) const {
        const int r = parity();
        Bits rem(bits, bits + n);
        std::fill_n(rem.begin(), r, 0);
        for (int i = n - 1; i >= r; --i)
            if (rem[i])
                for (int j = 0; j <= r; ++j)
                    rem[i - r + j] ^= generator[j];
        std::copy_n(rem.begin(), r, bits);
    }

    int decode(unsigned char *bits, int n) const {
        Poly s(2 * t), loc(2 * t + 1), prev(2 * t + 1);
        // The received polynomial is binary: S(2j) = S(j)^2. Accumulate
        // only odd powers and walk the field by addition instead of doing
        // modular divisions inside the loop for every alignment hypothesis.
        for (int i = 0; i < n; ++i) {
            if (!bits[i])
                continue;
            int step = 2 * i;
            if (step >= order)
                step -= order;
            int power = i;
            for (int j = 0; j < 2 * t; j += 2) {
                s[j] ^= exp[power];
                power += step;
                if (power >= order)
                    power -= order;
            }
        }
        for (int j = 1; j <= t; j++)
            s[2 * j - 1] = mul(s[j - 1], s[j - 1]);
        if (std::all_of(s.begin(), s.end(), [](int v) { return !v; }))
            return 0;
        // Berlekamp-Massey: shortest connection polynomial of the syndrome.
        int degree = 0, gap = 1, last = 1;
        loc[0] = prev[0] = 1;
        for (int i = 0; i < 2 * t; ++i) {
            int d = s[i];
            for (int j = 1; j <= degree; ++j)
                d ^= mul(loc[j], s[i - j]);
            if (!d) {
                ++gap;
                continue;
            }
            Poly old = loc;
            int scale = exp[log[d] + order - log[last]];
            for (int j = gap; j <= 2 * t; ++j)
                loc[j] ^= mul(scale, prev[j - gap]);
            if (2 * degree <= i) {
                degree = i + 1 - degree;
                prev.swap(old);
                last = d;
                gap = 1;
            } else
                ++gap;
        }
        if (degree > t)
            return -1;
        // Chien search restricted to transmitted positions. Never accept
        // roots in the omitted, implicitly zero part of the word.
        int found = 0;
        for (int i = 0; i < n && degree; ++i) {
            int y = 0;
            for (int j = degree; j >= 0; --j)
                y = mul(y, exp[order - i]) ^ loc[j];
            if (!y) {
                bits[i] ^= 1;
                ++found;
            }
        }
        if (found != degree)
            return -1;
        Bits copy(bits, bits + n);
        encode(copy.data(), n);
        return std::equal(copy.begin(), copy.end(), bits) ? found : -1;
    }
};
const BCH &family(int n) {
    // Generator depends on the primitive field and t, not the shortening.
    static thread_local std::map<int, BCH> cache;
    const int family = n > 1023 ? 3 : n > 511 ? 2 : n > 255 ? 1 : 0;
    return cache.try_emplace(256 * family + (n + 19) / 20, n).first->second;
}

} // namespace

extern "C" int cll_binary(unsigned char *bits, int n, int action) {
    if (n < 80 || n > 2047)
        return -1;
    const auto &code = family(n);
    if (!action)
        return code.parity();
    if (n <= code.parity() || !bits)
        return -1;
    if (action == 1) {
        code.encode(bits, n);
        return 0;
    }
    return code.decode(bits, n);
}
extern "C" const unsigned char *cll_generator(int n) {
    return n >= 80 && n <= 2047 ? family(n).generator.data() : nullptr;
}
extern "C" int cll_radius(int n) {
    return n >= 80 && n <= 2047 ? family(n).t : -1;
}

// Short frames choose the field and designed distance explicitly. The public
// legacy 80..2047-bit family above retains its exact generator polynomials.
namespace mark::fn {
const BCH &short_code(int field, int radius) {
    if ((field != 31 && field != 63 && field != 127 && field != 255) || radius < 1 || radius > 16 ||
        2 * radius >= field)
        throw std::invalid_argument("invalid short BCH family");
    static thread_local std::map<int, BCH> cache;
    return cache.try_emplace(32 * field + radius, field, radius).first->second;
}
int redundancy(int field, int t) {
    return short_code(field, t).parity();
}
int bch(Bits &bits, int field, int t, bool encode) {
    const auto &code = short_code(field, t);
    if (bits.size() <= size_t(code.parity()) || bits.size() > size_t(field))
        throw std::invalid_argument("invalid BCH shortening");
    if (encode) {
        code.encode(bits.data(), bits.size());
        return 0;
    }
    return code.decode(bits.data(), bits.size());
}
} // namespace mark::fn
