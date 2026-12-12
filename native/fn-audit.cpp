// Function isolation audit. A row is a leaf, not a project or submission.
#include "function.hpp"
#include "inventory.hpp"
#include <fstream>
#include <omp.h>

namespace {
constexpr auto audit_key = "CLLMark/public-audit-key/v1";
struct Row {
    int bits{}, t{}, edits{}, clean{}, wrong{}, one{}, five{}, burst{}, reset{}, error{};
    string marked;
    std::array<int, 5> soft{};
    void print(std::ostream &out) const {
        out << '\t' << bits << '\t' << t << '\t' << edits << '\t' << clean << '\t' << wrong << '\t' << one
            << '\t' << five << '\t' << burst << '\t' << reset << '\t' << error;
    }
};
Row trial(const File &original, int bits, int tag, uint32_t message, View style = "orbit") {
    fn::Protocol p{audit_key, "audit", bits, tag, string(style)};
    Row result;
    if (!fn::plan(original.sites.size(), bits, tag).bits)
        return result;
    try {
        result.clean = bool(fn::read(original, p));
        File file = original;
        auto frame = fn::write(file, p, message);
        auto fresh = fn::observe(file.text, fs::path(file.name).extension().string(), p.style);
        auto exact = [&](const File &f) {
            auto recovered = fn::read(f, p);
            return recovered && recovered->layout.bits == frame.layout.bits &&
                   recovered->message == (bits ? message : message >> (32 - frame.layout.bits));
        };
        if (!exact(fresh))
            throw std::runtime_error("fresh decode mismatch");
        auto wrong = p;
        wrong.key[0] ^= 1;
        result.wrong = bool(fn::read(fresh, wrong));
        auto soft = [&](const File &f) {
            auto h = fn::repair(f, p);
            return h && h->message == frame.message;
        };
        bool measure_soft = style == "orbit" && tag == 64;
        if (measure_soft) {
            result.soft[0] = bool(fn::repair(original, p));
            result.soft[1] = bool(fn::repair(fresh, wrong));
        }
        result.bits = frame.layout.bits;
        result.edits = frame.edits;
        result.t = frame.layout.t;
        result.marked = std::move(file.text);
        std::mt19937 rng(message ^ 0x45eb37);
        size_t n = fresh.sites.size();
        vector<size_t> order(n);
        std::iota(order.begin(), order.end(), 0);
        std::shuffle(order.begin(), order.end(), rng);
        auto altered = fresh;
        altered.sites[order[0]].bit ^= 1;
        result.one = exact(altered);
        for (size_t i = 1; i < (n + 19) / 20; ++i)
            altered.sites[order[i]].bit ^= 1;
        result.five = exact(altered);
        if (measure_soft)
            result.soft[2] = soft(altered);
        altered = fresh;
        size_t len = (n + 9) / 10, off = rng() % (n - len + 1);
        for (size_t i = 0; i < len; ++i)
            altered.sites[off + i].bit ^= 1;
        result.burst = exact(altered);
        if (measure_soft)
            result.soft[3] = soft(altered);
        for (auto &s : fresh.sites)
            if (s.kind == Site::Group)
                s.bit = 0;
        result.reset = exact(fresh);
        if (measure_soft)
            result.soft[4] = soft(fresh);
    } catch (const std::exception &) {
        result = {};
        result.error = 1;
    }
    return result;
}
int baseline(const File &source, uint32_t message) {
    if (source.sites.size() < 96)
        return 0;
    Options p{audit_key, "flow", "auto", "audit"};
    Cover work{source};
    string bytes;
    for (int i = 0; i < 4; ++i)
        bytes += char(message >> (i * 8));
    try {
        embed(work, p, bytes);
        return extract(work, p) == bytes ? 32 : -1;
    } catch (const NoSpace &) {
        return 0;
    } catch (const std::exception &) {
        return -1;
    }
}
struct Record {
    string rows, counts;
};
Record measure(const fs::path &root, const fs::path &path, const fs::path &dir, int seed) {
    string source = read_file(root / path), ext = path.extension().string();
    auto inv = fn::inventory(source, ext);
    std::ostringstream out, count;
    std::mt19937 rng(seed);
    int usable = 0, errors = 0;
    std::array<size_t, 3> hits{};
    std::array<string, 3> output;
    size_t last = 0;
    for (auto [a, b] : inv.leaves) {
        View text = View(source).substr(a, b - a);
        uint32_t message = rng();
        out << path.generic_string() << '\t' << ext << '\t' << a << '\t' << text.size();
        for (auto &s : output)
            s.append(source, last, a - last);
        last = b;
        std::array<Row, 4> trials;
        int valid = 0, old = 0, flow = 0, orbit = 0, names = 0, trees = 0;
        if (fn::isolated(text, ext)) {
            try {
                File f{"unit" + ext, string(text), scan(text, ext, "flow")};
                flow = f.sites.size();
                old = baseline(f, message);
                trials[0] = trial(f, 32, 64, message, "flow");
                f.sites = scan(text, ext, "orbit");
                orbit = f.sites.size();
                for (auto &s : f.sites) {
                    names += s.kind == Site::Rename;
                    trees += s.kind == Site::TreeSwap;
                }
                trials[1] = trial(f, 32, 64, message);
                trials[2] = trial(f, 0, 64, message);
                trials[3] = trial(f, 0, 16, message);
                valid = 1;
                ++usable;
            } catch (const std::exception &) {
                ++errors;
                valid = -1;
            }
        }
        out << '\t' << valid << '\t' << flow << '\t' << orbit << '\t' << names << '\t' << trees << '\t'
            << old;
        for (const auto &t : trials)
            t.print(out);
        for (int j : {1, 2})
            for (int x : trials[j].soft)
                out << '\t' << x;
        out << '\n';
        for (size_t i = 0; i < output.size(); ++i) {
            const auto &r = trials[i == 2 ? 1 : i + 2];
            if (r.bits) {
                output[i] += r.marked;
                ++hits[i];
            } else
                output[i] += text;
        }
    }
    for (size_t i = 0; i < output.size(); ++i)
        if (hits[i]) {
            auto dest = dir / (i == 2 ? "fixed" : i ? "pilot" : "strong") / path;
            fs::create_directories(dest.parent_path());
            output[i].append(source, last);
            auto back = fn::inventory(output[i], ext);
            if (!back.parsed || back.leaves.size() != inv.leaves.size() ||
                back.definitions != inv.definitions)
                throw std::runtime_error("source structure changed during reinsertion");
            write_file(dest, output[i]);
        }
    count << path.generic_string() << '\t' << source.size() << '\t' << inv.parsed << '\t' << inv.definitions
          << '\t' << inv.leaves.size() << '\t' << usable << '\t' << hits[0] << '\t' << hits[1] << '\t'
          << errors << '\t' << hits[2] << '\n';
    return {out.str(), count.str()};
}
} // namespace
int main(int argc, char **argv) try {
    const auto scope = file_set(argc, argv);
    if (argc != 4)
        throw std::invalid_argument("fn-audit dataset|legacy ROOT NEW_DIR [--legacy-files]");
    fs::path root = fs::canonical(argv[2]), dir = fs::weakly_canonical(argv[3]);
    vector<fs::path> files;
    if (View(argv[1]) == "dataset") {
        for (auto &t : inventory(root, 1, scope))
            files.push_back(t.paths.at(0));
    } else if (View(argv[1]) == "legacy") {
        for (auto group : {"MBPP_G", "MBPP_H", "MBCPP_G", "MBCPP_H", "MBCP_G", "CodeNet_G", "CodeNet_H",
                           "MBJSP_G", "MBJSP_H"})
            for (auto &e : fs::recursive_directory_iterator(root / group))
                if (e.is_regular_file() && supported(e.path()))
                    files.push_back(e.path().lexically_relative(root));
    } else
        throw std::invalid_argument("unknown corpus");
    std::sort(files.begin(), files.end());
    auto relative = dir.lexically_relative(root);
    if (files.empty() || relative.empty() || *relative.begin() != ".." || !fs::create_directory(dir))
        throw std::invalid_argument("require a fresh output outside the corpus");
    std::ofstream rows(dir / "functions.tsv"), counts(dir / "files.tsv");
    rows.exceptions(std::ios::badbit | std::ios::failbit);
    counts.exceptions(std::ios::badbit | std::ios::failbit);
    rows << "path\text\tstart\tbytes\tisolated\tflow\torbit\tname_bits\ttree_bits\tv2";
    for (auto p : {"control", "fixed", "strong", "pilot"})
        for (auto field :
             {"bits", "t", "edits", "clean", "wrong", "one", "five", "burst", "reset", "error"})
            rows << '\t' << p << '_' << field;
    for (auto p : {"fixed", "strong"})
        for (auto f : {"clean", "wrong", "five", "burst", "reset"})
            rows << '\t' << p << "_soft_" << f;
    rows << '\n';
    counts << "path\tbytes\tparsed\tdefinitions\tleaves\tisolated\tstrong\tpilot\terrors\tfixed\n";
    vector<Record> results(files.size());
    std::atomic<int> failed{0};
#pragma omp parallel for schedule(dynamic, 1)
    for (size_t i = 0; i < files.size(); ++i) {
        try {
            results[i] = measure(root, files[i], dir, 31337 + i);
        } catch (const std::exception &) {
            ++failed;
        }
    }
    for (auto &r : results) {
        rows << r.rows;
        counts << r.counts;
    }
    rows.close();
    counts.close();
    std::cerr << "files=" << files.size() << " failed=" << failed << '\n';
    return failed != 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
