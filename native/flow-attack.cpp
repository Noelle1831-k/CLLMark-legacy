// Controlled canonicalization, not a simulation of external refactoring.
#include "mark.hpp"
#include <iostream>
#include <omp.h>
#include <random>
using namespace mark;
namespace {
struct Attack {
    View name;
    vector<Site::Kind> kinds;
    bool flip = false;
};
const vector<Attack> flow_attacks{Attack{"Rename", {Site::Rename}}, Attack{"Schedule", {Site::Schedule}},
                                  Attack{"Operators", {Site::Mirror, Site::Commute, Site::Update}},
                                  Attack{"Group+Quote", {Site::Group, Site::Quote}}};
const vector<Attack> semantic_attacks{{"StableZero", {}}, {"StableFlip", {}, true}};
void rescan(Cover &c, View style) {
    for (auto &f : c)
        f.sites = scan(f.text, fs::path(f.name).extension().string(), style);
}
struct Result {
    size_t attempted{}, changed{}, exact{}, changed_exact{}, wrong{}, errors{};
};
void test(Cover c, const Options &opt, const Attack &a, const string &payload, Result &r, View &phase) {
    const bool semantic = opt.style == "semantic";
    if (semantic) {
        phase = "stable scan";
        rescan(c, "stable");
    }
    phase = "target";
    auto bits = read_bits(c);
    bool changed = false;
    for (size_t i = 0; i < c.size(); ++i)
        for (size_t j = 0; j < bits[i].size(); ++j)
            if (a.flip || (bits[i][j] &&
                           (semantic || std::ranges::find(a.kinds, c[i].sites[j].kind) != a.kinds.end()))) {
                bits[i][j] ^= 1;
                changed = true;
            }
    r.changed += changed;
    phase = "rewrite";
    rewrite(c, bits, semantic ? "stable" : "flow");
    phase = "rescan";
    rescan(c, semantic ? "stable" : "flow");
    if (read_bits(c) != bits)
        throw std::runtime_error("target mismatch");
    if (semantic) {
        phase = "semantic scan";
        rescan(c, opt.style);
    }
    phase = "extract";
    auto got = extract(c, opt);
    r.exact += got == payload;
    r.changed_exact += changed && got == payload;
    r.wrong += got && *got != payload;
}
} // namespace
int main(int argc, char **argv) {
    const bool semantic = argc == 3 && View(argv[2]) == "semantic";
    if (argc != 2 && !semantic) {
        std::cerr << "flow-attack STAGED_PROJECTS [semantic] < audit.tsv\n";
        return 2;
    }
    const Options opt{"CLLMark/public-audit-key/v1", semantic ? "semantic" : "flow", "auto", "audit"};
    const auto &attacks = semantic ? semantic_attacks : flow_attacks;
    string row;
    vector<string> ids;
    std::getline(std::cin, row);
    while (std::getline(std::cin, row))
        if (!row.ends_with("\tinsufficient"))
            ids.push_back(row.substr(0, row.find('\t')));
    if (ids.empty() || !std::cin.eof())
        return 2;
    vector<Result> totals(attacks.size());
    omp_set_num_threads(std::min(3, omp_get_max_threads()));
#pragma omp parallel for schedule(dynamic) ordered
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto &id = ids[i];
        std::seed_seq seq(id.begin(), id.end());
        std::mt19937 random(seq);
        string payload(4, 0);
        for (auto &ch : payload)
            ch = char(random() & 255);
        Cover original;
        View issue = "load";
        try {
            original = load(fs::path(argv[1]) / id / "src", opt.style);
            issue = "baseline";
            if (extract(original, opt) == payload)
                issue = {};
        } catch (const std::exception &) { /* Keep only the non-sensitive phase. */
        }
        vector<Result> local(attacks.size());
        vector<View> failures(attacks.size());
        for (size_t k = 0; k < attacks.size(); ++k) {
            View phase = issue;
            if (issue.empty()) {
                ++local[k].attempted;
                try {
                    test(original, opt, attacks[k], payload, local[k], phase);
                    continue;
                } catch (const std::exception &) {
                }
            }
            failures[k] = phase;
            ++local[k].errors;
        }
#pragma omp ordered
        for (size_t k = 0; k < attacks.size(); ++k) {
            auto &t = totals[k];
            auto &r = local[k];
            t.attempted += r.attempted;
            t.changed += r.changed;
            t.exact += r.exact;
            t.changed_exact += r.changed_exact;
            t.wrong += r.wrong;
            t.errors += r.errors;
            if (r.errors || r.wrong)
                std::cerr << i + 1 << '\t' << attacks[k].name << '\t' << (r.wrong ? "wrong" : failures[k])
                          << '\n';
        }
    }
    std::cout << "attack\tattempted\tchanged\texact\tchanged_exact\twrong\terrors\n";
    bool failed = false;
    for (size_t k = 0; k < attacks.size(); ++k) {
        auto &t = totals[k];
        std::cout << attacks[k].name << '\t' << t.attempted << '\t' << t.changed << '\t' << t.exact << '\t'
                  << t.changed_exact << '\t' << t.wrong << '\t' << t.errors << '\n';
        failed |= t.errors || t.wrong;
    }
    return failed;
}
