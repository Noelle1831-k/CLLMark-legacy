#include "inventory.hpp"
#include <omp.h>
using namespace mark;

namespace {
constexpr std::array kinds{Site::Rename, Site::Mirror, Site::Update, Site::Schedule, Site::Commute};
constexpr std::array labels{"Rename", "Mirror", "Update", "Schedule", "Commute"};
struct Stats {
    size_t bytes{}, stable{}, flow{}, active_files{}, failed_files{};
    std::array<size_t, kinds.size()> counts{};
    // Raw stable, stable under Flow key derivation, single layers, prefixes, real Flow.
    std::array<size_t, 3 + 2 * kinds.size()> pred{};
    void add(const Stats &s) {
        bytes += s.bytes;
        stable += s.stable;
        flow += s.flow;
        active_files += s.active_files;
        failed_files += s.failed_files;
        for (size_t i = 0; i < counts.size(); ++i)
            counts[i] += s.counts[i];
        for (size_t i = 0; i < pred.size(); ++i)
            pred[i] += s.pred[i];
    }
};
void columns(std::ostream &out) {
    out << "\tbytes\tstable\tflow";
    for (auto name : labels)
        out << '\t' << name;
    out << "\tpred4_stable\tpred4_base_flow_key";
    for (auto name : labels)
        out << "\tpred4_only_" << name;
    for (auto name : labels)
        out << "\tpred4_through_" << name;
    out << "\tpred4_flow\tactive_files\tfailed_files";
}
void values(std::ostream &out, const Stats &s) {
    out << '\t' << s.bytes << '\t' << s.stable << '\t' << s.flow;
    for (auto n : s.counts)
        out << '\t' << n;
    for (auto n : s.pred)
        out << '\t' << n;
    out << '\t' << s.active_files << '\t' << s.failed_files;
}
bool predict(const Cover &c, string style = "flow") {
    auto cap = capacity(c, Options{"CLLMark/public-audit-key/v1", style, "auto", "audit"});
    return std::max({cap.voyager, cap.rs, cap.bch}) >= 4;
}
string reason(View msg) {
    for (auto prefix : {"flow stage drift", "flow stage count changed", "invalid flow syntax",
                        "carrier synchronization failed", "overlapping semantic rewrites",
                        "unparsable semantic representative", "invalid flow target"})
        if (msg.starts_with(prefix))
            return prefix;
    return "exception";
}
string stress(const File &f) {
    Cover work{f};
    auto old = read_bits(work), target = old;
    for (auto &b : target.front())
        b ^= 1;
    string phase = "flip:";
    try {
        rewrite(work, target, "flow");
        if (read_bits(work) != target)
            return "flip:bits";
        phase = "restore:";
        rewrite(work, old, "flow");
        if (read_bits(work) != old)
            return "restore:bits";
        if (work.front().text != f.text)
            return "restore:bytes";
    } catch (const std::exception &e) {
        return phase + reason(e.what());
    }
    return {};
}
struct Row {
    Stats s;
    string failures, error;
};
Row run(Cover base) {
    Row row;
    auto &s = row.s;
    Cover flow;
    for (auto &f : base) {
        s.bytes += f.text.size();
        flow.push_back({f.name, f.text, scan(f.text, fs::path(f.name).extension().string(), "flow")});
        for (auto &site : flow.back().sites) {
            if (site.kind <= Site::Gap)
                continue;
            auto it = std::find(kinds.begin(), kinds.end(), site.kind);
            if (it == kinds.end())
                throw std::runtime_error("unknown kind");
            ++s.counts[it - kinds.begin()];
        }
    }
    s.stable = size_of(base);
    s.flow = size_of(flow);
    s.pred[0] = predict(base, "stable");
    s.pred[1] = predict(base);
    // Keep original per-file partition. The normalized Flow base can differ from stable.
    Cover cumulative = base;
    for (size_t k = 0; k < kinds.size(); ++k) {
        Cover single = base;
        for (size_t i = 0; i < flow.size(); ++i)
            for (auto &site : flow[i].sites)
                if (site.kind == kinds[k]) {
                    single[i].sites.push_back(site);
                    cumulative[i].sites.push_back(site);
                }
        s.pred[2 + k] = predict(single);
        s.pred[2 + kinds.size() + k] = predict(cumulative);
    }
    s.pred.back() = predict(flow);
    for (size_t i = 0; i < flow.size(); ++i) {
        if (flow[i].sites.empty())
            continue;
        ++s.active_files;
        auto why = stress(flow[i]);
        if (!why.empty()) {
            ++s.failed_files;
            row.failures += "f" + std::to_string(i + 1) + ":" + why + ";";
        }
    }
    return row;
}
Row sample(const fs::path &root, const Task &task) {
    string phase = "load";
    try {
        Cover c;
        if (task.paths.empty())
            c = load(root / task.id / "src", "stable");
        else
            for (auto &path : task.paths) {
                auto &f = c.emplace_back(File{path.generic_string(), read_file(root / path), {}});
                f.sites = scan(f.text, path.extension().string(), "stable");
            }
        phase = "analysis";
        return run(std::move(c));
    } catch (const std::exception &e) {
        return {{}, {}, phase + ":" + reason(e.what())};
    }
}
struct Total {
    size_t measured{}, zero{}, failed{};
    Stats sum;
    void record(const Row &r) {
        ++measured;
        zero += !r.s.active_files;
        failed += !r.failures.empty();
        sum.add(r.s);
    }
};
} // namespace
int main(int argc, char **argv) try {
    if (argc == 2 && View(argv[1]) == "--self-test") {
        string text = "int add(int x, int y) { int z = x + y; return z + 1; }\n";
        auto r = run({{"demo.cpp", text, scan(text, ".cpp", "stable")}});
        if (!r.s.flow || !r.failures.empty() || r.s.bytes != text.size())
            return 1;
        std::cout << "synthetic roundtrip OK: " << r.s.flow << " sites\n";
        return 0;
    }
    const auto files = file_set(argc, argv);
    if (argc != 3 || (View(argv[2]) != "0" && View(argv[2]) != "1")) {
        std::cerr << "flow-audit ROOT 0|1 [--legacy-files] (projects|individual solutions)\n";
        return 2;
    }
    int group = argv[2][0] - '0';
    auto tasks = inventory(argv[1], group, files);
    if (tasks.empty() || (!group && tasks.size() != 4004u) ||
        (group && files == FileSet::Legacy && tasks.size() != 15311u)) {
        std::cerr << "unexpected inventory size: " << tasks.size() << '\n';
        return 2;
    }
    std::map<string, Total> totals;
    size_t errors = 0, failed = 0;
    std::cout << "ordinal\tlang";
    columns(std::cout);
    std::cout << "\tstatus\treason\n";
    omp_set_num_threads(std::min(4, omp_get_max_threads()));
#pragma omp parallel for schedule(dynamic) ordered
    for (size_t i = 0; i < tasks.size(); ++i) {
        auto r = sample(argv[1], tasks[i]);
        string lang = tasks[i].id.substr(tasks[i].id.rfind('/') + 1);
#pragma omp ordered
        {
            std::cout << i + 1 << '\t' << lang;
            if (!r.error.empty()) {
                ++errors;
                for (size_t j = 0; j < 5 + r.s.counts.size() + r.s.pred.size(); ++j)
                    std::cout << "\tNA";
                std::cout << "\tERROR\t" << r.error << '\n';
            } else {
                values(std::cout, r.s);
                auto status = !r.failures.empty() ? "FAIL" : r.s.active_files ? "PASS" : "ZERO";
                std::cout << '\t' << status << '\t' << r.failures << '\n';
                failed += !r.failures.empty();
                for (auto key : {string("all"), lang}) {
                    totals[key].record(r);
                    if (r.s.bytes <= 2048)
                        totals[key + "_le2048"].record(r);
                }
            }
            if (!r.error.empty() || !r.failures.empty())
                std::cerr << i + 1 << '\t' << lang << '\t' << r.error << r.failures << '\n';
        }
    }
    std::cerr << "group\tmeasured\tzero\tfailed";
    columns(std::cerr);
    std::cerr << '\n';
    for (auto &[key, t] : totals) {
        std::cerr << key << '\t' << t.measured << '\t' << t.zero << '\t' << t.failed;
        values(std::cerr, t.sum);
        std::cerr << '\n';
    }
    std::cerr << tasks.size() << " samples; " << errors << " errors; " << failed << " failed\n";
    return !std::cout.flush() || errors ? 2 : failed ? 1 : 0;
} catch (const std::exception &e) {
    std::cerr << "audit aborted: " << reason(e.what()) << '\n';
    return 2;
}
