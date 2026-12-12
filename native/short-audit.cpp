// short-audit DATASET NEW_STAGE --legacy-files : aggregate only, no solution execution.
#include "inventory.hpp"
namespace {
struct Counts {
    size_t groups{}, files{}, tails{}, sites{}, written{}, blind{}, repaired{}, insufficient{}, errors{};
};
void measure(const fs::path &root, const Task &task, const fs::path &dir,
             Options opt, const string &payload, Counts &n) {
    ++n.groups;
    n.files += task.paths.size();
    n.tails += task.paths.size() < 16;
    Cover c;
    for (const auto &p : task.paths) {
        auto &f = c.emplace_back(File{p.generic_string(), read_file(root / p), {}});
        f.sites = scan(f.text, p.extension().string(), opt.style);
    }
    n.sites += size_of(c);
    try {
        embed(c, opt, payload);
    } catch (const NoSpace &) {
        ++n.insufficient;
        return;
    }
    for (const auto &f : c) {
        fs::create_directories((dir / f.name).parent_path());
        write_file(dir / f.name, f.text);
    }
    ++n.written;
    auto observed = load(dir, opt.style);
    if (observed.size() != task.paths.size())
        throw std::runtime_error("reload count mismatch");
    n.blind += extract(observed, opt) == payload;
    // load sorts relative names; first wins ties. Drop even if clean read failed.
    auto largest = std::max_element(observed.begin(), observed.end(),
        [](const File &a, const File &b) { return a.sites.size() < b.sites.size(); });
    observed.erase(largest);
    opt.repair = true;
    n.repaired += extract(observed, opt) == payload;
}
void print(const string &bucket, const string &style, const Counts &n) {
    std::cout << bucket << '\t' << style << '\t' << n.groups << '\t' << n.files << '\t'
              << n.tails << '\t' << n.sites << '\t' << n.written << '\t' << n.blind << '\t'
              << n.repaired << '\t' << n.insufficient << '\t' << n.errors << '\n';
}
} // namespace
int main(int argc, char **argv) try {
    if (file_set(argc, argv) != FileSet::Legacy || argc != 3) {
        std::cerr << "historical diagnostic: short-audit DATASET NEW_STAGE --legacy-files\n";
        return 2;
    }
    fs::path root = argv[1], stage = argv[2];
    std::map<std::pair<string, string>, vector<fs::path>> buckets;
    size_t count = 0;
    // Historical 2.0 grouped diagnostic only; not the single-file benchmark.
    for (const auto &t : inventory(root, 1, FileSet::Legacy)) {
        const auto &p = t.paths.at(0);
        if (fs::file_size(root / p) <= 2048) {
            buckets[{p.begin()->string(), p.extension().string().substr(1)}].push_back(p);
            ++count;
        }
    }
    if (count != 2910 || !fs::create_directory(stage)) {
        std::cerr << "selected=" << count << "; require 2910 and a fresh stage\n";
        return 2;
    }
    std::map<string, Counts> totals;
    std::cout << "bucket\tstyle\tgroups\tfiles\ttails\tsites\twritten\tblind\trepaired\tinsufficient\terrors\n";
    for (auto &[key, paths] : buckets) {
        const auto &[cohort, lang] = key;
        std::sort(paths.begin(), paths.end(), [](const auto &a, const auto &b) {
            return a.generic_string() < b.generic_string();
        });
        for (string style : {"stable", "flow"}) {
            Counts n;
            for (size_t i = 0; i < paths.size(); i += 16) {
                Task t{cohort + "/" + std::to_string(i / 16) + "/" + lang,
                       {paths.begin() + i, paths.begin() + std::min(i + 16, paths.size())}};
                std::seed_seq seq(t.id.begin(), t.id.end());
                std::mt19937 rng(seq);
                string payload(4, 0);
                for (auto &ch : payload) ch = char(rng() & 255);
                try {
                    measure(root, t, stage / style / t.id,
                            Options{"CLLMark/public-audit-key/v1", style, "auto", "audit"}, payload, n);
                } catch (const std::exception &) {
                    ++n.errors;
                }
            }
            print(cohort + "/" + lang, style, n);
            auto &s = totals[style];
            for (auto field : {&Counts::groups, &Counts::files, &Counts::tails, &Counts::sites,
                               &Counts::written, &Counts::blind, &Counts::repaired,
                               &Counts::insufficient, &Counts::errors})
                s.*field += n.*field;
        }
    }
    for (auto &[style, n] : totals) print("all", style, n);
    return totals["stable"].errors || totals["flow"].errors;
} catch (const std::exception &) {
    std::cerr << "audit setup failed\n";
    return 2;
}
