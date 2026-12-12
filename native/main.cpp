#include "mark.hpp"
#include <charconv>
#include <cstdio>
#include <fcntl.h>
#include <iostream>
#include <sys/wait.h>
#include <unistd.h>
using namespace mark;
namespace {
struct Stage {
    fs::path path;
    explicit Stage(const fs::path &parent) {
        auto name = (parent / ".cllmark-XXXXXX").string();
        if (!mkdtemp(name.data()))
            throw std::system_error(errno, std::generic_category(), "create staging directory");
        path = name;
    }
    ~Stage() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};
// No shell expansion. The caller must trust the explicit test executable and
// project, or provide their own sandbox. Build artifacts stay in the trial copy.
void check_project(const fs::path &test, const fs::path &work) {
    auto command = fs::canonical(test);
    pid_t pid = fork();
    if (pid < 0)
        throw std::system_error(errno, std::generic_category(), "fork");
    if (!pid) {
        if (chdir(work.c_str()) < 0)
            _exit(126);
        execl(command.c_str(), command.c_str(), static_cast<char *>(nullptr));
        _exit(127);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR)
            throw std::system_error(errno, std::generic_category(), "waitpid");
    if (!WIFEXITED(status) || WEXITSTATUS(status))
        throw std::runtime_error("project tests failed; nothing published");
}
void publish(const fs::path &root, const fs::path &out, const Cover &files, const fs::path &test) {
    auto dest = fs::absolute(out);
    auto rel = fs::weakly_canonical(dest).lexically_relative(fs::canonical(root));
    if (rel.empty() || *rel.begin() != ".." || fs::is_symlink(dest) || fs::exists(dest) ||
        dest.filename().empty())
        throw std::invalid_argument("output must be new and outside the input tree");
    Stage stage(dest.parent_path());
    auto ready = stage.path / "source";
    if (fs::is_regular_file(root)) {
        if (dest.extension() != root.extension())
            throw std::invalid_argument("preserve file extension");
        write_file(ready, files.at(0).text);
        if (!test.empty()) {
            auto work = stage.path / "trial";
            fs::create_directory(work);
            write_file(work / root.filename(), files.at(0).text);
            check_project(test, work);
        }
    } else {
        fs::copy(root, ready, fs::copy_options::recursive);
        for (auto &f : files)
            write_file(ready / f.name, f.text);
        if (!test.empty()) {
            auto work = stage.path / "trial";
            fs::copy(ready, work, fs::copy_options::recursive);
            check_project(test, work);
        }
    }
    if (renameat2(AT_FDCWD, ready.c_str(), AT_FDCWD, dest.c_str(), RENAME_NOREPLACE))
        throw std::system_error(errno, std::generic_category(), "publish output");
}
constexpr View help = R"(CLLMark Native 3.0 - blind authenticated source watermarks
  cllmark capacity SRC --key FILE [options]
  cllmark embed SRC --key FILE --payload FILE --out NEW_PATH [options]
  cllmark extract SRC --key FILE [options] > recovered.bin
  --mode auto|voyager|bch|rs   --style syntax|stable|flow|orbit|semantic|subtle|dense   --context ID
  --stripes 1..64    --parity-stripes P (default: 1 for N>1)
  --max-edits N --max-lines N (embed only)   --repair-file (extract only)
  --repair-sync (extract only: BCH slips, Voyager alignment, Flow and Orbit reflow)
  --recover-compact (extract only: orbit/auto; weaker list evidence if strict read fails)
  --packets N (per stripe, requires --mode rs; use the same value during extraction)
  --check EXECUTABLE (embed only, run trusted tests before publication)
SRC is one source file or one project directory. Each carries one complete payload.
Use a separate binary watermark key; keep key and payload outside SRC.
Exit: 0 success, 1 no authenticated frame, 2 invalid input, 3 insufficient capacity.
)";
void outside(fs::path root, fs::path path) {
    auto rel = fs::canonical(path).lexically_relative(fs::canonical(root));
    if (rel.empty() || *rel.begin() != ".." || !fs::is_regular_file(path))
        throw std::invalid_argument("key and payload must be regular files outside the source directory");
}
} // namespace
int main(int argc, char **argv) try {
    if (argc == 2 && View(argv[1]) == "--help") {
        std::cout << help;
        return 0;
    }
    if (argc < 5)
        throw std::invalid_argument(string(help));
    View action = argv[1];
    fs::path root = argv[2], out, payload, key, test;
    Options opt;
    bool soft = false;
    for (int i = 3; i < argc; i++) {
        View flag = argv[i];
        if (flag == "--recover-compact" && action == "extract") {
            soft = true;
            continue;
        }
        if (flag == "--repair-sync" && action == "extract") {
            opt.repair_sync = true;
            continue;
        }
        if (flag == "--repair-file" && action == "extract") {
            opt.repair = true;
            continue;
        }
        if (++i >= argc)
            throw std::invalid_argument("missing option value");
        View arg = argv[i];
        if (flag == "--key")
            key = arg;
        else if (flag == "--style")
            opt.style = arg;
        else if (flag == "--packets") {
            auto end = arg.data() + arg.size();
            auto [p, ec] = std::from_chars(arg.data(), end, opt.packets);
            if (ec != std::errc{} || p != end || !opt.packets || opt.packets == SIZE_MAX)
                throw std::invalid_argument("invalid packet budget");
        } else if (flag == "--mode")
            opt.mode = arg;
        else if (flag == "--check" && action == "embed") {
            if (arg.empty())
                throw std::invalid_argument("empty test path");
            test = arg;
        } else if (flag == "--context")
            opt.context = arg;
        else if (flag == "--stripes" || flag == "--parity-stripes") {
            int &count = flag == "--stripes" ? opt.stripes : opt.parity_stripes;
            auto end = arg.data() + arg.size();
            auto [p, ec] = std::from_chars(arg.data(), end, count);
            if (ec != std::errc{} || p != end)
                throw std::invalid_argument("invalid stripe count");
        } else if (flag == "--payload" && action == "embed")
            payload = arg;
        else if (flag == "--out" && action == "embed")
            out = arg;
        else if ((flag == "--max-edits" || flag == "--max-lines") && action == "embed") {
            auto &budget = flag == "--max-edits" ? opt.max_edits : opt.max_lines;
            auto end = arg.data() + arg.size();
            auto [p, ec] = std::from_chars(arg.data(), end, budget);
            if (ec != std::errc{} || p != end)
                throw std::invalid_argument("invalid edit budget");
        } else
            throw std::invalid_argument("invalid option: " + string(flag));
    }
    if (soft && (opt.style != "orbit" || opt.mode != "auto" || opt.stripes != 1))
        throw std::invalid_argument("--recover-compact requires orbit, auto and one stripe");
    if (key.empty())
        throw std::invalid_argument("--key required");
    outside(root, key);
    opt.key = read_file(key);
    auto c = load(root, opt.style);
    if (action == "capacity") {
        auto cap = capacity(c, opt);
        size_t sites = 0;
        for (auto &f : c)
            sites += f.sites.size();
        std::cout << "files=" << c.size() << " sites=" << sites << " voyager_bytes=" << cap.voyager
                  << " rs_bytes=" << cap.rs << " bch_bytes=" << cap.bch;
        if (opt.style == "flow" || opt.style == "orbit" || opt.style == "semantic") {
            std::array<size_t, Site::TreeSwap + 1> n{};
            for (auto &f : c)
                for (auto &s : f.sites)
                    ++n[s.kind];
            std::cout << " rename=" << n[Site::Rename] << " mirror=" << n[Site::Mirror]
                      << " update=" << n[Site::Update] << " schedule=" << n[Site::Schedule]
                      << " commute=" << n[Site::Commute];
            if (opt.style == "orbit")
                std::cout << " tree=" << n[Site::TreeSwap]
                          << " compact4=" << (opt.mode == "auto" && opt.stripes == 1 && sites >= 103);
        }
        std::cout << '\n';
    } else if (action == "embed") {
        if (payload.empty() || out.empty())
            throw std::invalid_argument("--payload and --out required");
        outside(root, payload);
        auto msg = read_file(payload);
        auto plan = embed(c, opt, msg);
        publish(root, out, c, test);
        std::cout << "mode=" << plan.mode << " payload_bytes=" << msg.size() << " edits=" << plan.edits
                  << " stripes=" << opt.stripes;
        if (opt.style == "flow" || opt.style == "orbit" || opt.style == "semantic" ||
            opt.max_lines != SIZE_MAX)
            std::cout << " changed_lines=" << plan.changed_lines;
        if (opt.stripes == 1)
            std::cout << " width=" << plan.width << " symbols=" << plan.symbols
                      << " parity=" << plan.parity;
        else
            std::cout << " parity_stripes=" << opt.parity_stripes;
        std::cout << "\n";
    } else if (action == "extract") {
        auto result = extract(c, opt);
        if (!result && soft) {
            result = recover_compact(c, opt);
            if (result)
                std::cerr << "warning: soft compact recovery, not strict authentication\n";
        }
        if (!result)
            return 1;
        std::cout.write(result->data(), result->size());
        if (!std::cout)
            return 2;
    } else
        throw std::invalid_argument(string(help));
    return 0;
} catch (const NoSpace &e) {
    std::cerr << e.what() << '\n';
    return 3;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
