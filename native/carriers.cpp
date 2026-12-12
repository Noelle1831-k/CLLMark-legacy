#include "flow.hpp"
#include "mark.hpp"
#include <fstream>
#include <memory>
#include <tree_sitter/api.h>
#include <tuple>

extern "C" {
const TSLanguage *tree_sitter_c();
const TSLanguage *tree_sitter_cpp();
const TSLanguage *tree_sitter_python();
const TSLanguage *tree_sitter_javascript();
}
namespace mark {
namespace {
bool in(View s, std::initializer_list<View> choices) {
    return std::find(choices.begin(), choices.end(), s) != choices.end();
}
View type(TSNode n) {
    return ts_node_is_null(n) ? View{} : ts_node_type(n);
}
using Node = TSNode;
constexpr auto child = ts_node_child;
constexpr auto start = ts_node_start_byte;
constexpr auto finish = ts_node_end_byte;
constexpr auto count = ts_node_child_count;
struct Scanner {
    View src, ext, style;
    bool c_like;
    bool read_padding;
    vector<Site> sites;
    View text(Node n) const { return src.substr(start(n), finish(n) - start(n)); }
    void wrap(Node n, bool comparison, bool returning) {
        // Physical line breaks inserted by a formatter must not renumber later
        // carriers. Keep the single-line guard for Python implicit continuation.
        if (ts_node_is_null(n) ||
            ((style != "stable" || ext == ".py") && ts_node_start_point(n).row != ts_node_end_point(n).row))
            return;
        bool wrapped = type(n) == "parenthesized_expression";
        Node bare = n;
        if (wrapped) {
            if (count(n) != 3)
                return;
            bare = child(n, 1);
            if (start(bare) != start(n) + 1 || finish(bare) + 1 != finish(n)) {
                // A formatter may have split a wrapped expression right
                // after '('. This is an observation, never a writable site:
                // removing a group can change e.g. JavaScript return ASI.
                if (!read_padding || ext == ".py")
                    return;
                auto gap = [&](unsigned a, unsigned b) {
                    return a <= b && src.substr(a, b - a).find_first_not_of(" \t\r\n") == View::npos;
                };
                if (!gap(start(n) + 1, start(bare)) || !gap(finish(bare), finish(n) - 1))
                    return;
            }
        }
        View k = type(bare);
        bool compound = in(k, {"binary_expression", "binary_operator", "comparison_operator",
                               "boolean_operator", "unary_expression", "unary_operator", "not_operator"});
        if (!compound && (style == "subtle" ||
                          !in(k, {"identifier", "number", "number_literal", "integer", "float", "true",
                                  "false", "null", "none", "string", "string_literal", "char_literal",
                                  "call", "call_expression", "attribute", "member_expression",
                                  "field_expression", "subscript", "subscript_expression"})))
            return;
        if (comparison && (k != "binary_expression" || count(bare) != 3 ||
                           !in(type(child(bare, 1)), {"==", "!=", "<", ">", "<=", ">=", "===", "!=="})))
            return;
        // GCC can change NRVO for a parenthesized local. Also avoid ambiguous templates.
        if (ext == ".cpp" && ((returning && k == "identifier") || text(n).find("&&") != View::npos ||
                              text(n).find("||") != View::npos))
            return;
        if (c_like && in(k, {"identifier", "call_expression"})) {
            View id = text(bare).substr(0, text(bare).find('('));
            if (id.find_first_of("abcdefghijklmnopqrstuvwxyz") == View::npos)
                return;
        }
        sites.push_back({Site::Group, start(n), finish(n), Byte(wrapped), Byte(compound ? 2 : 4)});
    }
    void visit(Node n) {
        View k = type(n);
        if (k == "string" && !c_like) {
            View raw = text(n);
            if (raw.size() >= 2 && (raw.front() == '"' || raw.front() == '\'') &&
                raw.back() == raw.front() &&
                raw.substr(1, raw.size() - 2).find_first_of("\"'\\\r\n") == View::npos)
                sites.push_back({Site::Quote, start(n), finish(n), Byte(raw.front() == '\''), 2});
        } else if (k == "return_statement" && ts_node_named_child_count(n) == 1) {
            Node v = ts_node_named_child(n, 0);
            View prefix = src.substr(start(n), start(v) - start(n));
            if (prefix.size() > 6 && prefix.starts_with("return") &&
                prefix.find_first_not_of(style == "stable" && c_like ? " \t\r\n" : " \t", 6) == View::npos)
                wrap(v, false, true);
        } else if (ext == ".py" && in(k, {"if_statement", "elif_clause", "while_statement"})) {
            Node v = ts_node_child_by_field_name(n, "condition", 9);
            if (!ts_node_is_null(v) && start(v) && in(src.substr(start(v) - 1, 1), {" ", "\t"}))
                wrap(v, false, false);
        } else if (in(k,
                      {"assignment", "assignment_expression", "variable_declarator", "init_declarator"}) &&
                   count(n) == 3 && type(child(n, 1)) == "=") {
            wrap(child(n, 2), false, false);
        } else if (k == "binary_expression" && count(n) == 3 && in(type(child(n, 1)), {"&&", "||"})) {
            wrap(child(n, 0), true, false);
            wrap(child(n, 2), true, false);
        }
        if (style == "dense" && in(k, {"argument_list", "arguments", "parameters", "formal_parameters",
                                       "parameter_list", "list", "tuple", "array", "dictionary", "object",
                                       "initializer_list", "enumerator_list"})) {
            for (uint32_t i = 1; i < count(n); i++) {
                Node l = child(n, i - 1), r = child(n, i);
                if (type(l) != "," || !ts_node_is_named(r) || type(r) == "comment")
                    continue;
                auto a = finish(l), b = start(r);
                if (in(src.substr(a, b - a), {"", " "}))
                    sites.push_back({Site::Gap, a, b, Byte(a == b), 3});
            }
        }
    }
    void walk(Node root) {
        vector<Node> stack{root};
        while (!stack.empty()) {
            Node n = stack.back();
            stack.pop_back();
            View k = type(n);
            if (in(k, {"comment", "template_string", "concatenated_string", "string_literal",
                       "char_literal", "raw_string_literal", "regex", "preproc_def", "preproc_function_def",
                       "preproc_call", "preproc_include", "ERROR"}) ||
                (c_like && k == "argument_list"))
                continue;
            visit(n);
            if (k != "string")
                for (uint32_t i = ts_node_named_child_count(n); i > 0; --i)
                    stack.push_back(ts_node_named_child(n, i - 1));
        }
    }
};
} // namespace
string plain_edit(const File &file, const Bytes &target) {
    using Edit = std::tuple<uint32_t, uint32_t, string>;
    vector<Edit> edits;
    for (size_t i = 0; i < target.size(); ++i) {
        auto [kind, a, b, bit, cost] = file.sites.at(i);
        if (bit == target[i])
            continue;
        if (kind == Site::Group) {
            edits.emplace_back(a, a + bit, bit ? "" : "(");
            edits.emplace_back(b - bit, b, bit ? "" : ")");
        } else if (kind == Site::Quote) {
            string q = bit ? "\"" : "'";
            edits.emplace_back(a, a + 1, q);
            edits.emplace_back(b - 1, b, q);
        } else
            edits.emplace_back(a, b, bit ? " " : "");
    }
    std::sort(edits.begin(), edits.end());
    string out;
    size_t pos = 0;
    for (auto &[a, b, s] : edits) {
        if (pos > a)
            throw std::runtime_error("overlapping edits: " + file.name);
        out.append(file.text, pos, a - pos);
        out += s;
        pos = b;
    }
    return out.append(file.text, pos);
}
Tree parse_tree(View text, View ext) {
    bool c_like = in(ext, {".c", ".cpp"});
    if (c_like)
        for (auto token : {"__builtin_COLUMN", "source_location", "decltype", "__COLUMN__"})
            if (text.find(token) != View::npos)
                return Tree(nullptr, ts_tree_delete);
    if (text.size() > UINT32_MAX)
        throw std::runtime_error("source exceeds parser limit");
    auto lang = ext == ".c"     ? tree_sitter_c()
                : ext == ".cpp" ? tree_sitter_cpp()
                : ext == ".py"  ? tree_sitter_python()
                : ext == ".js"  ? tree_sitter_javascript()
                                : nullptr;
    std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(), ts_parser_delete);
    if (!lang || !ts_parser_set_language(parser.get(), lang))
        throw std::runtime_error("unsupported language or ABI");
    std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree(
        ts_parser_parse_string(parser.get(), nullptr, text.data(), text.size()), ts_tree_delete);
    if (!tree)
        throw std::runtime_error("parser failed");
    if (ts_node_has_error(ts_tree_root_node(tree.get())))
        tree.reset();
    return tree;
}
vector<Site> scan(View text, View ext, View style) {
    if (style == "orbit")
        return flow_sites(text, ext, Profile::Orbit);
    if (style == "semantic")
        return flow_sites(text, ext, Profile::SemanticOnly);
    if (style == "flow")
        return flow_sites(text, ext);
    return plain_sites(text, ext, style, false);
}
vector<Site> plain_sites(View text, View ext, View style, bool read_padding) {
    if (!in(style, {"syntax", "dense", "subtle", "stable"}))
        throw std::invalid_argument("unknown style");
    auto tree = parse_tree(text, ext);
    if (!tree)
        return {};
    Scanner s{text, ext, style, in(ext, {".c", ".cpp"}), read_padding, {}};
    s.walk(ts_tree_root_node(tree.get()));
    return std::move(s.sites);
}
Words read_bits(const Cover &files) {
    Words words;
    for (auto &f : files) {
        auto &word = words.emplace_back();
        for (auto &s : f.sites)
            word.push_back(s.bit);
    }
    return words;
}
void rewrite(Cover &files, const Words &target, View style) {
    auto old = read_bits(files);
    auto apply_edits = [style](const File &file, const Bytes &bits) {
        if (style == "orbit")
            return flow_edit(file, bits, Profile::Orbit);
        if (style == "flow" || style == "semantic")
            return flow_edit(file, bits, style == "flow" ? Profile::Mixed : Profile::SemanticOnly);
        return plain_edit(file, bits);
    };
    for (size_t i = 0; i < files.size(); i++) {
        File &f = files[i];
        if (old[i] == target.at(i))
            continue;
        File next{f.name, apply_edits(f, target[i]), {}};
        next.sites = scan(next.text, fs::path(f.name).extension().string(), style);
        bool ok = next.sites.size() == f.sites.size();
        for (size_t j = 0; ok && j < f.sites.size(); j++)
            ok = next.sites[j].kind == f.sites[j].kind && next.sites[j].bit == target.at(i).at(j);
        if (!ok || apply_edits(next, old[i]) != f.text)
            throw std::runtime_error("carrier synchronization failed: " + f.name);
        f = std::move(next);
    }
}
string read_file(const fs::path &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        throw std::runtime_error("cannot read " + path.string());
    f.exceptions(std::ios::badbit);
    return {std::istreambuf_iterator<char>(f), {}};
}
void write_file(const fs::path &path, View text) {
    std::ofstream f;
    f.exceptions(std::ios::failbit | std::ios::badbit);
    f.open(path, std::ios::binary);
    f.write(text.data(), text.size());
    f.close();
}
bool supported(const fs::path &path) {
    return in(path.extension().string(), {".py", ".js", ".c", ".cpp"});
}
Cover load(const fs::path &root, View style) {
    if (fs::is_regular_file(root) && !fs::is_symlink(root) && supported(root)) {
        auto ext = root.extension().string(), source = read_file(root);
        return {{"unit" + ext, source, scan(source, ext, style)}};
    }
    if (!fs::is_directory(root) || fs::is_symlink(root))
        throw std::invalid_argument("input must be a supported file or source directory");
    Cover files;
    for (auto &e : fs::recursive_directory_iterator(root)) {
        if (e.is_symlink() || (!e.is_directory() && !e.is_regular_file()))
            throw std::invalid_argument("links / special files not supported: " + e.path().string());
        if (e.is_regular_file() && supported(e.path())) {
            auto &f = files.emplace_back(
                File{e.path().lexically_relative(root).generic_string(), read_file(e.path()), {}});
            f.sites = scan(f.text, e.path().extension().string(), style);
        }
    }
    std::sort(files.begin(), files.end(), [](auto &a, auto &b) { return a.name < b.name; });
    return files;
}
} // namespace mark
