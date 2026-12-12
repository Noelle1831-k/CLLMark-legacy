#include "function.hpp"
#include <charconv>
#include <iomanip>
#include <iostream>
using namespace mark;
namespace {
constexpr View usage = R"(fnmark - independent function IDs (C, C++, JS, Python)
  fnmark list FILE
  fnmark capacity FILE [options]
  fnmark embed FILE --key FILE --id HEX [options] > new-source
  fnmark extract FILE --key FILE [--repair] [options]
  --index N       zero-based leaf in a full file; omit for an isolated function
  --bits 32|16|8|4|auto   default 32; auto explicitly writes the longest fitting
                          most-significant prefix of an eight-digit hex ID
  --tag 64|32|16  default 64, shorter tags for experiments only
  --context TEXT  application-specific namespace, same on both ends
  --repair        allow weaker list recovery, only for 64-bit tags
Do not redirect stdout to the input file. Exit 1 no match, 2 invalid, 3 no space.
)";
uint32_t number(View s, int base) {
    uint32_t v;
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v, base);
    if (ec != std::errc{} || end != s.data() + s.size())
        throw std::invalid_argument("invalid number");
    return v;
}
void report(std::ostream &out, fn::Frame result) {
    out << "bits=" << result.layout.bits << " id=" << std::hex << std::setfill('0')
        << std::setw(result.layout.bits / 4) << result.message << std::dec;
}
} // namespace
int main(int argc, char **argv) try {
    if (argc == 2 && View(argv[1]) == "--help") {
        std::cout << usage;
        return 0;
    }
    if (argc < 3)
        throw std::invalid_argument(string(usage));
    View action = argv[1];
    fs::path path = argv[2], key;
    if (!supported(path) || !fs::is_regular_file(path))
        throw std::invalid_argument("expected a source file");
    string ext = path.extension().string(), source = read_file(path);
    if (action == "list" && argc == 3) {
        auto all = fn::inventory(source, ext);
        if (!all.parsed)
            throw std::invalid_argument("source could not be parsed");
        std::cout << "index\tstart\tend\tsites\n";
        size_t idx = 0;
        for (auto [a, b] : all.leaves) {
            auto text = View(source).substr(a, b - a);
            std::cout << idx++ << '\t' << a << '\t' << b << '\t';
            if (fn::isolated(text, ext))
                std::cout << scan(text, ext, "orbit").size();
            else
                std::cout << "unsupported";
            std::cout << '\n';
        }
        return 0;
    }
    fn::Protocol p;
    std::optional<uint32_t> index;
    View id;
    bool repair = false;
    for (int i = 3; i < argc; ++i) {
        View option = argv[i];
        if (option == "--repair" && action == "extract") {
            repair = true;
            continue;
        }
        if (++i == argc)
            throw std::invalid_argument("missing option value");
        View value = argv[i];
        if (option == "--context")
            p.context = value;
        else if (option == "--key")
            key = value;
        else if (option == "--tag")
            p.tag = number(value, 10);
        else if (option == "--index")
            index = number(value, 10);
        else if (option == "--bits") {
            if (value == "auto")
                p.bits = 0;
            else if (value == "32" || value == "16" || value == "8" || value == "4")
                p.bits = number(value, 10);
            else
                throw std::invalid_argument("invalid --bits");
        } else if (option == "--id" && action == "embed")
            id = value;
        else
            throw std::invalid_argument("invalid option");
    }
    if (p.tag != 64)
        std::cerr << "warning: experimental short tag, not ownership evidence\n";
    if (repair && p.tag != 64)
        throw std::invalid_argument("--repair requires --tag 64");
    fn::Range range{0, unsigned(source.size())};
    if (index)
        range = fn::inventory(source, ext).leaves.at(*index);
    auto file = fn::observe(View(source).substr(range.begin, range.end - range.begin), ext);
    auto q = fn::plan(file.sites.size(), p.bits, p.tag);
    if (action == "capacity") {
        std::cout << "sites=" << file.sites.size() << " bits=" << q.bits << " tag=" << p.tag
                  << " transmitted=" << q.n << " parity=" << q.parity << " t=" << q.t
                  << " shaping=" << q.selector << '\n';
        return 0;
    }
    if (key.empty() || !fs::is_regular_file(key) || fs::equivalent(key, path))
        throw std::invalid_argument("provide a separate watermark key file");
    p.key = read_file(key);
    if (p.key.size() < 16 || p.key.size() > 4096)
        throw std::invalid_argument("key must be 16..4096 bytes");
    if (action == "embed") {
        if (index && (ext == ".c" || ext == ".cpp") && source.find("#define") != string::npos)
            throw std::invalid_argument("file-level macro definitions require manual review");
        if (id.size() != size_t(p.bits ? p.bits / 4 : 8))
            throw std::invalid_argument("wrong hexadecimal ID width");
        auto result = fn::write(file, p, number(id, 16));
        source.replace(range.begin, range.end - range.begin, file.text);
        if (index) {
            auto again = fn::inventory(source, ext).leaves.at(*index);
            if (again.begin != range.begin ||
                View(source).substr(again.begin, again.end - again.begin) != file.text)
                throw std::runtime_error("function changed after reinsertion");
        }
        report(std::cerr, result);
        std::cerr << " edits=" << result.edits << '\n';
        std::cout << source;
        return std::cout.good() ? 0 : 2;
    }
    if (action != "extract")
        throw std::invalid_argument(string(usage));
    auto hit = fn::read(file, p);
    bool strict = hit.has_value();
    if (!hit && repair)
        hit = fn::repair(file, p);
    if (!hit)
        return 1;
    report(std::cout, *hit);
    std::cout << " evidence=" << (strict ? "strict" : "soft") << '\n';
    return 0;
} catch (const NoSpace &e) {
    std::cerr << e.what() << '\n';
    return 3;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
