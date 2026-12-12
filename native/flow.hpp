#pragma once
#include "mark.hpp"
#include <memory>
#include <tree_sitter/api.h>

namespace mark {
using Tree = std::unique_ptr<TSTree, decltype(&ts_tree_delete)>;
Tree parse_tree(View text, View ext);
vector<Site> plain_sites(View text, View ext, View style, bool read_padding);
std::optional<Cover> reflow_observation(const Cover &cover, bool orbit = false);
// Flow sites are indexed in reversible analysis stages, not in byte order.
enum class Profile { Mixed, SemanticOnly, ReadPadded, Orbit, OrbitReadPadded };
vector<Site> flow_sites(View text, View ext, Profile profile = Profile::Mixed);
string flow_edit(const File &file, const Bytes &target, Profile profile);
string plain_edit(const File &file, const Bytes &target);
} // namespace mark
