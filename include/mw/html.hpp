#pragma once
// Layer 0: an in-memory HTML tree with htmx-aware attribute helpers.
//
// Nothing here knows about state, requests or widgets. Nodes are plain values
// built with variadic helpers:
//
//   using namespace mw::html;
//   div(cls("card"), hx::post("/save"), h2("Title"), p("Body & more"))
//
// Strings become escaped text nodes; use raw() to inject markup verbatim.

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mw::html {

struct Attr {
    std::string name;
    std::string value;
    bool boolean = false;  // rendered bare, e.g. `checked`
};

class Node {
public:
    enum class Kind { Element, Text, Raw, Fragment };

    static Node element(std::string tag) { return Node(Kind::Element, std::move(tag)); }
    static Node text(std::string s) { return Node(Kind::Text, std::move(s)); }
    static Node raw(std::string s) { return Node(Kind::Raw, std::move(s)); }
    static Node fragment() { return Node(Kind::Fragment, {}); }

    Kind kind() const { return kind_; }
    // Tag name for elements, content for text and raw nodes.
    const std::string& data() const { return data_; }

    const std::vector<Attr>& attrs() const { return attrs_; }
    const std::vector<Node>& children() const { return children_; }

    // Adds an attribute, replacing any existing one with the same name.
    Node& set(Attr a);
    Node& set(std::string name, std::string value) { return set(Attr{std::move(name), std::move(value)}); }
    const std::string* get(std::string_view name) const;
    bool has(std::string_view name) const { return get(name) != nullptr; }

    // Appends a child and returns it. The reference stays valid until the
    // next append to this node.
    Node& append(Node child);

private:
    Node(Kind kind, std::string data) : kind_(kind), data_(std::move(data)) {}

    Kind kind_;
    std::string data_;
    std::vector<Attr> attrs_;
    std::vector<Node> children_;
};

// ---- Builders ---------------------------------------------------------------

namespace detail {
inline void put(Node& n, Attr a) { n.set(std::move(a)); }
inline void put(Node& n, Node child) { n.append(std::move(child)); }
inline void put(Node& n, std::string s) { n.append(Node::text(std::move(s))); }
inline void put(Node& n, std::string_view s) { n.append(Node::text(std::string(s))); }
inline void put(Node& n, const char* s) { n.append(Node::text(s)); }
inline void put(Node& n, std::vector<Node> children) {
    for (auto& c : children) n.append(std::move(c));
}
}  // namespace detail

template <class... Args>
Node el(std::string tag, Args&&... args) {
    Node n = Node::element(std::move(tag));
    (detail::put(n, std::forward<Args>(args)), ...);
    return n;
}

template <class... Args>
Node fragment(Args&&... args) {
    Node n = Node::fragment();
    (detail::put(n, std::forward<Args>(args)), ...);
    return n;
}

inline Node text(std::string s) { return Node::text(std::move(s)); }
inline Node raw(std::string s) { return Node::raw(std::move(s)); }

#define MW_HTML_TAG(tag)                                       \
    template <class... Args>                                   \
    Node tag(Args&&... args) {                                 \
        return el(#tag, std::forward<Args>(args)...);          \
    }
MW_HTML_TAG(a)
MW_HTML_TAG(article)
MW_HTML_TAG(aside)
MW_HTML_TAG(br)
MW_HTML_TAG(b)
MW_HTML_TAG(button)
MW_HTML_TAG(canvas)
MW_HTML_TAG(code)
MW_HTML_TAG(div)
MW_HTML_TAG(em)
MW_HTML_TAG(footer)
MW_HTML_TAG(form)
MW_HTML_TAG(h1)
MW_HTML_TAG(h2)
MW_HTML_TAG(h3)
MW_HTML_TAG(h4)
MW_HTML_TAG(header)
MW_HTML_TAG(hr)
MW_HTML_TAG(img)
MW_HTML_TAG(input)
MW_HTML_TAG(label)
MW_HTML_TAG(li)
MW_HTML_TAG(main)
MW_HTML_TAG(nav)
MW_HTML_TAG(ol)
MW_HTML_TAG(option)
MW_HTML_TAG(p)
MW_HTML_TAG(pre)
MW_HTML_TAG(section)
MW_HTML_TAG(select)
MW_HTML_TAG(small)
MW_HTML_TAG(span)
MW_HTML_TAG(strong)
MW_HTML_TAG(table)
MW_HTML_TAG(tbody)
MW_HTML_TAG(caption)
MW_HTML_TAG(td)
MW_HTML_TAG(textarea)
MW_HTML_TAG(tfoot)
MW_HTML_TAG(th)
MW_HTML_TAG(thead)
MW_HTML_TAG(tr)
MW_HTML_TAG(ul)
#undef MW_HTML_TAG

// ---- Attributes -------------------------------------------------------------

inline Attr attr(std::string name, std::string value) { return {std::move(name), std::move(value)}; }
inline Attr flag(std::string name) { return {std::move(name), {}, true}; }

inline Attr id(std::string v) { return {"id", std::move(v)}; }
inline Attr cls(std::string v) { return {"class", std::move(v)}; }
inline Attr href(std::string v) { return {"href", std::move(v)}; }
inline Attr type(std::string v) { return {"type", std::move(v)}; }
inline Attr name(std::string v) { return {"name", std::move(v)}; }
inline Attr value(std::string v) { return {"value", std::move(v)}; }
inline Attr placeholder(std::string v) { return {"placeholder", std::move(v)}; }
inline Attr checked() { return flag("checked"); }
inline Attr disabled() { return flag("disabled"); }

namespace hx {

enum class Swap { InnerHTML, OuterHTML, BeforeBegin, AfterBegin, BeforeEnd, AfterEnd, Delete, None };
std::string_view to_string(Swap s);

inline Attr get(std::string url) { return {"hx-get", std::move(url)}; }
inline Attr post(std::string url) { return {"hx-post", std::move(url)}; }
inline Attr put(std::string url) { return {"hx-put", std::move(url)}; }
inline Attr patch(std::string url) { return {"hx-patch", std::move(url)}; }
inline Attr del(std::string url) { return {"hx-delete", std::move(url)}; }
inline Attr target(std::string selector) { return {"hx-target", std::move(selector)}; }
inline Attr swap(Swap s) { return {"hx-swap", std::string(to_string(s))}; }
inline Attr swap(std::string spec) { return {"hx-swap", std::move(spec)}; }
inline Attr swap_oob(std::string spec = "true") { return {"hx-swap-oob", std::move(spec)}; }
inline Attr trigger(std::string spec) { return {"hx-trigger", std::move(spec)}; }
inline Attr include(std::string selector) { return {"hx-include", std::move(selector)}; }
inline Attr select(std::string selector) { return {"hx-select", std::move(selector)}; }
inline Attr vals(std::string json) { return {"hx-vals", std::move(json)}; }
inline Attr confirm(std::string message) { return {"hx-confirm", std::move(message)}; }
inline Attr indicator(std::string selector) { return {"hx-indicator", std::move(selector)}; }
inline Attr push_url(std::string url = "true") { return {"hx-push-url", std::move(url)}; }

}  // namespace hx

// ---- Rendering --------------------------------------------------------------

struct RenderOptions {
    // Extra attributes written on the outermost element only (e.g. hx-swap-oob).
    std::span<const Attr> extra_root_attrs;
    // Called for every element below the root. Return true after writing a
    // replacement into `out` to skip the element's normal rendering.
    std::function<bool(const Node&, std::string& out)> substitute;
};

void render(const Node& node, std::string& out, const RenderOptions& opts = {});
std::string to_string(const Node& node);

void escape_text(std::string_view s, std::string& out);
void escape_attr(std::string_view s, std::string& out);

}  // namespace mw::html
