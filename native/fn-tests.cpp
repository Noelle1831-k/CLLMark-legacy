#include "function.hpp"
#include <iostream>
#include <numeric>
#include <random>
#include <set>
using namespace mark;
namespace {
void check(bool condition, View reason) {
    if (!condition)
        throw std::runtime_error(string(reason));
}
void codes() {
    std::mt19937 rng(3341);
    check(fn::redundancy(31, 1) == 5 && fn::redundancy(63, 2) == 12 && fn::redundancy(127, 1) == 7 &&
              fn::redundancy(255, 1) == 8,
          "BCH generators");
    check(!fn::plan(102, 32, 64).bits && fn::plan(103, 32, 64).bits == 32, "strict boundary");
    check(!fn::plan(74, 0, 64).bits && fn::plan(75, 0, 64).bits == 4 && fn::plan(79, 0, 64).bits == 8 &&
              fn::plan(87, 0, 64).bits == 16,
          "adaptive boundary");
    check(!fn::plan(24, 0, 16).bits && fn::plan(25, 0, 16).bits == 4, "short boundary");
    for (int tag : {16, 32, 64})
        for (int bits : {4, 8, 16, 32}) {
            int last = 0;
            for (int sites = 0; sites <= 270; ++sites) {
                auto q = fn::plan(sites, bits, tag);
                check(q.t >= last, "radius decreased");
                last = q.t;
                if (!q.bits)
                    continue;
                check(q.n == q.bits + q.parity + tag + q.selector && q.n <= sites && q.t > 0, "layout");
                Bytes encoded(q.n);
                for (auto &x : encoded)
                    x = rng() & 1;
                fn::bch(encoded, q.field, q.t, true);
                vector<int> indices(q.n);
                std::iota(indices.begin(), indices.end(), 0);
                std::shuffle(indices.begin(), indices.end(), rng);
                auto noisy = encoded;
                for (int i = 0; i < q.t; ++i)
                    noisy[indices[i]] ^= 1;
                check(fn::bch(noisy, q.field, q.t, false) == q.t && encoded == noisy, "BCH radius");
            }
        }
}
size_t count(const File &f, Site::Kind k) {
    return std::count_if(f.sites.begin(), f.sites.end(), [k](auto &s) { return s.kind == k; });
}
void orbit(View text, View ext, Site::Kind k, size_t width) {
    auto source = fn::observe(text, ext);
    check(count(source, k) == width, "unexpected symbol width: " + string(text));
    std::set<string> spellings;
    for (unsigned value = 0; value < (1u << width); ++value) {
        Cover work{source};
        auto bits = read_bits(work);
        unsigned offset = 0;
        for (size_t i = 0; i < source.sites.size(); ++i)
            if (source.sites[i].kind == k)
                bits[0][i] = (value >> offset++) & 1;
        rewrite(work, bits, "orbit");
        auto fresh = fn::observe(work[0].text, ext);
        check(read_bits({fresh}) == bits, "blind symbol rank");
        spellings.insert(fresh.text);
        rewrite(work, read_bits({source}), "orbit");
        check(work[0].text == text, "byte-exact inverse");
    }
    check(spellings.size() == (1u << width), "non-injective alphabet");
}
void transforms() {
    // Two competing names share one 8P2 assignment, not 8^2 choices.
    orbit("int f(int i,int j){return i - j;}", ".c", Site::Rename, 5);
    orbit("int f(int i){return i + index;}", ".cpp", Site::Rename, 2);
    orbit("int f(int current_value){return current_value;}", ".cpp", Site::Rename, 3);
    orbit("function f(x){let currentValue = x; return currentValue;}", ".js", Site::Rename, 3);
    orbit("def f(n):\n    current_value = n\n    return current_value\n", ".py", Site::Rename, 3);
    orbit("int f(int x){++x;return x;}", ".c", Site::Update, 2);
    orbit("int f(int x){return x++;}", ".cpp", Site::Update, 0);
    orbit("int f(int x,int y){return 3 + x*y;}", ".cpp", Site::TreeSwap, 1);
    orbit("int f(int x,int y){return x<y ? x : y;}", ".c", Site::TreeSwap, 1);
    orbit("int f(int x,int y){return x + y + 3;}", ".cpp", Site::TreeSwap, 0);
    orbit("int f(int x,int y){return 3 + x*call(y);}", ".cpp", Site::TreeSwap, 0);
    orbit("int f(float x,float y){return x<y ? 0 : 1;}", ".c", Site::TreeSwap, 0);
    orbit("int f(volatile int x){++x;return x;}", ".cpp", Site::Update, 0);
    orbit("def f(x):\n    i = x\n    return locals()\n", ".py", Site::Rename, 0);
    orbit("function f(x){let i=x;return {i};}", ".js", Site::Rename, 0);
    orbit("int f(int i){int j = i; {int j = i; return j;} }", ".cpp", Site::Update, 0);
    check(!fn::isolated("int f(){return 1;} int g(){return 2;}", ".c"), "multi-function input");
    check(!fn::isolated("int x; int f(){return 1;}", ".c"), "non-function prefix");
    check(!fn::isolated("function f(){return () => 0;}", ".js"), "nested closure");
    auto inv = fn::inventory("def f():\n    def g():\n        return 1\n    return g()\n", ".py");
    check(inv.parsed && inv.definitions == 2 && inv.leaves.size() == 1, "nested inventory");
}
File synthetic(int sites) {
    string text = "int f(int alpha){\n";
    for (int i = 0; i < sites - 1; ++i)
        text += "alpha = 7;\n";
    text += "return 7;\n}\n";
    auto f = fn::observe(text, ".c");
    check(int(f.sites.size()) == sites, "synthetic sites");
    return f;
}
void reflow() {
    string source = "int f(int i){\n";
    for (int i = 0; i < 220; ++i)
        source += "i = 7;\n";
    source += "return i;\n}";
    Options opt{string(32, 'x'), "orbit", "rs", "unit"};
    Cover c{fn::observe(source, ".c")};
    embed(c, opt, "test");
    auto text = c[0].text;
    size_t count = 0;
    for (size_t at = 0; (at = text.find("(7)", at)) != string::npos; at += 5) {
        text.replace(at, 3, "(\n 7)");
        ++count;
    }
    Cover received{fn::observe(text, ".c")};
    check(count > 0 && !extract(received, opt), "expected synchronization loss");
    opt.repair_sync = true;
    check(extract(received, opt) == "test", "orbit reflow");
    for (auto &site : received[0].sites)
        site.bit ^= 1;
    check(!extract(received, opt), "must not restore simulated noise from the source");
}
void frames() {
    fn::Protocol p{"unit-test-watermark-key", "fn", 0, 64};
    constexpr uint32_t id = 0x09abcdef;
    for (int n : {75, 79, 87, 103, 126, 175, 290}) {
        auto f = synthetic(n);
        auto r = fn::write(f, p, id);
        auto fresh = fn::observe(f.text, ".c");
        auto recovered = fn::read(fresh, p);
        check(recovered && recovered->message == id >> (32 - r.layout.bits), "prefix");
        auto wrong = p;
        wrong.context += "X";
        check(!fn::read(fresh, wrong), "wrong context");
        wrong = p;
        wrong.key[0] ^= 1;
        check(!fn::repair(fresh, wrong), "wrong key");
        for (auto &s : fresh.sites) {
            s.bit ^= 1;
            auto hit = fn::read(fresh, p);
            check(hit && hit->message == r.message, "single substitution");
            s.bit ^= 1;
        }
        for (int i = 4; i < 4 + (n + 9) / 10; ++i)
            fresh.sites[i].bit ^= 1;
        auto soft = fn::repair(fresh, p);
        check(soft && soft->message == r.message, "burst recovery");
    }
    auto small = synthetic(30);
    auto before = small.text;
    try {
        fn::write(small, p, id);
        check(false, "silent downgrade");
    } catch (const NoSpace &) {
    }
    check(small.text == before, "failed write mutated source");
    p.tag = 16;
    auto frame = fn::write(small, p, id);
    check(frame.layout.bits == 8 && frame.message == 9, "experimental prefix");
    try {
        fn::repair(small, p);
        check(false, "weak soft");
    } catch (const std::invalid_argument &) {
    }
    p.bits = 4;
    try {
        fn::write(small, p, 16);
        check(false, "truncated fixed id");
    } catch (const std::invalid_argument &) {
    }
}
} // namespace
int main() try {
    codes();
    transforms();
    frames();
    reflow();
    std::cout << "function isolation, orbit, BCH and blind recovery tests passed\n";
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
