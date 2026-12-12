#include "flow.hpp"
#include <bit>
#include <map>
#include <numeric>
#include <set>
#include <tuple>

namespace mark {
namespace {
using Node = TSNode;
using Kind = Site::Kind;
constexpr auto lo = ts_node_start_byte, hi = ts_node_end_byte;
constexpr auto child = ts_node_child;
constexpr auto parent = ts_node_parent;
constexpr auto named = ts_node_named_child;
constexpr auto count = ts_node_child_count;
constexpr auto length = ts_node_named_child_count;
View kind(Node n) {
    return ts_node_is_null(n) ? View{} : ts_node_type(n);
}
Node field(Node n, View name) {
    return ts_node_child_by_field_name(n, name.data(), name.size());
}
bool is(View k, std::initializer_list<View> family) {
    return std::find(family.begin(), family.end(), k) != family.end();
}
bool contains(Node a, Node b) {
    return lo(a) <= lo(b) && hi(b) <= hi(a);
}
void descend(vector<Node> &work, Node n) {
    for (unsigned i = length(n); i; --i)
        work.push_back(named(n, i - 1));
}
View text(View src, Node n) {
    return src.substr(lo(n), hi(n) - lo(n));
}

// Each stage maps to a reproducible representative of a semantic equivalence
// class. The inverse constructs the selected member from the representative.
// This isolates byte offsets, name changes and changed visitation order.
struct Stage {
    View src;
    vector<Site> &sites;
    const Bytes *target;
    size_t cursor, end;
    vector<std::tuple<uint32_t, uint32_t, string>> edits;
    Byte select(Kind k, Node n, Byte bit, Byte cost) {
        if (!target) {
            sites.push_back({k, lo(n), hi(n), bit, cost});
            return 0;
        }
        if (cursor >= end || sites[cursor].kind != k || bit)
            throw std::runtime_error("flow stage drift: " + std::to_string(k));
        return target->at(cursor++);
    }
    void edit(Node n, View replacement) {
        if (text(src, n) != replacement)
            edits.emplace_back(lo(n), hi(n), string(replacement));
    }
    string render() {
        if (target && cursor != end)
            throw std::runtime_error("flow stage count changed");
        std::sort(edits.begin(), edits.end());
        string out;
        out.reserve(src.size());
        size_t pos = 0;
        for (auto &[a, b, to] : edits) {
            if (pos > a)
                throw std::runtime_error("overlapping semantic rewrites");
            out.append(src.substr(pos, a - pos));
            out += to;
            pos = b;
        }
        out += src.substr(pos);
        return out;
    }
};

// A finite, symmetric vocabulary. Never invent opaque suffixes. Multiword
// names have a partner only when the spelling round trip is unambiguous.
string alternate(View s) {
    static const std::map<View, View> choices = []() {
        std::map<View, View> m;
        for (auto [a, b] : std::initializer_list<std::pair<View, View>>{
                 {"cnt", "count"},     {"idx", "index"},    {"tmp", "temp"},      {"i", "j"},
                 {"len", "length"},    {"cur", "current"},  {"prev", "previous"}, {"res", "result"},
                 {"num", "number"},    {"pos", "position"}, {"val", "value"},     {"ptr", "pointer"},
                 {"src", "source"},    {"dst", "dest"},     {"msg", "message"},   {"buf", "buffer"},
                 {"str", "text"},      {"it", "iter"},      {"out", "output"},    {"ans", "answer"},
                 {"dir", "direction"}, {"args", "params"},  {"diff", "delta"},    {"vec", "values"},
                 {"err", "error"},     {"lhs", "left"},     {"rhs", "right"}}) {
            m.emplace(a, b);
            m.emplace(b, a);
        }
        return m;
    }();
    if (auto it = choices.find(s); it != choices.end())
        return string(it->second);
    if (s.size() < 3 || s.size() > 60 || s[0] < 'a' || s[0] > 'z')
        return {};
    bool snake = s.find('_') != View::npos;
    string out;
    bool upper = false;
    for (char c : s) {
        if (c >= 'a' && c <= 'z') {
            out += char(upper ? c - 'a' + 'A' : c);
            upper = false;
        } else if (c >= '0' && c <= '9' && !upper)
            out += c;
        else if (snake && c == '_' && !upper)
            upper = true;
        else if (!snake && c >= 'A' && c <= 'Z') {
            out += '_';
            out += char(c - 'A' + 'a');
        } else
            return {};
    }
    if (upper || out == s || out.size() > 60 || choices.contains(out) ||
        is(out, {"static_cast", "dynamic_cast", "const_cast", "reinterpret_cast", "co_await", "co_return",
                 "co_yield", "and_eq", "or_eq", "xor_eq", "not_eq", "bit_cast"}))
        return {};
    return out;
}
// Check both directions, including keyword and length guards: the grammar
// of legal inputs need not be closed under an arbitrary spelling change.
string partner(View s) {
    auto p = alternate(s);
    return !p.empty() && alternate(p) == s ? p : string{};
}
string orbit(View s) {
    auto p = partner(s);
    return p.empty() || s < p ? string(s) : p;
}

// Closed lexical families. Every spelling, including camel/snake variants of
// the same compound, must reconstruct the *same* ordered dictionary on read.
// Never allocate arbitrary suffixes or rename externally visible symbols.
using Lexicon = vector<string>;
Lexicon vocabulary(View id) {
    static const auto table = [] {
        std::map<string, Lexicon, std::less<>> dictionary;
        for (const Lexicon &words :
             vector<Lexicon>{{"i", "j", "k", "idx", "index", "pos", "position", "ix"},
                             {"n", "m", "len", "length", "size", "sz", "num", "number"},
                             {"cnt", "count", "counter", "tally"},
                             {"res", "result", "ans", "answer", "out", "output", "ret", "retval"},
                             {"tmp", "temp", "tmpVal", "tempValue"},
                             {"val", "value", "v", "item"},
                             {"sum", "total", "acc", "subtotal"},
                             {"cur", "current", "curr", "now"},
                             {"prev", "previous", "last", "prior"},
                             {"s", "str", "text", "stringValue"},
                             {"buf", "buffer", "data", "storage"},
                             {"it", "iter", "iterator", "cursor"},
                             {"x", "y", "z", "w"},
                             {"a", "b", "c", "d"},
                             {"l", "left", "lo", "low"},
                             {"r", "right", "hi", "high"},
                             {"arr", "array", "vec", "values"},
                             {"flag", "ok", "valid", "isValid"},
                             {"t", "time"}}) {
            // Own keys: the initializer lists are temporary.
            for (const auto &word : words)
                dictionary.emplace(word, words);
        }
        return dictionary;
    }();
    if (auto it = table.find(id); it != table.end())
        return it->second;
    // Factor *compound* names into independently reversible morphemes. Do
    // not form names by appending counters. Only admit full camel/snake
    // round trips; cap the product before rank arithmetic.
    auto other = partner(id);
    if (other.empty() || table.contains(other))
        return {};
    View snake = id.find('_') == View::npos ? View(other) : id;
    if (snake.find('_') == View::npos)
        return id < other ? Lexicon{string(id), other} : Lexicon{other, string(id)};
    static const auto tokens = [] {
        std::map<View, View> pairs;
        for (auto [a, b] : std::initializer_list<std::pair<View, View>>{
                 {"idx", "index"},       {"cnt", "count"},    {"val", "value"},     {"len", "length"},
                 {"num", "number"},      {"sz", "size"},      {"cur", "current"},   {"prev", "previous"},
                 {"res", "result"},      {"ans", "answer"},   {"str", "string"},    {"pos", "position"},
                 {"buf", "buffer"},      {"arr", "array"},    {"vec", "vector"},    {"src", "source"},
                 {"dst", "destination"}, {"ptr", "pointer"},  {"col", "column"},    {"tmp", "temp"},
                 {"min", "minimum"},     {"max", "maximum"},  {"sum", "total"},     {"diff", "difference"},
                 {"acc", "accumulator"}, {"elem", "element"}, {"msg", "message"},   {"err", "error"},
                 {"out", "output"},      {"arg", "argument"}, {"iter", "iterator"}, {"rem", "remainder"},
                 {"start", "begin"},     {"end", "stop"},     {"lo", "low"},        {"hi", "high"}}) {
            pairs.emplace(a, b);
            pairs.emplace(b, a);
        }
        return pairs;
    }();
    Lexicon product{string{}};
    while (!snake.empty()) {
        auto cut = snake.find('_');
        View part = snake.substr(0, cut);
        auto it = tokens.find(part);
        auto n = product.size();
        for (size_t i = 0; i < n; ++i) {
            auto &prefix = product[i];
            if (!prefix.empty())
                prefix += '_';
            if (it != tokens.end() && n < 16) {
                string next = prefix + string(std::max(part, it->second));
                prefix += std::min(part, it->second);
                product.push_back(std::move(next));
            } else
                prefix += part;
        }
        if (cut == View::npos)
            break;
        snake.remove_prefix(cut + 1);
    }
    Lexicon words;
    for (auto &a : product) {
        auto b = partner(a);
        if (b.empty() || table.contains(a) || table.contains(b))
            continue;
        words.push_back(a);
        words.push_back(std::move(b));
    }
    if (std::find(words.begin(), words.end(), id) == words.end())
        return {};
    return words;
}
string palette_key(View id) {
    auto words = vocabulary(id);
    return words.empty() ? string(id) : words.front();
}
// Declarations in the admitted subset have one direct binding. A use must
// be dominated lexically by exactly one supported definition. Ignore neither
// shadow declarations nor syntactically ambiguous names: fence the binding.
struct Binding {
    Node name, scope;
    bool integer = false, local = false, safe = true;
    vector<Node> uses;
};
struct Function {
    Stage &stage;
    View ext;
    Node fn, body;
    vector<Node> nodes;
    bool rich = false;
    vector<Binding> defs;
    std::map<View, vector<size_t>> names;
    std::map<View, vector<Node>> uses;
    std::set<View> forbidden;
    bool blocked = false;
    View str(Node n) const { return text(stage.src, n); }
    bool cxx() const { return ext == ".c" || ext == ".cpp"; }
    void bind(Node name, Node scope, bool integer, bool local) {
        if (kind(name) != "identifier" || ts_node_is_null(scope))
            return;
        names[str(name)].push_back(defs.size());
        defs.push_back({name, scope, integer, local, true, {}});
    }
    void c_declaration(Node n) {
        bool param = kind(n) == "parameter_declaration";
        // A prototype parameter (including the signature of a callback)
        // cannot define a name used by the body of the surrounding function.
        if (param) {
            if (contains(body, n)) {
                blocked = true;
                return;
            }
            for (Node p = parent(n); !ts_node_is_null(p) && !ts_node_eq(p, fn); p = parent(p))
                if (is(kind(p), {"parameter_declaration", "optional_parameter_declaration"})) {
                    blocked = true;
                    return;
                }
        }
        Node scope = param ? fn : parent(n);
        if (!param && !is(kind(scope), {"compound_statement", "for_statement"})) {
            blocked = true;
            return;
        }
        Node ty = field(n, "type");
        if (ts_node_is_null(ty))
            return;
        bool integral =
            is(str(ty), {"int", "long", "short", "unsigned", "unsigned int", "long long", "unsigned long",
                         "unsigned long long", "signed int", "signed", "std::size_t"});
        for (unsigned i = 0; i < length(n); ++i) {
            View k = kind(named(n, i));
            // Block-scope extern still denotes a link-visible symbol. It is
            // not a local alpha-conversion even when all local uses agree.
            if (k == "storage_class_specifier" && str(named(n, i)) == "extern") {
                blocked = true;
                return;
            }
            if (is(k, {"type_qualifier", "storage_class_specifier", "attribute_specifier",
                       "attribute_declaration"}))
                integral = false;
        }
        for (unsigned i = 0; i < length(n); ++i) {
            Node d = named(n, i);
            if (ts_node_eq(d, ty))
                continue;
            if (kind(d) == "init_declarator")
                d = field(d, "declarator");
            bool scalar = integral && kind(d) == "identifier";
            while (is(kind(d), {"pointer_declarator", "reference_declarator", "array_declarator"})) {
                auto name = field(d, "declarator");
                d = ts_node_is_null(name) ? named(d, 0) : name;
            }
            bind(d, scope, scalar, !param);
        }
    }
    void collect(Node n) {
        View k = kind(n);
        if (k.starts_with("preproc_") || is(k, {"lambda_expression",
                                                "lambda",
                                                "class",
                                                "enum_specifier",
                                                "function_try_block",
                                                "init_statement",
                                                "alias_declaration",
                                                "type_definition",
                                                "requires_expression",
                                                "match_statement",
                                                "class_specifier",
                                                "struct_specifier",
                                                "union_specifier",
                                                "asm_statement",
                                                "gnu_asm_expression",
                                                "goto_statement",
                                                "labeled_statement",
                                                "function_definition",
                                                "function_declaration",
                                                "function_expression",
                                                "arrow_function",
                                                "class_definition",
                                                "with_statement",
                                                "global_statement",
                                                "nonlocal_statement",
                                                "import_statement",
                                                "import_from_statement",
                                                "list_comprehension",
                                                "set_comprehension",
                                                "dictionary_comprehension",
                                                "generator_expression",
                                                "interpolation",
                                                "delete_statement",
                                                "catch_clause",
                                                "structured_binding_declarator",
                                                "for_range_loop"}))
            blocked = true;
        if (k == "identifier") {
            auto id = str(n);
            uses[id].push_back(n);
            // Python resolves identifiers after Unicode normalization.
            if (ext == ".py" && std::any_of(id.begin(), id.end(), [](unsigned char c) { return c >= 128; }))
                blocked = true;
            if (id.find('\\') != View::npos || (ext == ".js" && is(id, {"eval", "Function"})) ||
                (ext == ".py" && is(id, {"locals", "_getframe", "f_locals", "currentframe", "vars", "eval",
                                         "exec", "globals", "dir", "inspect", "__dict__"})))
                blocked = true;
            auto up = parent(n);
            if (is(kind(up), {"qualified_identifier", "namespace_identifier", "function_declarator",
                              "keyword_argument", "attribute", "aliased_import",
                              "optional_parameter_declaration", "type_definition", "field_initializer",
                              "pair_pattern", "assignment_pattern", "required_parameter"}))
                forbidden.insert(id);
        } else if (is(k, {"type_identifier", "shorthand_property_identifier",
                          "shorthand_property_identifier_pattern", "namespace_identifier"}))
            forbidden.insert(str(n));
        if (cxx()) {
            if (is(k, {"declaration", "parameter_declaration"}))
                c_declaration(n);
            if (k == "call_expression") {
                auto call = field(n, "function");
                if (kind(call) == "identifier" &&
                    str(call).find_first_of("abcdefghijklmnopqrstuvwxyz") == View::npos)
                    blocked = true;
            }
        } else if (ext == ".js" && k == "variable_declarator") {
            auto declaration = parent(n), scope = parent(declaration);
            if (kind(declaration) == "lexical_declaration" &&
                is(kind(scope), {"statement_block", "for_statement"}))
                bind(field(n, "name"), scope, false, true);
            else
                blocked = true;
        } else if (ext == ".py" && is(k, {"assignment", "for_statement"})) {
            auto name = field(n, "left");
            if (kind(name) == "identifier" && !names.contains(str(name)))
                bind(name, body, false, true);
        }
    }
    Function(Stage &s, View extension, Node function)
        : stage(s), ext(extension), fn(function), body(field(fn, "body")) {
        // Deleted/defaulted C++ members can be function_definition nodes
        // without a body. Never read byte ranges from a null TSNode.
        if (ts_node_is_null(body)) {
            blocked = true;
            return;
        }
        vector<Node> stack;
        descend(stack, fn);
        while (!stack.empty() && !blocked) {
            Node n = stack.back();
            stack.pop_back();
            nodes.push_back(n);
            collect(n);
            descend(stack, n);
        }
        if (blocked)
            return;
        for (auto &d : defs) {
            auto id = str(d.name);
            for (auto j : names[id]) {
                auto &other = defs[j];
                if (&d != &other && (contains(d.scope, other.scope) || contains(other.scope, d.scope)))
                    d.safe = false;
            }
            for (auto n : uses[id])
                if (contains(d.scope, n)) {
                    if (lo(n) < lo(d.name))
                        d.safe = false;
                    d.uses.push_back(n);
                }
            if (forbidden.contains(id))
                d.safe = false;
        }
    }
    const Binding *resolve(Node id) const {
        if (kind(id) != "identifier")
            return nullptr;
        auto it = names.find(str(id));
        if (it == names.end())
            return nullptr;
        for (size_t i : it->second) {
            auto &d = defs[i];
            if (d.safe && contains(d.scope, id) && lo(d.name) <= lo(id))
                return &d;
        }
        return nullptr;
    }
    // A family with A free spellings and k bindings is one injective
    // assignment, not k independent binary choices. Rank its A!/(A-k)!
    // permutations in declaration order with truncated Lehmer digits.
    void allocate() {
        std::map<string, vector<const Binding *>> groups;
        std::set<View> mobile;
        for (auto &d : defs) {
            View id = str(d.name);
            if (!d.safe || (!d.local && !cxx()) || names.at(id).size() != 1 ||
                uses.at(id).size() != d.uses.size() || vocabulary(id).empty())
                continue;
            groups[palette_key(id)].push_back(&d);
            mobile.insert(id);
        }
        for (auto &[key, group] : groups) {
            auto free = vocabulary(key);
            std::erase_if(free, [&](const string &w) {
                return forbidden.contains(w) || (uses.contains(w) && !mobile.contains(w)) ||
                       (ext == ".py" && w == "dir");
            });
            if (free.size() < group.size() || group.size() > 8)
                continue;
            uint64_t count = 1, rank = 0;
            auto remaining = free;
            size_t cost = 0;
            for (auto d : group) {
                auto p = std::find(remaining.begin(), remaining.end(), str(d->name));
                if (p == remaining.end()) {
                    count = 0;
                    break;
                }
                rank = rank * remaining.size() + (p - remaining.begin());
                count *= remaining.size();
                remaining.erase(p);
                ++cost;
            }
            if (count < 2)
                continue;
            // Disjoint dyadic bands preserve *every* original assignment,
            // including tail ranks, without a decoder side table.
            uint64_t base = 0, width = std::bit_floor(count);
            while (rank >= base + width) {
                base += width;
                width = std::bit_floor(count - base);
            }
            uint64_t selected = base;
            for (uint64_t bit = 1; bit < width; bit <<= 1)
                if (stage.select(Site::Rename, group.front()->name, !!((rank - base) & bit),
                                 Byte(std::min<size_t>(32, 3 + cost))))
                    selected += bit;
            if (selected == rank)
                continue;
            for (auto d : group) {
                count /= free.size();
                auto p = free.begin() + selected / count;
                for (Node token : d->uses)
                    stage.edit(token, *p);
                selected %= count;
                free.erase(p);
            }
        }
    }
    void rename() {
        for (auto &d : defs) {
            if (!d.safe || (!d.local && !cxx()))
                continue;
            auto id = str(d.name);
            auto alt = partner(id);
            if (alt.empty() || forbidden.contains(alt) || (ext == ".py" && alt == "dir"))
                continue;
            // The alternative must be absent throughout the lexical region,
            // including nested scopes. Parameter names of dynamic languages
            // are not private: callers can pass them by name.
            bool conflict = false;
            if (auto it = uses.find(alt); it != uses.end())
                for (auto n : it->second)
                    if (contains(d.scope, n))
                        conflict = true;
            for (auto n : uses[id])
                if (!contains(d.scope, n) && !cxx())
                    conflict = true;
            if (!cxx() && uses.contains(alt))
                conflict = true;
            if (auto it = names.find(alt); it != names.end())
                for (auto j : it->second)
                    if (contains(defs[j].scope, d.scope))
                        conflict = true;
            if (conflict)
                continue;
            const Byte bit = id > alt;
            auto choice =
                stage.select(Site::Rename, d.name, bit, Byte(std::min<size_t>(32, 3 + d.uses.size())));
            if (choice != bit)
                for (Node token : d.uses)
                    stage.edit(token, alt);
        }
    }
    bool scalar(Node n) const {
        auto d = resolve(n);
        return d && d->integer;
    }
    bool literal(Node n) const {
        return kind(n) == "number_literal" && str(n).find_first_not_of("0123456789") == View::npos;
    }
    // Pure, statically integral expression trees only. A scalar atom and a
    // strictly tighter subtree can trade places without reassociation.
    // A top-down antichain makes the edits disjoint; a second (atom) pass
    // can still operate inside the normalized child.
    static int precedence(View op) {
        if (op == "*")
            return 8;
        if (op == "+" || op == "-")
            return 7;
        if (is(op, {"<", ">", "<=", ">="}))
            return 6;
        if (is(op, {"==", "!="}))
            return 5;
        if (op == "&")
            return 4;
        if (op == "^")
            return 3;
        if (op == "|")
            return 2;
        return 0;
    }
    bool pure(Node n, unsigned budget = 12) const {
        if (!budget)
            return false;
        if (scalar(n) || literal(n))
            return true;
        if (kind(n) == "parenthesized_expression" && count(n) == 3)
            return pure(child(n, 1), budget - 1);
        return kind(n) == "binary_expression" && count(n) == 3 && precedence(kind(child(n, 1))) &&
               pure(child(n, 0), budget - 1) && pure(child(n, 2), budget - 1);
    }
    void subtrees() {
        unsigned end = 0;
        for (auto n : nodes) {
            if (lo(n) < end || str(n).find_first_of("/\\\r\n") != View::npos)
                continue;
            if (kind(n) == "conditional_expression" && count(n) == 5) {
                // Branch polarity is independent of the mirror bit: < and >
                // are strict; >= and <= are weak. Preserve both lazy arms.
                auto cond = child(n, 0), yes = child(n, 2), no = child(n, 4);
                if (kind(cond) != "binary_expression" || count(cond) != 3 || str(yes) == str(no) ||
                    !pure(cond) || !pure(yes) || !pure(no))
                    continue;
                auto op = child(cond, 1);
                auto s = kind(op);
                if (!is(s, {"<", ">", "<=", ">=", "==", "!="}))
                    continue;
                Byte bit = is(s, {"<=", ">=", "!="});
                if (stage.select(Site::TreeSwap, n, bit, 6) != bit) {
                    stage.edit(op, s == "<"    ? ">="
                                   : s == ">"  ? "<="
                                   : s == "<=" ? ">"
                                   : s == ">=" ? "<"
                                   : s == "==" ? "!="
                                               : "==");
                    stage.edit(yes, str(no));
                    stage.edit(no, str(yes));
                }
                end = hi(n);
                continue;
            }
            if (kind(n) != "binary_expression" || count(n) != 3)
                continue;
            auto a = child(n, 0), op = child(n, 1), b = child(n, 2);
            auto s = kind(op);
            if (!precedence(s) || s == "-")
                continue;
            auto atom = [&](Node x) { return scalar(x) || literal(x); };
            if (atom(a) == atom(b))
                continue;
            Node tree = atom(a) ? b : a;
            if (kind(tree) != "binary_expression" || count(tree) != 3 ||
                precedence(kind(child(tree, 1))) <= precedence(s) || !pure(tree))
                continue;
            Byte bit = atom(a);
            if (stage.select(Site::TreeSwap, n, bit, 5) != bit) {
                string reverse(s);
                if (s[0] == '<' || s[0] == '>')
                    reverse[0] = s[0] == '<' ? '>' : '<';
                stage.edit(a, str(b));
                stage.edit(op, reverse);
                stage.edit(b, str(a));
            }
            end = hi(n);
        }
    }
    // Memory, exceptions, implicit conversions and side effects are barriers.
    // Restrict operand exchange to two built-in integral atoms. No calls, casts,
    // chained comparisons, overloaded operators or floating-point rewrites.
    void operators() {
        unsigned skip = 0;
        for (Node n : nodes) {
            if (lo(n) < skip)
                continue;
            auto k = kind(n);
            if (k == "binary_expression" && count(n) == 3) {
                auto a = child(n, 0), op = child(n, 1), b = child(n, 2);
                auto s = kind(op);
                bool commute = is(s, {"+", "*", "&", "|", "^"});
                if ((!commute && !is(s, {"<", ">", "<=", ">=", "==", "!="})) || str(a) == str(b))
                    continue;
                bool x = scalar(a), y = scalar(b);
                if (!((x && y) || (x && literal(b)) || (y && literal(a))))
                    continue;
                if (!is(kind(parent(n)),
                        {"condition_clause", "parenthesized_expression", "binary_expression",
                         "return_statement", "conditional_expression", "for_statement", "init_declarator",
                         "assignment_expression", "subscript_expression", "subscript_argument_list"}))
                    continue;
                // Keep comparison atoms contiguous with any surrounding punctuation.
                if (str(n).find_first_of("/\\\r\n") != View::npos)
                    continue;
                Byte bit = str(a) > str(b);
                if (stage.select(commute ? Site::Commute : Site::Mirror, n, bit, 5) == bit)
                    continue;
                string reverse(s);
                if (s[0] == '<' || s[0] == '>')
                    reverse[0] = s[0] == '<' ? '>' : '<';
                stage.edit(a, str(b));
                stage.edit(op, reverse);
                stage.edit(b, str(a));
            } else if (k == "update_expression" || k == "assignment_expression") {
                auto up = parent(n);
                bool loop = kind(up) == "for_statement" && ts_node_eq(field(up, "update"), n);
                if (!loop && kind(up) != "expression_statement")
                    continue;
                auto id = field(n, k == "update_expression" ? "argument" : "left");
                if (!scalar(id))
                    continue;
                string name(str(id));
                for (string sign : {"+", "-"}) {
                    string pre = sign + sign + name, post = name + sign + sign;
                    if (rich) {
                        // Four equivalent discarded-value updates, not two
                        // independent rewrites that might overlap.
                        const std::array choices{pre, post, name + " " + sign + "= 1",
                                                 name + " = " + name + " " + sign + " 1"};
                        auto p = std::find(choices.begin(), choices.end(), str(n));
                        if (p == choices.end())
                            continue;
                        unsigned old = p - choices.begin();
                        unsigned next = stage.select(Site::Update, n, old & 1, 2);
                        next |= stage.select(Site::Update, n, old >> 1, 2) << 1;
                        stage.edit(n, choices[next]);
                        skip = hi(n);
                        break;
                    }
                    // The value of the expression must be discarded. Preserve
                    // the exact inverse even when both spellings are common.
                    string zero = pre, one = post;
                    if (loop) {
                        zero = pre;
                        one = name + " " + sign + "= 1";
                        if (str(n) != zero && str(n) != one) {
                            zero = post;
                            one = name + sign + "=1";
                        }
                    }
                    if (str(n) != zero && str(n) != one)
                        continue;
                    Byte bit = str(n) == one;
                    if (stage.select(Site::Update, n, bit, 2) != bit)
                        stage.edit(n, bit ? zero : one);
                    break;
                }
            }
        }
    }
    struct Item {
        Node stmt;
        string key;
        std::set<View> reads;
        View output;
    };
    // Abstract effect summary for a straight-line single-definition region.
    // A store to a fresh automatic integer is its only permitted effect.
    std::optional<Item> summary(Node n) const {
        if (kind(n) != "declaration" || length(n) != 2 || kind(named(n, 1)) != "init_declarator")
            return {};
        Node decl = named(n, 1), name = field(decl, "declarator"), rhs = field(decl, "value");
        if (!scalar(name) || ts_node_is_null(rhs) || str(n).find_first_of("/\\\n\r") != View::npos)
            return {};
        Item out{n, rich ? palette_key(str(name)) : orbit(str(name)), {}, str(name)};
        vector<Node> work{rhs};
        while (!work.empty()) {
            auto v = work.back();
            work.pop_back();
            if (literal(v))
                continue;
            if (scalar(v)) {
                if (str(v) == out.output)
                    return {};
                out.reads.insert(str(v));
                continue;
            }
            if (kind(v) == "parenthesized_expression" && count(v) == 3) {
                work.push_back(child(v, 1));
                continue;
            }
            if (kind(v) != "binary_expression" || count(v) != 3 ||
                !is(kind(child(v, 1)), {"+", "-", "*", "&", "|", "^", "<", ">", "<=", ">=", "==", "!="}))
                return {};
            work.push_back(child(v, 0));
            work.push_back(child(v, 2));
        }
        return out;
    }
    // Count, rank and unrank linear extensions by subset DP. For non-powers
    // of two, partition ranks into disjoint dyadic intervals: a decoder can
    // infer the same interval from any choice within it, without a manifest.
    void schedule(const vector<Item> &run) {
        unsigned n = run.size();
        if (n < 2)
            return;
        vector<unsigned> ids(n), deps(n);
        std::iota(ids.begin(), ids.end(), 0);
        std::sort(ids.begin(), ids.end(), [&](auto a, auto b) { return run[a].key < run[b].key; });
        for (unsigned i = 0; i < n; i++) {
            if (i && run[ids[i - 1]].key == run[ids[i]].key)
                return;
            for (unsigned j = 0; j < n; j++)
                if (run[i].reads.contains(run[j].output)) {
                    if (j >= i)
                        return;
                    deps[i] |= 1u << j;
                }
        }
        unsigned full = (1u << n) - 1;
        vector<unsigned> paths(full + 1);
        paths[full] = 1;
        auto ready = [&](unsigned mask, unsigned j) { return !(mask & (1u << j)) && !(deps[j] & ~mask); };
        for (unsigned mask = full; mask--;)
            for (unsigned j : ids)
                if (ready(mask, j))
                    paths[mask] += paths[mask | (1u << j)];
        unsigned rank = 0, mask = 0;
        for (unsigned i = 0; i < n; i++) {
            for (unsigned j : ids) {
                if (j == i)
                    break;
                if (ready(mask, j))
                    rank += paths[mask | (1u << j)];
            }
            mask |= 1u << i;
        }
        unsigned base = 0, size = std::bit_floor(paths[0]);
        while (rank >= base + size) {
            base += size;
            size = std::bit_floor(paths[0] - base);
        }
        unsigned selected = base;
        for (unsigned j = 1; j < size; j *= 2) {
            auto bit = stage.select(Site::Schedule, run.front().stmt, Byte(bool((rank - base) & j)), 6);
            if (bit)
                selected += j;
        }
        if (selected == rank)
            return;
        mask = 0;
        for (auto &dest : run)
            for (unsigned j : ids)
                if (ready(mask, j)) {
                    unsigned next = mask | (1u << j);
                    if (selected >= paths[next]) {
                        selected -= paths[next];
                        continue;
                    }
                    stage.edit(dest.stmt, str(run[j].stmt));
                    mask = next;
                    break;
                }
    }
    void schedules() {
        for (auto block : nodes)
            if (kind(block) == "compound_statement") {
                vector<Item> run;
                for (unsigned j = 0; j < length(block); j++) {
                    auto n = named(block, j);
                    auto item = summary(n);
                    if (!item || run.size() == 8 ||
                        (!run.empty() && stage.src.substr(hi(run.back().stmt), lo(n) - hi(run.back().stmt))
                                                 .find_first_not_of(" \t\r\n") != View::npos)) {
                        schedule(run);
                        run.clear();
                    }
                    if (item)
                        run.push_back(*item);
                }
                schedule(run);
            }
    }
};

// Only operate within complete function definitions. Do not attempt to parse
// C preprocessor replacement lists, template or macro bodies as expressions.
void analyze(Stage &s, View ext, Node root, Kind pass, bool rich) {
    bool c = ext == ".c" || ext == ".cpp";
    if (!c && pass != Site::Rename)
        return;
    // A definition in a disabled-looking conditional may still be active at build time.
    if (c)
        for (size_t hash = s.src.find('#'); hash != View::npos; hash = s.src.find('#', hash + 1)) {
            auto start = s.src.find_first_not_of(" \t", hash + 1);
            if (start != View::npos && s.src.substr(start).starts_with("define"))
                return;
        }
    vector<Node> work{root}, functions;
    while (!work.empty()) {
        auto n = work.back();
        work.pop_back();
        View k = kind(n);
        if (c && is(k, {"preproc_def", "preproc_function_def"}))
            return;
        if (is(k, {"template_declaration", "preproc_if", "preproc_ifdef"}))
            continue;
        if (k == "function_definition" || (ext == ".js" && k == "function_declaration"))
            functions.push_back(n);
        else
            descend(work, n);
    }
    for (Node fn : functions) {
        Function f(s, ext, fn);
        f.rich = rich;
        if (f.blocked)
            continue;
        if (pass == Site::TreeSwap) {
            f.subtrees();
            continue;
        }
        if (pass == Site::Schedule)
            f.schedules();
        else if (pass == Site::Rename)
            rich ? f.allocate() : f.rename();
        else
            f.operators();
    }
}
constexpr std::array layers{Site::Schedule, Site::Rename, Site::TreeSwap, Site::Mirror};
struct Form {
    bool rich;
    vector<Site> sites;
    std::array<size_t, layers.size() + 1> boundaries{};
    string normal;
    Form(View input, View ext, Profile profile)
        : rich(profile == Profile::Orbit || profile == Profile::OrbitReadPadded), normal(input) {
        Tree tree(nullptr, ts_tree_delete);
        for (size_t i = 0; i < layers.size(); i++) {
            if (!rich && layers[i] == Site::TreeSwap) {
                boundaries[i + 1] = sites.size();
                continue;
            }
            if (!tree)
                tree = parse_tree(normal, ext);
            if (!tree) {
                if (i == 0)
                    return;
                throw std::runtime_error("unparsable semantic representative");
            }
            Stage stage{normal, sites, nullptr, 0, 0, {}};
            analyze(stage, ext, ts_tree_root_node(tree.get()), layers[i], rich);
            boundaries[i + 1] = sites.size();
            if (!stage.edits.empty()) {
                normal = stage.render();
                tree.reset();
            }
        }
        // A semantic-only frame never uses syntactic positions, even as
        // padding. Changes to the syntax tail alone cannot shift its payload.
        if (profile == Profile::SemanticOnly)
            return;
        auto base = plain_sites(normal, ext, "stable",
                                profile == Profile::ReadPadded || profile == Profile::OrbitReadPadded);
        sites.insert(sites.end(), base.begin(), base.end());
    }
    string synthesize(const File &f, View ext, const Bytes &target) {
        if (target.size() != sites.size() || f.sites.size() != sites.size())
            throw std::runtime_error("invalid flow target");
        auto split = boundaries.back();
        File plain{f.name, std::move(normal), {sites.begin() + split, sites.end()}};
        string out = plain_edit(plain, Bytes(target.begin() + split, target.end()));
        for (size_t i = layers.size(); i--;) {
            if (boundaries[i] == boundaries[i + 1])
                continue;
            auto tree = parse_tree(out, ext);
            if (!tree)
                throw std::runtime_error("invalid flow syntax: " + f.name);
            Stage stage{out, sites, &target, boundaries[i], boundaries[i + 1], {}};
            analyze(stage, ext, ts_tree_root_node(tree.get()), layers[i], rich);
            out = stage.render();
        }
        return out;
    }
};
} // namespace
vector<Site> flow_sites(View text, View ext, Profile profile) {
    return Form(text, ext, profile).sites;
}
// A single additional observation of the received code. Reject if the caller
// supplied edited bits rather than the current parse: never silently undo
// simulated channel corruption by rereading clean source text.
std::optional<Cover> reflow_observation(const Cover &cover, bool orbit) {
    Cover out;
    bool changed = false;
    for (auto &f : cover) {
        string ext = fs::path(f.name).extension().string();
        if (ext == ".py" || f.text.empty() || f.text.find('(') == string::npos) {
            out.push_back({f.name, {}, f.sites});
            continue;
        }
        auto padded = Form(f.text, ext, orbit ? Profile::OrbitReadPadded : Profile::ReadPadded).sites;
        if (padded.size() <= f.sites.size()) {
            out.push_back({f.name, {}, f.sites});
            continue;
        }
        auto strict = flow_sites(f.text, ext, orbit ? Profile::Orbit : Profile::Mixed);
        if (!std::equal(strict.begin(), strict.end(), f.sites.begin(), f.sites.end(),
                        [](const Site &a, const Site &b) { return a.kind == b.kind && a.bit == b.bit; }))
            return {};
        out.push_back({f.name, {}, std::move(padded)});
        changed = true;
    }
    if (!changed)
        return {};
    return out;
}
string flow_edit(const File &file, const Bytes &target, Profile profile) {
    string ext = fs::path(file.name).extension().string();
    return Form(file.text, ext, profile).synthesize(file, ext, target);
}
} // namespace mark
