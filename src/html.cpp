#include "mw/html.hpp"

#include <algorithm>
#include <array>

namespace mw::html {

Node& Node::set(Attr a) {
    for (auto& existing : attrs_) {
        if (existing.name == a.name) {
            existing = std::move(a);
            return *this;
        }
    }
    attrs_.push_back(std::move(a));
    return *this;
}

const std::string* Node::get(std::string_view name) const {
    for (const auto& a : attrs_) {
        if (a.name == name) return &a.value;
    }
    return nullptr;
}

Node& Node::append(Node child) {
    children_.push_back(std::move(child));
    return children_.back();
}

namespace {
// Lookup tables: escape replacement per byte, or nullptr for "copy as-is".
// Built once; O(1) per character instead of a switch chain.
struct EscapeTable {
    std::string_view repl[256];
    bool needs_escape = false;
    EscapeTable(bool attr) {
        for (int i = 0; i < 256; ++i) repl[i] = {};
        repl[static_cast<unsigned char>('&')] = "&amp;";
        repl[static_cast<unsigned char>('<')] = "&lt;";
        repl[static_cast<unsigned char>('>')] = "&gt;";
        if (attr) repl[static_cast<unsigned char>('"')] = "&quot;";
        for (int i = 0; i < 256; ++i) if (!repl[i].empty()) needs_escape = true;
    }
    // Returns true if s contains any char that needs escaping.
    bool has_special(std::string_view s) const {
        for (unsigned char c : s) if (!repl[c].empty()) return true;
        return false;
    }
};
const EscapeTable kTextEsc(false);
const EscapeTable kAttrEsc(true);
}  // namespace

void escape_text(std::string_view s, std::string& out) {
    // Fast path: no special chars — bulk copy.
    if (!kTextEsc.has_special(s)) {
        out += s;
        return;
    }
    for (unsigned char c : s) {
        auto r = kTextEsc.repl[c];
        if (r.empty()) out += static_cast<char>(c);
        else out += r;
    }
}

void escape_attr(std::string_view s, std::string& out) {
    if (!kAttrEsc.has_special(s)) {
        out += s;
        return;
    }
    for (unsigned char c : s) {
        auto r = kAttrEsc.repl[c];
        if (r.empty()) out += static_cast<char>(c);
        else out += r;
    }
}

namespace hx {
std::string_view to_string(Swap s) {
    switch (s) {
        case Swap::InnerHTML: return "innerHTML";
        case Swap::OuterHTML: return "outerHTML";
        case Swap::BeforeBegin: return "beforebegin";
        case Swap::AfterBegin: return "afterbegin";
        case Swap::BeforeEnd: return "beforeend";
        case Swap::AfterEnd: return "afterend";
        case Swap::Delete: return "delete";
        case Swap::None: return "none";
    }
    return "innerHTML";
}
}  // namespace hx

namespace {

constexpr std::array<std::string_view, 13> kVoidTags{
    "area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"};

bool is_void(std::string_view tag) { return std::ranges::find(kVoidTags, tag) != kVoidTags.end(); }

void write_attr(const Attr& a, std::string& out) {
    out += ' ';
    out += a.name;
    if (a.boolean) return;
    out += "=\"";
    escape_attr(a.value, out);
    out += '"';
}

void render_node(const Node& n, std::string& out, const RenderOptions& opts, bool is_root) {
    switch (n.kind()) {
        case Node::Kind::Text: escape_text(n.data(), out); return;
        case Node::Kind::Raw: out += n.data(); return;
        case Node::Kind::Fragment:
            for (const auto& c : n.children()) render_node(c, out, opts, false);
            return;
        case Node::Kind::Element: break;
    }
    if (!is_root && opts.substitute && opts.substitute(n, out)) return;

    out += '<';
    out += n.data();
    for (const auto& a : n.attrs()) write_attr(a, out);
    if (is_root) {
        for (const auto& a : opts.extra_root_attrs) write_attr(a, out);
    }
    out += '>';
    if (is_void(n.data())) return;

    // <script> and <style> contents are raw text in HTML: escaping would break them.
    bool raw_text = n.data() == "script" || n.data() == "style";
    for (const auto& c : n.children()) {
        if (raw_text && c.kind() == Node::Kind::Text) {
            out += c.data();
        } else {
            render_node(c, out, opts, false);
        }
    }
    out += "</";
    out += n.data();
    out += '>';
}

}  // namespace

void render(const Node& node, std::string& out, const RenderOptions& opts) { render_node(node, out, opts, true); }

namespace {
std::size_t estimate_size(const Node& n) {
    std::size_t sz = n.data().size() * 2 + 4;  // <tag></tag>
    for (const auto& a : n.attrs()) sz += a.name.size() + a.value.size() + 4;
    for (const auto& c : n.children()) sz += estimate_size(c);
    return sz;
}
}  // namespace

std::string to_string(const Node& node) {
    std::string out;
    out.reserve(estimate_size(node));
    render(node, out);
    return out;
}

}  // namespace mw::html
