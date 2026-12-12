#pragma once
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
// Do not glob gen*: gen/ contains input generators, not submitted solutions.
constexpr std::array generated_files{"generated", "gen_flash", "gen_v3", "gen_v4"};
constexpr std::array legacy_files{"solutions", "gen_v3", "generated", "gen_flash"};
constexpr std::array project_groups{"projects", "projects_model_b"};
enum class FileSet { Generated, Legacy };
[[maybe_unused]] FileSet file_set(int &argc, char **argv) {
    if (argc > 1 && View(argv[argc - 1]) == "--legacy-files") {
        --argc;
        return FileSet::Legacy;
    }
    return FileSet::Generated;
}
vector<Task> inventory(const fs::path &root, int group, FileSet files = FileSet::Generated) {
    vector<Task> tasks;
    if (!group) {
        for (auto cohort : project_groups)
            for (auto &task : fs::directory_iterator(root / cohort))
                if (task.is_directory())
                    for (auto lang : {"py", "js", "c", "cpp"})
                        tasks.push_back(
                            {string(cohort) + "/" + task.path().filename().string() + "/" + lang, {}});
    } else {
        if (group < 1 || (files == FileSet::Generated && group != 1))
            throw std::invalid_argument("the generated benchmark requires one file per frame");
        for (auto cohort : files == FileSet::Generated ? generated_files : legacy_files) {
            std::map<string, vector<fs::path>> bylang;
            for (auto &e : fs::recursive_directory_iterator(root / cohort))
                if (e.is_regular_file() && supported(e.path()) &&
                    e.path().stem() == (View(cohort) == "solutions" ? "ref" : "sol"))
                    bylang[e.path().extension().string().substr(1)].push_back(
                        e.path().lexically_relative(root));
            if (bylang.empty())
                throw std::runtime_error(string("no solutions in required cohort: ") + cohort);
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
[[maybe_unused]] size_t size_of(const Cover &c) {
    size_t n = 0;
    for (auto &f : c)
        n += f.sites.size();
    return n;
}
} // namespace
