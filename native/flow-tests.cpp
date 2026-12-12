#include "mark.hpp"
#include <iterator>
#include <set>

namespace flow_unit {
using namespace mark;
using K = Site::Kind;
constexpr K layers[] = {K::Rename, K::Mirror, K::Update, K::Schedule, K::Commute};

void check(bool ok, View why, View text) {
    if (!ok)
        throw std::runtime_error("flow: " + string(why) + "\n" + string(text));
}
Cover cover(View src, View ext) {
    return {{"unit" + string(ext), string(src), scan(src, ext, "flow")}};
}
size_t count(const Cover &c, K k) {
    const auto &s = c.front().sites;
    return std::count_if(s.begin(), s.end(), [=](const Site &x) { return x.kind == k; });
}
// Never reuse the writer's site metadata for decoding or inversion.
string cycle(Cover c, Words goal) {
    auto original = c.front().text;
    auto ext = fs::path(c.front().name).extension().string();
    auto old = read_bits(c);
    auto sites = c.front().sites;
    rewrite(c, goal, "flow");
    auto out = c.front().text;
    check((old == goal) == (original == out), "unexpected byte change or no-op", out);
    auto fresh = cover(out, ext);
    check(read_bits(fresh) == goal, "blind decode", out);
    for (size_t i = 0; i < sites.size(); ++i)
        check(fresh.front().sites[i].kind == sites[i].kind, "layer drift", out);
    rewrite(fresh, old, "flow");
    check(fresh.front().text == original, "byte restoration", original);
    return out;
}
Words flip(const Cover &c, K k) {
    auto w = read_bits(c);
    for (size_t i = 0; i < w[0].size(); ++i)
        if (c[0].sites[i].kind == k)
            w[0][i] ^= 1;
    return w;
}
void exact(View ext, K k, View src, View expected) {
    auto c = cover(src, ext);
    check(count(c, k) == 1, "expected one semantic bit", src);
    auto out = cycle(c, flip(c, k));
    check(out == expected, "wrong transformation", out);
}
void bindings(View ext) {
    for (auto [a, b] : {std::pair<string, string>{"cnt", "count"},
                        {"idx", "index"},
                        {"tmp", "temp"},
                        {"i", "j"},
                        {"item_total", "itemTotal"}}) {
        auto sample = [](string x) {
            return "int f(void){ int " + x + " = 2; { " + x + " += 3; } return " + x + "; }\n";
        };
        exact(ext, K::Rename, sample(a), sample(b));
    }
    exact(ext, K::Rename, "int f(void){int cnt=1; /* cnt */ (void)\"cnt\"; return cnt;}\n",
          "int f(void){int count=1; /* cnt */ (void)\"cnt\"; return count;}\n");
    // Conservative rejection is safe; if exposed, each binding must be independent.
    for (View src : {"int f(void){int cnt=1; {int cnt=2; cnt+=3;} return cnt;}",
                     "int f(void){int cnt=1; return cnt;} int g(void){int cnt=2; return cnt;}"}) {
        auto c = cover(src, ext);
        if (src.find("int g") != View::npos)
            check(count(c, K::Rename) == 2, "function scope", src);
        for (size_t i = 0; i < c[0].sites.size(); ++i) {
            if (c[0].sites[i].kind != K::Rename)
                continue;
            auto w = read_bits(c);
            w[0][i] ^= 1;
            auto out = cycle(c, w);
            string first(src), second(src);
            auto replace = [](string &s, size_t pos) { s.replace(pos, 3, "count"); };
            auto p = src.find("cnt"), q = src.find("cnt", p + 3), r = src.find("cnt", q + 3);
            bool nested = src.find("int g") == View::npos;
            replace(first, nested ? src.rfind("cnt") : q);
            replace(first, p);
            replace(second, nested ? r : src.rfind("cnt"));
            replace(second, nested ? q : r);
            check(out == first || out == second, "cross-binding rename", out);
        }
    }
}
void dag(View ext) {
    // Diamond: exactly two linear extensions, so exactly one usable bit.
    string head = "int f(void){\r\n  int a = 1;\r\n", b = "  int b = a + 2;\r\n",
           d = "  int c = a + 3;\r\n", tail = "  int z = b + c;\r\n  return z;\r\n}\r\n";
    exact(ext, K::Schedule, head + b + d + tail, head + d + b + tail);
    auto c = cover("int f(void){\n int a=1;\n int b=2;\n int c=a+3;\n int d=b+4;\n return c+d;\n}", ext);
    // Two chains of length two have six legal orders. No assumption about rank mapping.
    auto n = count(c, K::Schedule);
    check(n >= 1 && n <= 2, "schedule capacity", c[0].text);
    std::set<string> seen;
    for (unsigned mask = 0; mask < (1u << n); ++mask) {
        auto w = read_bits(c);
        unsigned j = 0;
        for (size_t i = 0; i < w[0].size(); ++i)
            if (c[0].sites[i].kind == K::Schedule)
                w[0][i] = (mask >> j++) & 1;
        auto out = cycle(c, w);
        auto a = out.find("int a=1;"), b = out.find("int b=2;"), x = out.find("int c=a+3;"),
             y = out.find("int d=b+4;");
        check(a < x && b < y && x != string::npos && y != string::npos, "broken dependency", out);
        check(seen.insert(out).second, "duplicate schedule", out);
    }
}
void commute(View ext) {
    for (char op : string("+*&|^")) {
        string head = "int f(void){int a=2; int b=3; return ";
        exact(ext, K::Commute, head + "a " + op + " b;}", head + "b " + op + " a;}");
        for (string prefix : {"int g(void); int f(void){int b=3; return g() ",
                              "int f(void){volatile int a=2; int b=3; return a ",
                              "int f(void){int a=2; int b=3; return a++ "}) {
            auto src = prefix + op + " b;}";
            check(!count(cover(src, ext), K::Commute), "impure commute", src);
        }
    }
    for (View src : {"double f(void){double a=2; double b=3; return a+b;}",
                     "double f(void){int a=2; double b=3; return a*b;}",
                     "double f(void){int a=2; return a+1.5;}",
                     "int f(void){int a=2; volatile int b=3; return a+b;}",
                     "int g(void); int f(void){int a=2; return a*g();}",
                     "int f(void){int a=2; return a+a;}",
                     "int f(void){int a=2; int b=3; return a-b;}",
                     "int f(void){int a=2; int b=3; return a<<b;}",
                     "int f(void){int a=2; int b=3; return a&&b;}",
                     "#define ADD(a,b) ((a)+(b))\nint f(void){int a=2; int b=3; return ADD(a,b);}\n"})
        check(!count(cover(src, ext), K::Commute), "invalid commute", src);
}

void short_name_closure() {
    // Neither side of a non-involutive pair may consume a bit. Check exact
    // output sets independently of the scanner's ordering of valid bindings.
    for (bool reverse : {false, true}) {
        auto sample = [reverse](unsigned mask) {
            string a = reverse ? "dA" : "d_a", b = reverse ? "tB" : "t_b";
            string c = reverse ? "nL" : "n_l", d = reverse ? "bitCast" : "bit_cast";
            string x = mask & 1 ? "count" : "cnt", y = mask & 2 ? "index" : "idx";
            string z = mask & 4 ? "itemTotal" : "item_total";
            return "def f():\n    " + a + " = 1\n    " + b + " = 2\n    " + c + " = 3\n    " +
                   d + " = " + a + " + " + b + "\n    " + x + " = " + c + " + " + d +
                   "\n    " + y + " = " + x + " + " + a + "\n    " + z + " = " + y + " + " + b +
                   "\n    return " + z + " + " + x + "\n";
        };
        auto file = cover(sample(0), ".py");
        check(count(file, K::Rename) == 3, "non-closed rename pair", file[0].text);
        std::set<string> expected, actual;
        for (unsigned mask = 0; mask < 8; ++mask) {
            expected.insert(sample(mask));
            auto w = read_bits(file);
            unsigned j = 0;
            for (size_t i = 0; i < w[0].size(); ++i)
                if (file[0].sites[i].kind == K::Rename)
                    w[0][i] ^= (mask >> j++) & 1;
            actual.insert(cycle(file, w));
        }
        check(actual == expected, "short-name binding drift", file[0].text);
        auto all = read_bits(file);
        for (auto &bit : all[0])
            bit ^= 1;
        cycle(file, all);
    }
}
void direction_drift() {
    // A local spelling may be skipped or distinguished from the builtin. If
    // offered, neither endpoint may disable scanning of the other bindings.
    for (View src : {"def f():\n    direction=1\n    return direction\n",
                     "def f():\n    direction=1\n    cnt=2\n    return direction+cnt\n",
                     "def f():\n    dir=1\n    cnt=2\n    return dir+cnt\n"}) {
        auto c = cover(src, ".py");
        auto n = count(c, K::Rename);
        check(n <= 2, "duplicate local binding", src);
        for (unsigned mask = 0; mask < (1u << n); ++mask) {
            auto w = read_bits(c);
            unsigned j = 0;
            for (size_t i = 0; i < w[0].size(); ++i)
                if (c[0].sites[i].kind == K::Rename)
                    w[0][i] ^= (mask >> j++) & 1;
            cycle(c, w);
        }
    }
}
void coupled(View ext) {
    auto c = cover("int f(void){\n  int cnt = 1;\n  int idx = 2;\n  int tmp = cnt + idx;\n"
                   "  cnt++;\n  if (cnt < idx) ++idx;\n  return tmp + cnt + idx;\n}\n",
                   ext);
    auto src = c[0].text;
    size_t semantic = 0;
    for (K k : layers) {
        check(count(c, k) > 0, "missing coupled layer", src);
        semantic += count(c, k);
    }
    check(semantic < c[0].sites.size(), "no syntax layer", src);
    check(c[0].sites.size() > scan(src, ext, "syntax").size(), "no net capacity gain", src);
    std::set<string> seen;
    for (unsigned mask = 0; mask < (2u << std::size(layers)); ++mask) {
        auto w = read_bits(c);
        for (size_t i = 0; i < w[0].size(); ++i) {
            unsigned layer = 0;
            while (layer < std::size(layers) && layers[layer] != c[0].sites[i].kind)
                ++layer;
            w[0][i] ^= (mask >> layer) & 1;
        }
        auto out = cycle(c, w);
        check(seen.insert(out).second, "layer alias", out);
    }
    // Split bits within each layer too, including unequal-length sibling names.
    uint32_t seed = 0x47585;
    for (int trial = 0; trial < 32; ++trial) {
        auto w = read_bits(c);
        for (auto &bit : w[0]) {
            seed = 1664525u * seed + 1013904223u;
            bit = seed >> 31;
        }
        cycle(c, w);
    }
}
void boundaries(View ext) {
    auto reject = [&](K k, View src) { check(!count(cover(src, ext), k), "unsafe site", src); };
    for (View s : {"int f(void){int cnt=1; int count=2; return cnt+count;}",
                   "int f(int count){int cnt=2; return cnt+count;}",
                   "int count; int f(void){int cnt=1; return cnt+count;}",
                   "int f(void){int cnt=1; {int count=2; cnt+=count;} return cnt;}",
                   "#define count 42\nint f(void){int cnt=2; return cnt;}\n",
                   "#define STR(x) #x\nint f(void){int cnt=1; return sizeof STR(cnt)+cnt;}\n"})
        reject(K::Rename, s);
    for (View s :
         {"int f(void){int a=1; return a++;}", "int f(void){int a=1; return ++a;}",
          "int f(void){int a=1; int b=a++; return b;}", "int f(void){volatile int a=1; a++; return a;}",
          "#define STEP(x) x++\nint f(void){int a=0; STEP(a); return a;}\n"})
        reject(K::Update, s);
    for (View s : {"int f(void){int a=0; int b=1; return a++ < b;}",
                   "int f(void){volatile int a=0; int b=1; return a < b;}",
                   "int g(void); int f(void){int b=1; return g() < b;}",
                   "#define LT(x,y) ((x)<(y))\nint f(void){int a=0; int b=1; return LT(a,b);}\n"})
        reject(K::Mirror, s);
    for (View s : {"int f(void){int a=1; int b=a+1; int c=b+1; return c;}",
                   "int g(void); int f(void){int a=g(); int b=g(); return a+b;}",
                   "int f(void){volatile int a=1; volatile int b=2; return a+b;}",
                   "int f(void){int a=1; a++; int b=2; return a+b;}"})
        reject(K::Schedule, s);
    if (ext == ".cpp") {
        View s = "struct X { X operator++(int); bool operator<(X) const; }; "
                 "bool f(){X a; X b; a++; return a<b;}";
        reject(K::Mirror, s);
        reject(K::Update, s);
    }
}
// Six orders split into disjoint 4- and 2-element codebooks. Exercise every
// starting rank, not just the first (largest) interval.
void partitions(View ext) {
    string order = "abc";
    std::set<string> groups[3];
    do {
        string src = "int f(void){\n";
        for (char id : order)
            src += string("  int ") + id + " = " + char('1' + id - 'a') + ";\n";
        src += "  return a+b+c;\n}\n";
        auto c = cover(src, ext);
        auto n = count(c, K::Schedule);
        check(n == 1 || n == 2, "six-order partition width", src);
        std::set<string> reachable;
        for (unsigned mask = 0; mask < (1u << n); ++mask) {
            auto w = read_bits(c);
            unsigned j = 0;
            for (size_t i = 0; i < w[0].size(); ++i)
                if (c[0].sites[i].kind == K::Schedule)
                    w[0][i] = (mask >> j++) & 1;
            reachable.insert(cycle(c, w));
        }
        check(reachable.size() == (1u << n) && reachable.count(src), "rank coverage", src);
        if (groups[n].empty())
            groups[n] = reachable;
        check(groups[n] == reachable, "partition drift", src);
    } while (std::next_permutation(order.begin(), order.end()));
    check(groups[1].size() == 2 && groups[2].size() == 4, "missing rank interval", ext);
}
void dynamic_bindings() {
    exact(".js", K::Rename,
          "function f(){let cnt=1; {cnt+=2;} return cnt;}\n",
          "function f(){let count=1; {count+=2;} return count;}\n");
    exact(".js", K::Rename,
          "function f(obj){const idx=obj.idx; return {idx:idx, text:'idx'};}\n",
          "function f(obj){const index=obj.idx; return {idx:index, text:'idx'};}\n");
    exact(".py", K::Rename,
          "def f(x):\n    cnt = 1\n    if x:\n        cnt = cnt + x\n    cnt += 2\n    return cnt\n",
          "def f(x):\n    count = 1\n    if x:\n        count = count + x\n    count += 2\n    return count\n");
    exact(".py", K::Rename,
          "def f(xs):\n    for idx in xs:\n        print(idx, 'idx')\n",
          "def f(xs):\n    for index in xs:\n        print(index, 'idx')\n");
    for (View ext : {".js", ".py"}) {
        auto c = cover(ext == ".js" ? "function f(){let cnt=1; const idx=cnt+2; cnt+=idx; return cnt;}"
                                    : "def f():\n    cnt=1\n    idx=cnt+2\n    cnt+=idx\n    return cnt\n", ext);
        check(count(c, K::Rename) == 2, "two independent bindings", c[0].text);
        for (K k : {K::Mirror, K::Schedule, K::Update, K::Commute})
            check(!count(c, k), "untyped integer operation", c[0].text);
        for (unsigned mask = 0; mask < 8; ++mask) {
            auto w = read_bits(c);
            unsigned j = 0;
            for (size_t i = 0; i < w[0].size(); ++i) {
                unsigned bit = c[0].sites[i].kind == K::Rename ? j++ : 2;
                w[0][i] ^= (mask >> bit) & 1;
            }
            cycle(c, w);
        }
    }
}
void reflow_readback() {
    string src;
    for (int i = 0; i < 480; ++i)
        src += "function f" + std::to_string(i) + "(x){return call(x);}\n";
    const string wrapped = "return (call(x));", padded = "return (\n call(x));";
    const string payload("\0js\xff", 4);
    check(!count(cover("function f(x){" + padded + "}", ".js"), K::Group),
          "padded JS return must not be writable", padded);
    for (View mode : {"rs", "voyager"}) {
        Options opt{string(32, 'r'), "flow", string(mode), "reflow"};
        auto marked = cover(src, ".js");
        auto plan = embed(marked, opt, payload);
        string text = marked[0].text;
        check(plan.mode == mode && extract(cover(text, ".js"), opt) == payload, "clean readback", mode);
        size_t changed = 0;
        for (size_t pos = 0; (pos = text.find(wrapped, pos)) != string::npos; pos += padded.size()) {
            text.replace(pos, wrapped.size(), padded);
            ++changed;
        }
        auto received = cover(text, ".js");
        const auto bits = read_bits(received);
        check(changed > 0 && count(received, K::Group) + changed == count(marked, K::Group),
              "formatter must erase every padded Group from the writer", mode);
        check(!extract(received, opt), "reflow accepted without repair", mode);
        opt.repair_sync = true;
        check(extract(received, opt) == payload, "reflow recovery", mode);
        opt.key[0] ^= 1;
        check(!extract(received, opt), "wrong reflow key", mode);
        check(received[0].text == text && read_bits(received) == bits, "repair mutated input", mode);
        // Inverting the remaining writable groups must not unwrap a padded
        // return: the newline would trigger JS automatic semicolon insertion.
        auto out = cycle(received, flip(received, K::Group));
        size_t kept = 0;
        for (size_t pos = 0; (pos = out.find(padded, pos)) != string::npos; pos += padded.size())
            ++kept;
        check(kept == changed, "writer touched read-only groups", mode);
    }
}
void bodyless_cpp() {
    // The pinned grammar rejects deleted free functions; fail closed there.
    check(!count(cover("void f(int cnt) = delete;", ".cpp"), K::Rename),
          "deleted free function binding", "void f(int cnt) = delete;");
    // A deleted/defaulted definition has no body node. Its parameters are
    // not writable, but the next real definition must still be analyzed.
    for (View src : {"struct X { X(const X& obj) = delete; void f(int cnt) = delete; };",
                     "struct X { void f(int cnt) = delete; };",
                     "struct X { X(const X& cnt) = default; };",
                     "struct X { X() = default; ~X() = default; };",
                     "struct X { X(const X& obj) = default; };"}) {
        check(!count(cover(src, ".cpp"), K::Rename), "bodyless C++ binding", src);
        string prefix = string(src) + "\n";
        exact(".cpp", K::Rename, prefix + "int g(){int cnt=1; return cnt;}\n",
              prefix + "int g(){int count=1; return count;}\n");
    }
}
void safety_regressions() {
    string failures;
    auto reject = [&](View ext, K k, View src) {
        if (count(cover(src, ext), k))
            failures += string(ext) + " unsafe site: " + string(src) + "\n";
    };
    for (View src : {"function f(){let cnt=1; return eval('cnt');}",
                     "function f(){let cnt=1; return {cnt};}",
                     "function f(){let cnt=1; {const count=2; return cnt+count;}}",
                     "function f(){const cnt=class {}; return cnt.name;}",
                     "function f(){let cnt=1; return c\\u006et;}",
                     "function f(){let cnt=1; return ev\\u0061l('cnt');}"})
        reject(".js", K::Rename, src);
    for (View src : {"def f(cnt):\n    cnt=1\n    return cnt\n",
                     "def f():\n    global cnt\n    cnt=1\n    return cnt\n",
                     "def f(count):\n    cnt=1\n    return cnt+count\n",
                     "def f():\n    cnt=1\n    return f'{cnt=}'\n",
                     "def f():\n    cnt=1\n    return locals()['cnt']\n",
                     "def f():\n    cnt=1\n    return vars()['cnt']\n",
                     "def f():\n    cnt=1\n    return eval('cnt')\n",
                     "def f():\n    cnt=1\n    exec('print(cnt)')\n",
                     "def f():\n    cnt=1\n    return sys._getframe().f_locals['cnt']\n"})
        reject(".py", K::Rename, src);
    for (View ext : {".c", ".cpp"})
        reject(ext, K::Rename, "#ifdef FLAG\n#define count 1\n#endif\nint f(void){int cnt=2; return cnt;}\n");
    reject(".cpp", K::Update, "struct size_t { size_t operator++(int); }; void f(){size_t a; a++;}");
    reject(".cpp", K::Mirror, "struct size_t { bool operator<(size_t) const; }; "
                             "bool f(){size_t a; size_t b; return a<b;}");
    reject(".py", K::Rename, "def f():\n    direction=1\n    return dir()\n");
    reject(".py", K::Rename, "def f():\n    direction=1\n    dir=2\n    return direction+dir\n");
    reject(".py", K::Rename, "def f():\n    cnt=1\n    return dir()\n");
    reject(".cpp", K::Commute, "struct X { int operator+(int) const; }; using size_t = X; "
                              "int f(){size_t a; int b=1; return a+b;}");
    for (View ext : {".c", ".cpp"}) {
        reject(ext, K::Rename, "int f(void){extern int cnt; return cnt;}");
        // The callback's prototype parameter does not bind the global use.
        reject(ext, K::Rename, "int cnt; int f(void (*cb)(int cnt)){return cnt;}");
        reject(ext, K::Rename, "int cnt; int f(void){void cb(int cnt); return cnt;}");
    }
    // Fullwidth c normalizes to ASCII c: one aliases the source binding,
    // the other would capture the proposed target name after conversion.
    for (View src : {"def f():\n    cnt=1\n    return \uFF43nt + 1\n",
                     "def f():\n    cnt=1\n    \uFF43ount=2\n    return cnt + \uFF43ount\n"}) {
        check(!scan(src, ".py", "syntax").empty(), "NFKC fixture did not parse", src);
        reject(".py", K::Rename, src);
    }
    check(failures.empty(), "safety regressions", failures);
}
} // namespace flow_unit

void flow_tests() {
    using namespace flow_unit;
    dynamic_bindings();
    direction_drift();
    short_name_closure();
    reflow_readback();
    for (View ext : {".c", ".cpp"}) {
        bindings(ext);
        exact(ext, K::Mirror, "int f(void){int a=1; int b=2; return a < b;}",
              "int f(void){int a=1; int b=2; return b > a;}");
        exact(ext, K::Update, "int f(void){int a=1; a++; return a;}",
              "int f(void){int a=1; ++a; return a;}");
        dag(ext);
        partitions(ext);
        commute(ext);
        coupled(ext);
        boundaries(ext);
    }
    bodyless_cpp();
    safety_regressions();
}
