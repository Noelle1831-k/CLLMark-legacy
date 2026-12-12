// Re-open each published unit in a fresh process. Audit metadata selects
// rows and scores the result; it is never passed into the blind detector.
#include "inventory.hpp"
#include <omp.h>
namespace {
struct Stats {
    size_t tested{}, recovered{}, files{}, changed_files{}, lines{}, changed_lines{};
    size_t compact{}, clean{}, wrong{}, soft5{}, soft10{}, burst{}, incorrect{};
};
void compare(Stats &s, View x, View y) {
    ++s.files;
    s.changed_files += x != y;
    auto take = [](View &text) {
        size_t pos = text.find('\n');
        auto line = text.substr(0, pos == View::npos ? pos : pos + 1);
        text.remove_prefix(line.size());
        return line;
    };
    while (!x.empty() || !y.empty()) {
        ++s.lines;
        s.changed_lines += take(x) != take(y);
    }
}
void measure(const Task &task, const fs::path &root, const fs::path &stage, bool compact, Stats &s) {
    const bool project = task.paths.empty();
    auto rel = project ? fs::path(task.id) / "src" : task.paths.at(0);
    Options opt{"CLLMark/public-audit-key/v1", "orbit", "auto", "audit"};
    auto unit = load(stage / rel, opt.style);
    const auto hit = extract(unit, opt);
    std::seed_seq seed(task.id.begin(), task.id.end());
    std::mt19937 rng(seed);
    string payload(4, 0);
    for (auto &ch : payload)
        ch = char(rng() & 255);
    ++s.tested;
    s.recovered += hit == payload;
    for (auto &f : unit)
        compare(s, read_file(project ? root / rel / f.name : root / rel), f.text);
    if (!compact)
        return;
    ++s.compact;
    auto wrong = opt;
    wrong.key[0] ^= 1;
    s.clean += bool(recover_compact(load(root / rel, opt.style), opt));
    s.wrong += bool(recover_compact(unit, wrong));
    vector<Site *> sites;
    for (auto &f : unit)
        for (auto &site : f.sites)
            sites.push_back(&site);
    const size_t n = sites.size();
    auto experiment = [&](size_t pos, size_t length) {
        for (size_t i = pos; i < pos + length; ++i)
            sites.at(i)->bit ^= 1;
        auto result = extract(unit, opt);
        if (!result)
            result = recover_compact(unit, opt);
        s.incorrect += result && result != payload;
        for (size_t i = pos; i < pos + length; ++i)
            sites.at(i)->bit ^= 1;
        return result == payload;
    };
    s.burst += experiment(rng() % (n - n / 10 + 1), n / 10);
    for (size_t i = 0; i < n / 10; ++i)
        std::swap(sites[i], sites[i + rng() % (n - i)]);
    s.soft5 += experiment(0, n / 20);
    s.soft10 += experiment(0, n / 10);
}
} // namespace
int main(int argc, char **argv) try {
    const auto files = file_set(argc, argv);
    if (argc != 4 || (View(argv[2]) != "0" && View(argv[2]) != "1"))
        throw std::invalid_argument("unit-replay ROOT 0|1 STAGED [--legacy-files] < orbit.tsv");
    const auto tasks = inventory(argv[1], std::stoi(argv[2]), files);
    vector<string> modes;
    string line;
    if (!std::getline(std::cin, line) || !line.starts_with("id\tfiles\t"))
        return 2;
    for (const auto &task : tasks) {
        if (!std::getline(std::cin, line))
            return 2;
        std::istringstream row(line);
        string value;
        for (int i = 0; i < 8; ++i)
            if (!std::getline(row, value, '\t') || (i == 0 && value != task.id))
                return 2;
        if (value != "insufficient" && value != "voyager" && value != "bch" && value != "rs" &&
            value != "compact")
            return 2;
        modes.push_back(value);
    }
    if (std::getline(std::cin, line))
        return 2;
    std::atomic<int> errors{};
    vector<Stats> rows(tasks.size());
#pragma omp parallel for schedule(dynamic, 1)
    for (size_t i = 0; i < tasks.size(); ++i)
        if (modes[i] != "insufficient") {
            try {
                measure(tasks[i], argv[1], argv[3], modes[i] == "compact", rows[i]);
            } catch (const std::exception &) {
                ++errors;
            }
        }
    Stats out;
    for (auto &s : rows)
        for (auto m : {&Stats::tested, &Stats::recovered, &Stats::files, &Stats::changed_files,
                       &Stats::lines, &Stats::changed_lines, &Stats::compact, &Stats::clean, &Stats::wrong,
                       &Stats::soft5, &Stats::soft10, &Stats::burst, &Stats::incorrect})
            out.*m += s.*m;
    std::cout << "tested=" << out.tested << " recovered=" << out.recovered << " errors=" << errors
              << " files=" << out.files << " changed_files=" << out.changed_files << " lines=" << out.lines
              << " changed_lines=" << out.changed_lines << "\ncompact=" << out.compact
              << " clean=" << out.clean << " wrong_key=" << out.wrong << " soft5=" << out.soft5
              << " soft10=" << out.soft10 << " burst=" << out.burst << " incorrect=" << out.incorrect
              << '\n';
    return errors || out.recovered != out.tested || out.incorrect || out.clean || out.wrong;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
