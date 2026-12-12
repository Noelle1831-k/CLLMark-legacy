// Reproducible, non-executing benchmark. The test runner is deliberately separate.
#include "mark.hpp"
#include <atomic>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <sstream>
using namespace mark;
namespace {
struct Task {
    string id;
    vector<fs::path> paths;
};
vector<Task> inventory(fs::path root, int group) {
    vector<Task> tasks;
    if (!group) {
        for (auto cohort : {"projects", "projects_model_b"})
            for (auto &task : fs::directory_iterator(root / cohort))
                if (task.is_directory())
                    for (auto lang : {"py", "js", "c", "cpp"})
                        tasks.push_back(
                            {string(cohort) + "/" + task.path().filename().string() + "/" + lang, {}});
    } else {
        for (auto cohort : {"solutions", "gen_v3", "generated", "gen_flash"}) {
            std::map<string, vector<fs::path>> bylang;
            for (auto &e : fs::recursive_directory_iterator(root / cohort))
                if (e.is_regular_file() && supported(e.path()) &&
                    e.path().stem() == (View(cohort) == "solutions" ? "ref" : "sol"))
                    bylang[e.path().extension().string().substr(1)].push_back(
                        e.path().lexically_relative(root));
            for (auto &[lang, v] : bylang) {
                std::sort(v.begin(), v.end());
                for (size_t i = 0; i < v.size(); i += group)
                    tasks.push_back({string(cohort) + "/" + std::to_string(i / group) + "/" + lang,
                                     {v.begin() + i, v.begin() + std::min(v.size(), i + group)}});
            }
        }
    }
    std::sort(tasks.begin(), tasks.end(), [](auto &a, auto &b) { return a.id < b.id; });
    return tasks;
}
size_t size_of(const Cover &c) {
    size_t n = 0;
    for (auto &f : c)
        n += f.sites.size();
    return n;
}
string measure(fs::path root, const Task &task, Options opt, int bytes, fs::path stage) {
    Cover c;
    if (task.paths.empty())
        c = load(root / task.id / "src", opt.style);
    else
        for (auto &path : task.paths) {
            auto &f = c.emplace_back(File{path.generic_string(), read_file(root / path), {}});
            f.sites = scan(f.text, path.extension().string(), opt.style);
        }
    std::seed_seq seq(task.id.begin(), task.id.end());
    std::mt19937 random(seq);
    string payload(bytes, 0);
    for (auto &ch : payload)
        ch = char(random() & 255);
    auto cap = capacity(c, opt);
    size_t n = size_of(c);
    std::ostringstream line;
    line << task.id << '\t' << c.size() << '\t' << n << '\t' << cap.voyager << '\t' << cap.rs << '\t'
         << cap.bch << '\t' << bool(extract(c, opt)) << '\t';
    Report plan;
    try {
        plan = embed(c, opt, payload);
    } catch (const NoSpace &) {
        return line.str() + "insufficient";
    }
    if (!stage.empty() && task.paths.empty())
        for (auto &f : c)
            write_file(stage / task.id / "src" / f.name, f.text);
    if (!stage.empty() && task.paths.size() == 1) {
        auto rel = task.paths[0];
        auto path = rel.parent_path().filename() / rel.begin()->string();
        path += rel.extension();
        for (auto variant : {"before", "after"})
            fs::create_directories((stage / variant / path).parent_path());
        fs::copy_file(root / rel, stage / "before" / path);
        write_file(stage / "after" / path, c.front().text);
    }
    Options wrong = opt;
    wrong.key[0] ^= 1;
    line << plan.mode << '\t' << plan.edits << '\t' << plan.width << '\t' << plan.symbols << '\t'
         << plan.parity << '\t' << bool(extract(c, wrong));
    auto dropped = c;
    auto it = std::max_element(dropped.begin(), dropped.end(),
                               [](auto &a, auto &b) { return a.sites.size() < b.sites.size(); });
    dropped.erase(it);
    Options repair = opt;
    repair.repair = true;
    line << '\t' << (extract(dropped, repair) == payload);
    // Random substitutions without replacement, one contiguous burst and a
    // canonicalizing formatter. Operate in the observed carrier channel.
    vector<Site *> sites;
    for (auto &f : c)
        for (auto &s : f.sites)
            sites.push_back(&s);
    auto flip = [&](size_t i, size_t k) {
        for (size_t j = i; j < i + k; j++)
            sites[j]->bit ^= 1;
    };
    size_t len = n / 10, at = random() % (n - len + 1);
    flip(at, len);
    line << '\t' << (extract(c, opt) == payload);
    flip(at, len);
    for (size_t i = 0; i < n / 10; i++)
        std::swap(sites[i], sites[i + random() % (n - i)]);
    for (size_t k : {n / 20, n / 10}) {
        flip(0, k);
        line << '\t' << (extract(c, opt) == payload);
        flip(0, k);
    }
    for (auto s : sites)
        s->bit = 0;
    line << '\t' << (extract(c, opt) == payload);
    return line.str();
}
} // namespace
int main(int argc, char **argv) try {
    if (argc < 6 || argc > 7)
        throw std::invalid_argument(
            "audit ROOT GROUP MODE STYLE BYTES [NEW_STAGE] (0=projects; >0=solution group size)");
    fs::path root = argv[1];
    int group = std::stoi(argv[2]), bytes = std::stoi(argv[5]);
    Options opt{"CLLMark/public-audit-key/v1", argv[4], argv[3], "audit"};
    if (group < 0 || bytes < 1 || bytes > 243 || (argc == 7 && group > 1))
        throw std::invalid_argument("invalid size/stage");
    auto tasks = inventory(root, group);
    fs::path stage;
    if (argc == 7) {
        stage = argv[6];
        if (!fs::create_directory(stage))
            throw std::runtime_error("stage exists");
        if (!group)
            for (auto cohort : {"projects", "projects_model_b"})
                fs::copy(root / cohort, stage / cohort, fs::copy_options::recursive);
    }
    std::cout << "id\tfiles\tsites\tvoyager_bytes\trs_bytes\tbch_bytes\tclean_"
                 "hit\tstatus\tedits\twidth\tsymbols\tparity\twrong_hit\tdrop_"
                 "largest\tburst10\tflip5\tflip10\tnormalized\n";
    std::atomic<int> errors = 0;
#pragma omp parallel for schedule(dynamic) ordered
    for (size_t i = 0; i < tasks.size(); i++) {
        string row;
        try {
            row = measure(root, tasks[i], opt, bytes, stage);
        } catch (const std::exception &e) {
            row = tasks[i].id + "\tERROR\t" + e.what();
            errors++;
        }
#pragma omp ordered
        std::cout << row << '\n';
    }
    std::cerr << tasks.size() << " units; " << errors << " errors\n";
    return errors ? 1 : 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
