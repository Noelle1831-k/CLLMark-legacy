#include "mark.hpp"
#include <bit>
#include <iostream>
#include <numeric>
#include <random>
#include <set>

namespace {
using namespace mark;
std::mt19937 rng(0x50414345);
int checks = 0;
void require(bool ok, View message) {
    checks++;
    if (!ok)
        throw std::runtime_error(string(message));
}
void trellis_tests() {
    require(convolution({1}) == Bytes{1, 1, 0, 1, 0, 0, 1, 1, 1, 1, 1, 0, 1, 1, 0, 0},
            "impulse generators");
    for (int n : {1, 2, 3, 7, 50, 256}) {
        Bytes raw(n);
        for (auto &b : raw)
            b = rng();
        auto code = convolution(raw);
        require(viterbi(code) == raw, "clean Viterbi");
        code[rng() % code.size()] ^= 1;
        require(viterbi(code) == raw, "Viterbi substitution");
    }
    // Exhaustive ML oracle on the shortest circular trellis.
    for (int i = 0; i < 80; i++) {
        Bytes b(16);
        for (auto &x : b)
            x = rng() & 1;
        auto distance = [&](Byte c) {
            auto word = convolution({c});
            int d = 0;
            for (int j = 0; j < 16; j++)
                d += b[j] != word[j];
            return d;
        };
        int best = distance(viterbi(b)[0]);
        for (int j = 0; j < 256; j++)
            require(best <= distance(j), "tail-biting optimum");
    }
}
void rs_tests() {
    for (int trial = 0; trial < 350; trial++) {
        int n = 10 + rng() % 247, k = 1 + rng() % n, e = (n - k) / 2;
        Bytes raw(k), xs(256), ys(n), out(256), rows(65536);
        for (auto &c : raw)
            c = rng();
        raw.back() |= 1;
        std::iota(xs.begin(), xs.end(), 0);
        std::shuffle(xs.begin(), xs.end(), rng);
        cll_eval(raw.data(), k, out.data());
        for (int i = 0; i < n; i++)
            ys[i] = out[xs[i]] ^ (i < e ? 1 + rng() % 255 : 0);
        int count = cll_candidates(xs.data(), ys.data(), n, 1, rows.data());
        bool found = false;
        for (int j = 0; j < count; j++)
            if (std::equal(raw.begin(), raw.end(), rows.begin() + j * 256))
                found = true;
        require(found, "RS unique decoding radius");
        xs[1] = xs[0];
        require(!cll_candidates(xs.data(), ys.data(), n, 1, rows.data()), "reject repeated coordinates");
    }
    std::array<uint64_t, 256> paths{}, cost{};
    Bytes cols{1, 2, 4, 8, 16, 32, 64, 128, 61, 78, 120, 211}, weights{2, 3, 4, 4, 2, 3, 3, 2, 1, 4, 4, 1};
    cll_table(cols.data(), weights.data(), 12, 51, paths.data(), cost.data());
    for (unsigned mask = 0; mask < 4096; mask++) {
        int syndrome = 51;
        uint64_t weight = 0;
        for (int i = 0; i < 12; i++)
            if (mask >> i & 1) {
                syndrome ^= cols[i];
                weight += weights[i];
            }
        require(cost[syndrome] <= weight, "minimum distortion");
    }
}
void bch_tests() {
    for (int n : {80, 110, 150, 170, 199, 200, 201, 255, 256, 511, 512, 701, 1023, 1024, 1300, 2047})
        for (int t = 0; t < 8; t++) {
            Bytes b(n);
            for (auto &v : b)
                v = rng() & 1;
            int r = cll_binary(nullptr, n, 0);
            auto raw = b;
            require(r > 0 && r < n && cll_binary(b.data(), n, 1) == 0, "BCH parity");
            require(std::equal(b.begin() + r, b.end(), raw.begin() + r), "systematic bits");
            auto code = b;
            vector<int> idx(n);
            std::iota(idx.begin(), idx.end(), 0);
            std::shuffle(idx.begin(), idx.end(), rng);
            int errors = (n + 19) / 20;
            for (int i = 0; i < errors; i++)
                b[idx[i]] ^= 1;
            require(cll_binary(b.data(), n, 2) == errors && b == code, "BCH designed radius");
        }
}
Cover fixture(int files, int sites) {
    Cover c;
    for (int i = 0; i < files; i++) {
        File f{std::to_string(i) + ".py", {}, {}};
        for (int j = 0; j < sites; j++)
            f.text += "value = 1 + 2\n";
        f.sites = scan(f.text, ".py", "syntax");
        require(int(f.sites.size()) == sites, "fixture size");
        c.push_back(std::move(f));
    }
    return c;
}
void carrier_tests() {
    for (auto ext : {".c", ".cpp", ".js", ".py"}) {
        string source = View(ext) == ".py"   ? "def f(x, y):\n    v = 'ok'\n    return x + y\n"
                        : View(ext) == ".js" ? "function f(x, y){let v = 'ok'; return x+y;}\n"
                                             : "int f(int x, int y){int v = x+y; return v+1;}\n";
        for (auto style : {"subtle", "syntax", "dense", "stable"}) {
            Cover c{{string("demo") + ext, source, scan(source, ext, style)}};
            auto original = read_bits(c);
            require(!original[0].empty(), "no sites");
            auto next = original;
            for (auto &b : next[0])
                b ^= 1;
            rewrite(c, next, style);
            require(read_bits(c) == next, "carrier cycle");
            rewrite(c, original, style);
            require(c.front().text == source, "byte restore");
        }
    }
    for (auto ext : {".c", ".cpp", ".js"}) {
        const string decl = View(ext) == ".js" ? "function f()" : "int f()";
        auto a = scan(decl + "{return (foo(3,4));}", ext, "stable");
        auto b = scan(decl + " {\n  return (foo(3,\n              4));\n}", ext, "stable");
        require(a.size() == 1 && b.size() == 1 && a[0].bit == b[0].bit, "line reflow synchronization");
    }
    require(scan("T f(){T x; return x;}", ".cpp", "syntax").empty(), "NRVO");
    require(scan("x = (", ".py", "syntax").empty(), "parse error");
    require(scan("v = 0\n", ".py", "subtle").empty(), "no unnecessary atomic grouping");
    require(scan("#define X(a) ((a)+1)\n", ".c", "dense").empty(), "macro body");
}
void end_to_end() {
    string msg("\0x\xff\0", 4);
    for (auto mode : {"rs", "bch", "voyager", "auto"}) {
        Options opt{string(32, 's'), "syntax", mode, "test"};
        auto cover = fixture(8, 80);
        require(!extract(cover, opt), "clean positive");
        auto plan = embed(cover, opt, msg);
        require(plan.edits > 0 && plan.edits < 400, "edit count");
        auto blind = opt;
        blind.mode = "auto";
        require(extract(cover, blind) == msg, "independent readback");
        auto wrong = blind;
        wrong.key[3] ^= 1;
        require(!extract(cover, wrong), "wrong key");
        wrong = blind;
        wrong.context = "unrelated";
        require(!extract(cover, wrong), "wrong context");
        auto damaged = cover;
        if (plan.mode == "bch") {
            auto target = read_bits(damaged);
            for (int i = 4; i < 68; i++)
                target[1][i] ^= 1;
            rewrite(damaged, target, opt.style);
            require(extract(damaged, opt) == msg, "burst erasure windows");
        }
        auto missing = cover;
        missing.erase(missing.begin() + 3);
        opt.repair = true;
        require(extract(missing, opt) == msg, "whole file loss");
        opt.max_edits = 0;
        auto unchanged = read_bits(cover);
        bool refused = false;
        try {
            embed(cover, opt, "new");
        } catch (const NoSpace &) {
            refused = true;
        }
        require(refused && read_bits(cover) == unchanged, "edit budget atomicity");
    }
    {
        auto c = fixture(80, 64);
        Options sparse{string(32, 'q'), "syntax", "rs", "sparse"};
        sparse.packets = 32;
        auto plan = embed(c, sparse, msg);
        require(plan.edits < 100, "packet budget");
        c.erase(c.begin());
        require(extract(c, sparse) == msg, "packet budget file deletion");
    }
    auto large = fixture(4, 4000);
    Options opt{string(32, 'y'), "syntax", "rs", "bundle"};
    opt.stripes = 4;
    string data(310, 0);
    for (auto &ch : data)
        ch = char(rng());
    require(capacity(large, opt).rs >= 310, "stripe capacity");
    embed(large, opt, data);
    require(extract(large, opt) == data, "multi-frame binary payload");
    for (auto &f : large)
        for (int i = 1000; i < 2000; i++)
            f.sites[i].bit = 0;
    require(extract(large, opt) == data, "lost inner stripe");
    for (auto &f : large)
        for (int i = 0; i < 1000; i++)
            f.sites[i].bit = 0;
    require(!extract(large, opt), "missing two stripes");
}
void sync_tests() {
    Options opt{string(32, 'b'), "syntax", "bch", "sync"};
    std::mt19937 gen(731);
    // First one-byte frame, radius steps, field transitions and the capped prefix.
    require(capacity(fixture(1, 135), opt).bch == 0, "short BCH frame");
    for (int sites : {136, 200, 201, 255, 256, 511, 512, 1023, 1024, 2046, 2047, 2049, 2060}) {
        int n = std::min(sites, 2047);
        auto marked = fixture(1, sites);
        string msg = sites == 136 ? string(1, 0) : string("\0x\xff", 3);
        require(embed(marked, opt, msg).symbols == n, "BCH prefix length");
        auto repair = opt;
        repair.repair_sync = true;
        require(extract(marked, repair) == msg, "clean sync readback");
        // Apply the right edit first so both positions refer to the original prefix.
        if (sites == 256 || sites == 511 || sites == 2060) {
            for (bool left_insert : {false, true})
                for (bool right_insert : {false, true}) {
                    auto pair_check = [&](int left, int right) {
                        auto damaged = marked;
                        auto &v = damaged.front().sites;
                        auto edit = [&](int pos, bool insert) {
                            if (insert) {
                                Site extra = v[pos];
                                extra.bit ^= 1;
                                v.insert(v.begin() + pos, extra);
                            } else
                                v.erase(v.begin() + pos);
                        };
                        edit(right, right_insert);
                        edit(left, left_insert);
                        require(extract(damaged, repair) == msg,
                                string("double sync sites=") + std::to_string(sites) +
                                    (left_insert ? " insert@" : " delete@") + std::to_string(left) +
                                    (right_insert ? " insert@" : " delete@") + std::to_string(right));
                    };
                    pair_check(0, n - 1);
                    pair_check(n / 4, 3 * n / 4);
                    if (sites == 256) {
                        pair_check(0, n / 2);
                        pair_check(n / 2, n - 1);
                    }
                }
        }
        auto check = [&](int len, bool insert, int gap) {
            auto damaged = marked;
            auto &v = damaged.front().sites;
            // Flip distinct surviving encoded sites, never the inserted run or unused tail.
            vector<int> idx;
            for (int i = 0; i < n; i++)
                if (insert || i < gap || i >= gap + len)
                    idx.push_back(i);
            std::shuffle(idx.begin(), idx.end(), gen);
            const int t = (n + 19) / 20;
            for (int i = 0; i < t - t / 3; i++)
                v[idx[i]].bit ^= 1;
            if (insert) {
                vector<Site> run(len, v.front());
                for (auto &site : run)
                    site.bit = gen() & 1;
                v.insert(v.begin() + gap, run.begin(), run.end());
            } else
                v.erase(v.begin() + gap, v.begin() + gap + len);
            if (sites == 256 && len == 4 && gap == 0) {
                require(!extract(damaged, opt), "sync must be opt-in");
                auto wrong = repair;
                wrong.key[0] ^= 1;
                require(!extract(damaged, wrong), "sync wrong key");
                auto blind = repair;
                blind.mode = "auto";
                require(extract(damaged, blind) == msg, "auto sync");
            }
            require(extract(damaged, repair) == msg,
                    string(insert ? "insert" : "delete") + " sites=" + std::to_string(sites) +
                        " len=" + std::to_string(len) + " gap=" + std::to_string(gap));
        };
        for (bool insert : {false, true})
            for (int len = 1; len <= 4; len++) {
                int last = insert ? n : n - len;
                if (sites == 136) {
                    for (int gap = 0; gap <= last; gap++)
                        check(len, insert, gap);
                } else if (sites == 256) {
                    for (int gap : {0, 1, last / 2, last - 1, last})
                        check(len, insert, gap);
                } else
                    check(len, insert, 1 + int(gen() % (last - 1)));
            }
    }
}

void voyager_sync_tests() {
    Options opt{string(32, 'v'), "syntax", "voyager", "single-site"};
    const string msg("\0v\xff\0", 4);
    auto repair = opt;
    repair.repair_sync = true;
    // Deleting from 288/304 loses a complete packet; inserting into 303 gains one.
    for (int n : {288, 303, 304}) {
        auto marked = fixture(1, n);
        const string label = "Voyager sync n=" + std::to_string(n);
        require(embed(marked, opt, msg).mode == "voyager", label + " embed");
        require(extract(marked, repair) == msg, label + " clean");
        for (int pos : std::set<int>{0, 15, 16, 17, 143, 144, 145, n / 2, 287, 288, n - 1, n}) {
            for (int bit : {-1, 0, 1}) {
                if (bit < 0 && pos == n)
                    continue;
                auto damaged = marked;
                auto &v = damaged.front().sites;
                if (bit < 0)
                    v.erase(v.begin() + pos);
                else {
                    Site extra = v.front();
                    extra.bit = Byte(bit);
                    v.insert(v.begin() + pos, extra);
                }
                require(extract(damaged, repair) == msg,
                        label + (bit < 0 ? " delete" : " insert=" + std::to_string(bit)) +
                            " pos=" + std::to_string(pos));
            }
        }
    }
}

void parity_tests() {
    Options opt{string(32, 'p'), "syntax", "bch", "parity"};
    require(opt.parity_stripes == 1, "default parity");
    auto base = fixture(3, 6 * 160);
    const int width = capacity(fixture(3, 160), opt).bch - 10; // bundle stamp and length
    require(width > 1, "stripe payload room");
    opt.stripes = 6;
    for (int p : {2, 3}) {
        opt.parity_stripes = p;
        int cap = capacity(base, opt).bch;
        require(cap == (6 - p) * width, "capacity counts data stripes only");
        string msg(cap, 0);
        for (int i = 1; i < cap; i++)
            msg[i] = char(i * 73);
        msg[1] = char(255);
        msg.back() = 0;
        auto marked = base;
        bool refused = false;
        try {
            embed(marked, opt, msg + "!");
        } catch (const NoSpace &) {
            refused = true;
        }
        require(refused && read_bits(marked) == read_bits(base), "stripe capacity + 1");
        embed(marked, opt, msg);
        require(extract(marked, opt) == msg, "exact stripe capacity");
        auto wrong = opt;
        wrong.key[0] ^= 1;
        require(!extract(marked, wrong), "stripe wrong key");
        msg.erase(msg.begin() + 2); // force padding while retaining the trailing NUL
        marked = base;
        embed(marked, opt, msg);
        for (unsigned mask = 0; mask < 64; mask++) {
            auto damaged = marked;
            for (auto &file : damaged) {
                auto &v = file.sites;
                for (size_t i = 0; i < 6; i++)
                    if (mask & (1u << i))
                        for (size_t j = v.size() * i / 6; j < v.size() * (i + 1) / 6; j++)
                            v[j].bit = 0;
            }
            auto got = extract(damaged, opt);
            require(std::popcount(mask) <= p ? got == msg : !got,
                    "stripe parity=" + std::to_string(p) + " loss mask=" + std::to_string(mask));
        }
    }
}
} // namespace
void flow_tests();
int main() try {
    flow_tests();
    trellis_tests();
    rs_tests();
    bch_tests();
    carrier_tests();
    end_to_end();
    sync_tests();
    voyager_sync_tests();
    parity_tests();
    std::cout << checks << " checks passed\n";
} catch (const std::exception &e) {
    std::cerr << "test failure: " << e.what() << '\n';
    return 1;
}
