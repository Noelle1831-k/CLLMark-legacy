// Carrier simulation for the BCH synchronization decoder. No sample execution.
#include "mark.hpp"
#include <charconv>
#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <omp.h>
#include <random>
#include <set>
#include <sstream>
#include <tuple>
using namespace mark;
using namespace std;
using Clock = chrono::steady_clock;
constexpr int quota = 15;
Options base() {
    Options o;
    o.key = string(32, 'S');
    o.mode = "bch";
    o.context = "sync-v1";
    return o;
}
Bytes flat(const Cover &c) {
    Bytes b;
    for (auto &w : read_bits(c))
        b.insert(b.end(), w.begin(), w.end());
    return b;
}
// Edit in global carrier order, retaining file boundaries and the unused tail.
Cover channel(Cover c, int p, int drop, const Bytes &add) {
    for (auto &f : c) {
        auto &v = f.sites;
        if (p > int(v.size())) {
            p -= v.size();
            continue;
        }
        if (!add.empty()) {
            for (Byte b : add)
                v.insert(v.begin() + p++, Site{Site::Gap, 0, 0, b, 1});
            return c;
        }
        int k = min(drop, int(v.size()) - p);
        v.erase(v.begin() + p, v.begin() + p + k);
        drop -= k;
        p = 0;
        if (!drop)
            return c;
    }
    throw runtime_error("channel bounds");
}
struct Sample {
    string id, lang, bin, msg;
    Cover orig, marked;
    int n;
};
struct Row {
    string kind;
    int k, noise, pos, flips, on;
    char outcome;
    long long ns;
    int pos2 = -1, insert1 = -1, insert2 = -1;
};
vector<Row> test(const Sample &s, unsigned seed) {
    vector<Row> rows;
    auto pair_test = [&](const Cover &c, string kind, int k, int noise, int p, int flips, bool neg) {
        auto o = base();
        if (kind == "wrong" || kind.starts_with("wrong_"))
            o.key[0] ^= 1;
        for (int j = 0; j < 2; ++j) {
            int on = j ^ int((rows.size() / 2 + unsigned(s.msg[0] & 1)) % 2);
            o.repair_sync = on;
            auto t = Clock::now();
            auto got = extract(c, o);
            auto dt = chrono::duration_cast<chrono::nanoseconds>(Clock::now() - t).count();
            char result = !got ? 'N' : neg ? 'F' : *got == s.msg ? 'C' : 'W';
            rows.push_back({kind, k, noise, p, flips, on, result, dt});
        }
    };
    pair_test(s.orig, "unmarked", 0, 0, -1, 0, true);
    pair_test(s.marked, "wrong", 0, 0, -1, 0, true);
    pair_test(s.marked, "clean", 0, 0, -1, 0, false);
    auto bits = flat(s.marked);
    for (int ins : {0, 1})
        for (int k = 1; k <= 4; k++) {
            string tag = s.id + ":" + to_string(seed) + ":" + to_string(ins) + ":" + to_string(k);
            seed_seq seq(tag.begin(), tag.end());
            mt19937 rng(seq);
            int p = uniform_int_distribution<int>(0, s.n - (ins ? 1 : k))(rng);
            Bytes add(ins ? k : 0);
            for (auto &b : add)
                b = rng() & 1;
            auto c = channel(s.marked, p, ins ? 0 : k, add);
            auto ref = bits;
            if (ins)
                ref.insert(ref.begin() + p, add.begin(), add.end());
            else
                ref.erase(ref.begin() + p, ref.begin() + p + k);
            int flips = 0;
            for (int noise : {0, 1}) {
                if (noise) {
                    size_t i = 0;
                    for (auto &f : c)
                        for (auto &a : f.sites) {
                            if (bernoulli_distribution(0.01)(rng)) {
                                ++flips;
                                a.bit ^= 1;
                                ref.at(i) ^= 1;
                            }
                            ++i;
                        }
                }
                if (flat(c) != ref)
                    throw runtime_error("readback mismatch");
                pair_test(c, ins ? "ins" : "del", k, noise, p, flips, false);
            }
        }
    // Both coordinates refer to the original stream. Edit right to left so that
    // the left coordinate never needs adjustment. All arms share random draws.
    string tag = s.id + ":" + to_string(seed) + ":double";
    seed_seq seq(tag.begin(), tag.end());
    mt19937 rng(seq);
    int third = s.n / 3;
    int left = uniform_int_distribution<int>(0, third - 1)(rng);
    int right = uniform_int_distribution<int>(s.n - third, s.n - 1)(rng);
    int a = rng() & 1, b = rng() & 1;
    for (string ops : {"II", "ID", "DI", "DD"}) {
        auto damaged = [&](const Cover &src) {
            auto c = channel(src, right, ops[1] == 'D', ops[1] == 'I' ? Bytes{Byte(b)} : Bytes{});
            c = channel(move(c), left, ops[0] == 'D', ops[0] == 'I' ? Bytes{Byte(a)} : Bytes{});
            auto input = flat(src);
            Bytes ref;
            for (int i = 0; i < int(input.size()); ++i) {
                if (i == left || i == right) {
                    if (ops[i == right ? 1 : 0] == 'D')
                        continue;
                    ref.push_back(i == left ? a : b);
                }
                ref.push_back(input[i]);
            }
            if (flat(c) != ref)
                throw runtime_error("double readback mismatch: " + s.id);
            return c;
        };
        auto marked = damaged(s.marked);
        for (string prefix : {"", "wrong_", "unmarked_"}) {
            auto start = rows.size();
            if (prefix == "unmarked_")
                pair_test(damaged(s.orig), prefix + ops, 2, 0, left, 0, true);
            else
                pair_test(marked, prefix + ops, 2, 0, left, 0, !prefix.empty());
            for (size_t i = start; i < rows.size(); ++i) {
                rows[i].pos2 = right;
                rows[i].insert1 = ops[0] == 'I' ? a : -1;
                rows[i].insert2 = ops[1] == 'I' ? b : -1;
            }
        }
    }
    return rows;
}
struct Stats {
    int count = 0, correct = 0, wrong = 0, none = 0, fp = 0;
    long long ns = 0;
    void push(Row r) {
        ++count;
        correct += r.outcome == 'C';
        wrong += r.outcome == 'W';
        none += r.outcome == 'N';
        fp += r.outcome == 'F';
        ns += r.ns;
    }
};
int main(int argc, char **argv) {
    unsigned seed = 47585;
    map<string, vector<string>> roster;
    set<string> unique;
    string list;
    if (argc < 2) {
        cerr << "usage: sync-audit ROOT [--paths FILE] [--seed UINT32]\n";
        return 2;
    }
    for (int i = 2; i < argc; i += 2) {
        if (i + 1 == argc)
            return 2;
        string opt = argv[i], value = argv[i + 1];
        if (opt == "--paths" && !value.empty())
            list = value;
        else if (opt == "--seed") {
            auto end = value.data() + value.size();
            auto parsed = from_chars(value.data(), end, seed);
            if (parsed.ec != errc{} || parsed.ptr != end)
                return 2;
        } else
            return 2;
    }
    // One dataset-relative group/task/lang/src per line. Preserve order within language.
    if (!list.empty()) {
        ifstream in(list);
        for (string id; getline(in, id);) {
            if (!id.empty() && id.back() == '\r')
                id.pop_back();
            if (id.empty())
                continue;
            fs::path path(id);
            string lang = path.parent_path().filename().string();
            if (distance(path.begin(), path.end()) != 4 ||
                (*path.begin() != "projects" && *path.begin() != "projects_model_b") ||
                path.lexically_normal().generic_string() != id || path.filename() != "src" ||
                (lang != "c" && lang != "cpp" && lang != "py" && lang != "js") ||
                !unique.insert(id).second) {
                cerr << "invalid or duplicate path: " << id << endl;
                return 2;
            }
            roster[lang].push_back(id);
        }
        if (!in.eof() || unique.empty())
            return 2;
    }
    cerr << "seed=" << seed << " listed=" << unique.size() << endl;
    fs::path root = argv[1];
    vector<Sample> samples;
    map<pair<string, string>, int> counts;
    for (string lang : {"c", "cpp", "js", "py"}) {
        vector<string> ids;
        if (!list.empty())
            ids = roster[lang];
        else {
            for (string group : {"projects", "projects_model_b"})
                for (auto &d : fs::directory_iterator(root / group)) {
                    string id = group + "/" + d.path().filename().string() + "/" + lang + "/src";
                    if (fs::is_directory(root / id))
                        ids.push_back(id);
                }
            sort(ids.begin(), ids.end());
            mt19937 pick(seed);
            shuffle(ids.begin(), ids.end(), pick);
        }
        int used = 0, small = 0, full = 0, errors = 0;
        for (auto &id : ids) {
            if (list.empty() && used == quota * 4)
                break;
            auto o = base();
            auto c = load(root / id, o.style);
            if (c.empty() || capacity(c, o).bch < 4) {
                ++small;
                continue;
            }
            int m = flat(c).size(), n = min(m, 2047);
            string bin = m < 220 ? "lt220" : m < 300 ? "220-299" : m < 400 ? "300-399" : "ge400";
            auto &cnt = counts[{lang, bin}];
            if (list.empty() && cnt == quota) {
                ++full;
                continue;
            }
            seed_seq seq(id.begin(), id.end());
            mt19937 gen(seq);
            string msg(4, 0);
            for (char &x : msg)
                x = char(gen() & 255);
            auto marked = c;
            Report plan;
            try {
                plan = embed(marked, o, msg);
            } catch (const exception &e) {
                cerr << "embed skip " << id << " " << e.what() << '\n';
                ++errors;
                continue;
            }
            if (plan.mode != "bch" || plan.symbols != n || read_bits(marked) != plan.target)
                throw runtime_error("embed mismatch: " + id);
            samples.push_back({id, lang, bin, msg, move(c), move(marked), n});
            ++cnt;
            ++used;
        }
        cerr << lang << " selected=" << used << " insufficient=" << small << " bin_full=" << full
             << " embed_errors=" << errors << endl;
    }
    if (!list.empty() && samples.size() != unique.size())
        return 5;
    if (samples.empty())
        return 3;
    vector<vector<Row>> results(samples.size());
    auto start = Clock::now();
#pragma omp parallel for schedule(dynamic, 1) num_threads(4)
    for (int i = 0; i < int(samples.size()); i++)
        results[i] = test(samples[i], seed);
    cerr << "test_wall_s=" << chrono::duration<double>(Clock::now() - start).count() << endl;
    map<tuple<string, string, int, int, int>, Stats> stats;
    cout << "id\tbin\ttotal\tn\tkind\tk\tnoise_"
            "pct\tpos\tflips\ton\toutcome\tns\tpos2\tinsert1\tinsert2\n";
    for (size_t i = 0; i < samples.size(); i++) {
        auto &s = samples[i];
        auto m = flat(s.marked).size();
        for (auto &r : results[i]) {
            cout << s.id << '\t' << s.bin << '\t' << m << '\t' << s.n << '\t' << r.kind << '\t' << r.k
                 << '\t' << r.noise << '\t' << r.pos << '\t' << r.flips << '\t' << r.on << '\t' << r.outcome
                 << '\t' << r.ns << "\t" << r.pos2 << "\t" << r.insert1 << "\t" << r.insert2 << '\n';
            stats[{"all", r.kind, r.k, r.noise, r.on}].push(r);
            if (r.pos2 >= 0 && r.kind.size() == 2) {
                for (string group : {string("all"), s.bin, s.lang})
                    stats[{group, "double", 2, 0, r.on}].push(r);
            } else if (r.k && r.pos2 < 0)
                for (string group : {string("all"), s.bin, s.lang})
                    stats[{group, "mixed", 0, r.noise, r.on}].push(r);
        }
    }
    cerr << "group kind k noise_pct on trials correct correct_pct wrong none fp mean_ms\n";
    for (auto &[key, a] : stats) {
        auto &[group, kind, k, noise, on] = key;
        cerr << group << ' ' << kind << ' ' << k << ' ' << noise << ' ' << on << ' ' << a.count << ' '
             << a.correct << ' ' << 100. * a.correct / a.count << ' ' << a.wrong << ' ' << a.none << ' '
             << a.fp << ' ' << a.ns / 1e6 / a.count << '\n';
    }
    return list.empty() && samples.size() < 100 ? 4 : 0;
}
