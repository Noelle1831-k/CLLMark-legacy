// Reproducible, non-executing benchmark. The test runner is deliberately separate.
#include "inventory.hpp"
namespace {
string measure(fs::path root, const Task &task, Options opt, int bytes, fs::path stage) {
    Cover c;
    if (task.paths.empty())
        c = load(root / task.id / "src", opt.style);
    else
        for (auto &path : task.paths) {
            auto &f = c.emplace_back(File{path.generic_string(), read_file(root / path), {}});
            f.sites = scan(f.text, path.extension().string(), opt.style);
            if (task.paths.size() == 1 && opt.style == "orbit")
                f.name = "unit" + path.extension().string();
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
        if (opt.style == "orbit") {
            fs::create_directories((stage / rel).parent_path());
            write_file(stage / rel, c.front().text);
        } else {
            auto path = rel.parent_path().filename() / rel.begin()->string();
            path += rel.extension();
            for (auto variant : {"before", "after"})
                fs::create_directories((stage / variant / path).parent_path());
            fs::copy_file(root / rel, stage / "before" / path);
            write_file(stage / "after" / path, c.front().text);
        }
    }
    if (opt.style == "orbit") {
        if (!stage.empty())
            c = load(task.paths.empty() ? stage / task.id / "src" : stage / task.paths[0], opt.style);
        else
            for (auto &f : c)
                f.sites = scan(f.text, fs::path(f.name).extension().string(), opt.style);
        if (extract(c, opt) != payload)
            throw std::runtime_error("fresh unit readback failed");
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
    const auto files = file_set(argc, argv);
    if (argc < 6 || argc > 7)
        throw std::invalid_argument(
            "audit ROOT GROUP MODE STYLE BYTES [NEW_STAGE] [--legacy-files] (0=projects; 1=files)");
    fs::path root = argv[1];
    int group = std::stoi(argv[2]), bytes = std::stoi(argv[5]);
    Options opt{"CLLMark/public-audit-key/v1", argv[4], argv[3], "audit"};
    if (group < 0 || bytes < 1 || bytes > 243 || (argc == 7 && group > 1))
        throw std::invalid_argument("invalid size/stage");
    if (opt.style == "orbit" && group > 1)
        throw std::invalid_argument("one file or one project per frame");
    auto tasks = inventory(root, group, files);
    fs::path stage;
    if (argc == 7) {
        stage = argv[6];
        if (!fs::create_directory(stage))
            throw std::runtime_error("stage exists");
        if (!group)
            for (auto cohort : project_groups)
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
