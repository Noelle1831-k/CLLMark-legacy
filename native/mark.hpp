#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mark {
namespace fs = std::filesystem;
using std::string;
using View = std::string_view;
using Byte = unsigned char;
using Bytes = std::vector<Byte>;
using Words = std::vector<Bytes>;
using std::vector;

extern "C" {
void cll_eval(const Byte *, int, Byte *);
int cll_candidates(const Byte *, const Byte *, int, int, Byte *);
void cll_table(const Byte *, const Byte *, int, Byte, uint64_t *, uint64_t *);
int cll_binary(Byte *, int, int);
int cll_radius(int);
const Byte *cll_generator(int);
}
// Tail-biting rate-1/2 encoder and maximum likelihood hard-decision decoder.
Bytes convolution(const Bytes &data);
Bytes viterbi(const Bytes &observations);
// Systematic outer code. For recovery, an empty row denotes a known erasure.
void protect_stripes(vector<string> &rows, int k);
bool recover_stripes(vector<string> &rows, int k);

struct Site {
    enum Kind { Group, Quote, Gap, Rename, Mirror, Update, Schedule, Commute, TreeSwap } kind;
    uint32_t begin, end;
    Byte bit, cost;
};
struct File {
    string name, text;
    vector<Site> sites;
};
using Cover = vector<File>;
vector<Site> scan(View text, View extension, View style);
Words read_bits(const Cover &files);
void rewrite(Cover &files, const Words &target, View style);
string read_file(const fs::path &path);
void write_file(const fs::path &path, View text);
bool supported(const fs::path &path);
Cover load(const fs::path &root, View style);

struct Options {
    string key, style = "syntax", mode = "auto", context;
    size_t max_edits = SIZE_MAX;
    bool repair = false;
    int stripes = 1;
    size_t packets = SIZE_MAX;
    bool repair_sync = false;
    int parity_stripes = 1;
    size_t max_lines = SIZE_MAX;
};
struct Report {
    string mode;
    int width = 0, symbols = 0, parity = 0;
    size_t edits = 0;
    Words target;
    size_t changed_lines = 0;
};
struct Capacity {
    int voyager, rs, bch;
};
struct NoSpace : std::runtime_error {
    using runtime_error::runtime_error;
};
Capacity capacity(const Cover &cover, const Options &opt);
std::optional<string> extract(const Cover &cover, const Options &opt);
std::optional<string> recover_compact(const Cover &cover, const Options &opt);
Report embed(Cover &cover, const Options &opt, View payload);
} // namespace mark
