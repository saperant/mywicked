# HTML layer (`mw/html.hpp`)

Layer 0: an in-memory HTML tree with htmx-aware attribute helpers. Nothing here knows
about state, requests or widgets. Use it from any view via `ui.add(...)` when a widget
is not the right tool.

```cpp
using namespace mw::html;
ui.add(div(cls("card"), hx::post("/save"), h2("Title"), p("Body & more")));
```

## Nodes and builders

```cpp
Node n = el("div", attr("data-x", "1"), "text", raw("<b>verbatim</b>"), child_node);
Node f = fragment(p("a"), p("b"));          // a group with no wrapper element
Node t = text("escaped");                    // text node
Node r = raw("<b>not escaped</b>");          // injected verbatim
```

Strings become escaped text nodes; use `raw()` to inject markup verbatim.
Tag builders exist for the common tags: `a article aside br b button canvas code div em
footer form h1..h4 header hr img input label li main nav ol option p pre section select
small span strong table tbody caption td textarea tfoot th thead tr ul` — plus the
generic `el("custom-tag", ...)`.

`Node::set(attr)` adds or replaces an attribute; `node.get("id")` / `node.has(...)`;
`node.append(child)` returns the child.

## Attributes

```cpp
attr("name", "value")   // generic
flag("checked")         // rendered bare: <input checked>
id(...) cls(...) href(...) type(...) name(...) value(...) placeholder(...)
checked() disabled()
```

htmx attributes in `mw::html::hx`:

```cpp
hx::get/post/put/patch/del(url)   hx::target("#id")     hx::swap("outerHTML") / hx::swap(hx::Swap::OuterHTML)
hx::swap_oob()                    hx::trigger("change")  hx::include("#root")  hx::select("...")
hx::vals("{\"k\":\"v\"}")         hx::confirm("Sure?")   hx::indicator("#id")  hx::push_url()
```

## Rendering

```cpp
std::string s = mw::html::to_string(node);            // whole tree
void mw::html::render(node, out, RenderOptions{...}); // with hooks
```

`RenderOptions::extra_root_attrs` writes extra attributes on the outermost element only
(e.g. `hx-swap-oob`); `RenderOptions::substitute` is called for every element below the
root and may replace its rendering (used by the region differ to stub nested regions).

`escape_text` / `escape_attr` are exposed if you build strings by hand.
