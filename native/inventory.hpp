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
[[maybe_unused]] size_t size_of(const Cover &c) {
    size_t n = 0;
    for (auto &f : c)
        n += f.sites.size();
    return n;
}
} // namespace
