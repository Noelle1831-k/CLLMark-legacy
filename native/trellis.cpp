#include "mark.hpp"
#include <bit>
#include <limits>

namespace mark {
namespace {
// Current input is the LSB. Output order is (171,133) octal, no inversion.
constexpr auto symbols = [] {
    std::array<Byte, 128> table{};
    for (unsigned reg = 0; reg < 128; ++reg)
        table[reg] = (std::popcount(reg & 0171u) & 1) | ((std::popcount(reg & 0133u) & 1) << 1);
    return table;
}();
} // namespace
Bytes convolution(const Bytes &data) {
    if (data.empty())
        return {};
    Bytes bits;
    bits.reserve(16 * data.size());
    unsigned reg = 0;
    // Preload the final six bits. Each file starts and ends in the same state,
    // so there is no zero-tail overhead and files can disappear independently.
    for (int j = 2; j < 8; j++)
        reg = (reg << 1) | ((data.back() >> j) & 1);
    for (auto byte : data)
        for (int j = 0; j < 8; j++) {
            reg = ((reg << 1) | ((byte >> j) & 1)) & 127;
            bits.push_back(symbols[reg] & 1);
            bits.push_back(symbols[reg] >> 1);
        }
    return bits;
}
Bytes viterbi(const Bytes &bits) {
    if (bits.empty() || bits.size() % 16 || bits.size() > 4096)
        throw std::invalid_argument("invalid trellis length");
    int n = int(bits.size() / 2);
    using Scores = std::array<int, 64>;
    vector<std::array<Byte, 64>> pred(n);
    constexpr int inf = 1 << 20;
    Bytes result(n / 8);
    int best = inf;
    // The unconstrained ML path gives a lower bound. If circular, it's also
    // optimal for tail biting. Otherwise solve all 64 fixed endpoint problems.
    for (int first = -1; first < 64; first++) {
        Scores cost{}, next;
        if (first >= 0) {
            cost.fill(inf);
            cost[first] = 0;
        }
        for (int i = 0; i < n; i++) {
            const unsigned pair = bits[2 * i] | (bits[2 * i + 1] << 1);
            for (int s = 0; s < 64; s++) {
                int d = std::popcount(pair ^ symbols[s]);
                // Both generators tap the oldest bit, so the other edge is complemented.
                int a = cost[s >> 1] + d, b = cost[(s >> 1) + 32] + 2 - d;
                next[s] = std::min(a, b);
                pred[i][s] = (s >> 1) + (b < a ? 32 : 0);
            }
            cost = next;
        }
        int end = first < 0 ? int(std::min_element(cost.begin(), cost.end()) - cost.begin()) : first;
        if (cost[end] >= best)
            continue;
        int s = end;
        Bytes data(n / 8);
        for (int i = n - 1; i >= 0; i--) {
            data[i / 8] |= (s & 1) << (i % 8);
            s = pred[i][s];
        }
        if (s != end)
            continue;
        result = std::move(data);
        best = cost[end];
        if (first < 0 || best == 0)
            break;
    }
    return result;
}
} // namespace mark
