#pragma once
#include "mark.hpp"

namespace mark::fn {
struct Range {
    unsigned begin, end;
};
// Count named, block-bodied definitions. Nested functions can be written as
// independent leaves; a container never shares their carrier positions.
struct Inventory {
    bool parsed = false;
    size_t definitions = 0;
    vector<Range> leaves;
};
Inventory inventory(View source, View ext);
bool isolated(View source, View ext);
struct Protocol {
    string key, context;
    int bits = 32; // 0: explicit adaptive prefix
    int tag = 64;
    string style = "orbit";
};
struct Plan {
    int bits{}, field{}, t{}, parity{}, selector{}, n{};
};
int redundancy(int field, int t);
int bch(Bytes &bits, int field, int t, bool encode);
Plan plan(size_t sites, int bits, int tag);
struct Frame {
    Plan layout;
    uint32_t message;
    size_t edits{};
};
File observe(View source, View ext, View style = "orbit");
struct Encoding {
    Frame frame;
    Bytes bits;
};
Encoding encode(const File &file, const Protocol &proto, uint32_t message);
Frame write(File &file, const Protocol &proto, uint32_t message);
std::optional<Frame> read(const File &file, const Protocol &proto);
// Explicit soft evidence, not an exact 64-bit authentication decision.
std::optional<Frame> repair(const File &file, const Protocol &proto);
} // namespace mark::fn
