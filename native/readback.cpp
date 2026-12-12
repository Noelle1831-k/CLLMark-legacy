#include "mark.hpp"
#include <iostream>
#include <random>
using namespace mark;
int main(int argc, char **argv) try {
    if (argc < 2 || argc > 4 || (argc == 4 && View(argv[3]) != "--repair-sync"))
        throw std::invalid_argument("readback STAGED_PROJECTS [STYLE [--repair-sync]] < audit.tsv");
    Options opt{"CLLMark/public-audit-key/v1", argc >= 3 ? argv[2] : "syntax", "auto", "audit"};
    opt.repair_sync = argc == 4;
    string row;
    std::getline(std::cin, row);
    size_t tested = 0, success = 0;
    while (std::getline(std::cin, row)) {
        if (row.ends_with("\tinsufficient"))
            continue;
        auto id = row.substr(0, row.find('\t'));
        std::seed_seq seq(id.begin(), id.end());
        std::mt19937 random(seq);
        string payload(4, 0);
        for (auto &ch : payload)
            ch = char(random() & 255);
        auto c = load(fs::path(argv[1]) / id / "src", opt.style);
        auto decoded = extract(c, opt);
        bool hit = decoded == payload;
        std::cout << id << '\t' << hit << '\n';
        tested++;
        success += hit;
    }
    std::cerr << success << '/' << tested << " exact\n";
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
