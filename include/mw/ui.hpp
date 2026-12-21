#pragma once
// Layer 1: immediate-mode components on top of the HTML tree.
//
// A view is a function that is re-run on every request. Widgets append HTML to
// the tree and *return* what happened to them:
//
//   ui.region("count", [&] { ui.textf("Count: {}", n); });
//   if (ui.button("+")) ++n;
//
// Each request runs the view twice: a Dispatch pass applies the browser's input
// and lets widgets return true (its HTML is thrown away), then a Render pass
// draws the updated state. This avoids IMGUI's one-frame lag, which a single
// request/response cycle has no room for.
//
// Widget identity comes from an ID stack, as in Dear ImGui: the label mixed
// with any enclosing push_id() / region() scopes. "Text##key" shows "Text" but
// hashes the whole label; "Text###key" hashes only "key".
//
// Regions are the unit of partial update: RegionTracker re-sends only regions
// whose own content changed, as htmx out-of-band swaps.

#include "mw/html.hpp"

#include <cstdint>
#include <format>
#include <initializer_list>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>

namespace mw {

// What the browser sent: which widget fired, plus every input value on the page.
// Both passes see it: Dispatch applies it, Render compares inputs against it.
struct Event {
    std::string target;                                   // DOM id of the widget that fired
    std::unordered_map<std::string, std::string> values;  // input name -> value (last one wins)
};

enum class Pass { Dispatch, Render };

// Per-widget persistent state (ImGui's "storage"). Slots not touched during a
// Render pass are dropped by sweep(), so state disappears with its widget.
class StateStore {
public:
    template <class T>
    T& get(std::uint64_t key) {
        auto& slot = slots_[key];
        if (!slot.ptr) {
            slot.ptr = std::make_shared<T>();
            slot.type = typeid(T);
        } else if (slot.type != typeid(T)) {
            throw std::logic_error("mw::Ui::state: key reused with a different type");
        }
        slot.touched = true;
        return *static_cast<T*>(slot.ptr.get());
    }

    void begin_frame();
    void sweep();
    std::size_t size() const { return slots_.size(); }

private:
    struct Slot {
        std::shared_ptr<void> ptr;
        std::type_index type = typeid(void);
        bool touched = false;
    };
    std::unordered_map<std::uint64_t, Slot> slots_;
};

struct ButtonOptions {
    std::string cls;
    bool disabled = false;
    std::string confirm;  // browser confirm() prompt before posting
};

struct InputOptions {
    std::string placeholder;
    // Post when Enter is pressed; input_text() then returns true on submit
    // instead of on change.
    bool submit_on_enter = false;
    // Custom hx-trigger to post on, e.g. "input changed delay:300ms". Without
    // one, the value simply travels with the next event on the page.
    std::string trigger;
    std::string type = "text";
};

struct SelectOption {
    std::string value;
    std::string label;
};

struct RadioOptions {
    // Post as soon as the choice changes (the default); otherwise the value
    // travels with the next event on the page.
    bool post_on_change = true;
};

struct SelectOptions {
    // Post as soon as the choice changes (the default); otherwise the value
    // travels with the next event on the page.
    bool post_on_change = true;
    bool disabled = false;
};

struct NumberOptions {
    std::optional<long long> min, max;
    long long step = 1;
    // Post when the value changes (on blur or arrow keys); otherwise the value
    // travels with the next event on the page.
    bool post_on_change = false;
};

struct TextAreaOptions {
    std::string placeholder;
    int rows = 4;
    std::string trigger;  // as InputOptions::trigger
};

struct CanvasOptions {
    // Context type the host should acquire for this canvas, recorded as
    // data-mw-canvas: "2d", "webgl", "webgl2", ... Drawing itself is
    // host-specific; in WebAssembly see mw/wasm.hpp.
    std::string context = "2d";
    std::string cls;
    std::string style;
    std::string fallback;  // inner text, shown by browsers without <canvas>
};

// Parameters a WebAssembly canvas view receives from the server, in order.
using WasmParams = std::vector<std::pair<std::string, std::string>>;

struct WasmCanvasOptions {
    // The view inside the module to run (mw::wasm::CanvasView, registered with
    // MW_CANVAS_VIEW). Empty = the module's first registered view.
    std::string view;
    std::string cls;
    std::string style;
    std::string fallback;  // inner text, shown by browsers without <canvas>
};

struct RegionOptions {
    std::string tag = "div";
    std::string cls;
    // Open an ID scope named after the region (the default). Without one, the
    // widgets inside keep the ids they would have outside it, so they survive
    // regions being added or moved around them.
    bool scope = true;
};

class Ui {
public:
    // `root_id` names the root element and seeds every widget id, so several
    // UIs can share one document.
    Ui(Pass pass, const Event* event, std::string event_url, StateStore& store, std::string root_id = "mw-root");
    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;

    Pass pass() const { return pass_; }
    bool dispatching() const { return pass_ == Pass::Dispatch; }

    // ---- Identity -----------------------------------------------------------

    class IdScope {
    public:
        IdScope(const IdScope&) = delete;
        IdScope& operator=(const IdScope&) = delete;
        ~IdScope() { ui_->seeds_.pop_back(); }

    private:
        friend class Ui;
        explicit IdScope(Ui& ui) : ui_(&ui) {}
        Ui* ui_;
    };

    [[nodiscard]] IdScope push_id(std::string_view key);
    [[nodiscard]] IdScope push_id(std::int64_t key);

    // Component-local state keyed by the current ID scope; default-constructed
    // on first use and kept for as long as it is asked for every frame.
    template <class T>
    T& state(std::string_view key) {
        return store_.get<T>(mix(seeds_.back(), key));
    }

    // ---- Layer 0 interop ----------------------------------------------------

    void add(html::Node node);

    template <class F>
    void el(std::string tag, std::initializer_list<html::Attr> attrs, F&& body) {
        auto n = html::Node::element(std::move(tag));
        for (const auto& a : attrs) n.set(a);
        container(std::move(n), std::forward<F>(body));
    }

    // ---- Widgets ------------------------------------------------------------

    void text(std::string_view s);
    template <class... A>
    void textf(std::format_string<A...> fmt, A&&... args) {
        text(std::format(fmt, std::forward<A>(args)...));
    }
    void heading(std::string_view s, int level = 2);

    bool button(std::string_view label, const ButtonOptions& opts = {});
    // Makes any element post an event when clicked (a table row, an icon), like a
    // button. `key` is its id part. Returns true in the Dispatch pass when it fired.
    bool action(std::string_view key, html::Node& node);
    // A value the browser sent with this event (an input, or hx-vals), or nullptr.
    const std::string* value(std::string_view name) const;
    bool input_text(std::string_view label, std::string& value, const InputOptions& opts = {});
    bool checkbox(std::string_view label, bool& value);
    // A drop-down. Returns true when the browser sent a different value; a value
    // that is not among `options` is ignored.
    bool select(std::string_view label, std::string& value, const std::vector<SelectOption>& options,
                const SelectOptions& opts = {});
    // A radio group. Returns true when the browser sent a different value.
    bool radio_group(std::string_view label, std::string& value, const std::vector<SelectOption>& options,
                     const RadioOptions& opts = {});
    // A table with a header row. `columns` are the header labels; `rows` calls
    // `body` for each row with a cell-adder callback.
    template <class F>
    void table(std::vector<std::string> columns, F&& body) {
        auto tbl = html::table(html::cls("mw-table"));
        auto thead = html::thead();
        auto hr = html::tr();
        for (auto& c : columns) hr.append(html::th(std::move(c)));
        thead.append(std::move(hr));
        tbl.append(std::move(thead));
        auto tb = html::tbody();
        body([&](std::vector<html::Node> cells) {
            auto tr = html::tr();
            for (auto& c : cells) tr.append(std::move(c));
            tb.append(std::move(tr));
        });
        tbl.append(std::move(tb));
        add(std::move(tbl));
    }
    // A whole-number input, clamped to [min, max]; unparsable input is ignored.
    // Returns true when the value changed.
    bool input_number(std::string_view label, long long& value, const NumberOptions& opts = {});
    bool input_number(std::string_view label, int& value, const NumberOptions& opts = {});
    bool textarea(std::string_view label, std::string& value, const TextAreaOptions& opts = {});
    // A plain link (navigation, not an event).
    void link(std::string_view text, std::string href, std::string_view cls = {});
    // A <canvas> element. Returns its DOM id, which a WebAssembly view passes
    // to mw::wasm::canvas(id) to draw on it (see mw/wasm.hpp). Hosts that
    // cannot draw (the server) render the element blank. Canvas pixels are not
    // HTML: when a region swap replaces the element, web/mw.js reports the new
    // element so the view can redraw.
    std::string canvas(std::string_view key, int width, int height, const CanvasOptions& opts = {});
    // A <canvas> drawn by a WebAssembly module that the server serves at
    // /_mw/wasm/<module>.js (built with mywicked_add_wasm_module() in CMake).
    // The browser loads the module once and runs its view on the canvas; the
    // view draws every animation frame. `params` reach the view's params()
    // live: when they change, the region re-renders and the running view gets
    // the new values, keeping its canvas and GL context. Returns the DOM id.
    std::string wasm_canvas(std::string_view key, std::string_view module, int width, int height,
                            const WasmParams& params = {}, const WasmCanvasOptions& opts = {});

    // ---- Layout -------------------------------------------------------------

    template <class F>
    void row(F&& body) {
        el("div", {html::cls("mw-row")}, std::forward<F>(body));
    }
    template <class F>
    void column(F&& body) {
        el("div", {html::cls("mw-col")}, std::forward<F>(body));
    }
    template <class F>
    void card(F&& body) {
        el("section", {html::cls("mw-card")}, std::forward<F>(body));
    }

    // A separately updatable fragment. Also opens an ID scope named `name`
    // unless opts.scope is false.
    template <class F>
    void region(std::string_view name, F&& body, const RegionOptions& opts = {}) {
        auto h = claim(name, "region");
        auto n = html::Node::element(opts.tag);
        n.set(html::id(dom_id('r', h)));
        n.set(html::flag("data-mw-region"));
        if (!opts.cls.empty()) n.set(html::cls(opts.cls));
        open_regions_.push_back(*n.get("id"));
        if (opts.scope) {
            seeds_.push_back(h);
            IdScope scope(*this);
            container(std::move(n), std::forward<F>(body));
        } else {
            container(std::move(n), std::forward<F>(body));
        }
        open_regions_.pop_back();
    }

    const html::Node& root() const { return root_; }
    // True if an input in this region no longer matches what the browser shows.
    bool stale(const std::string& region_id) const { return stale_.contains(region_id); }

private:
    template <class F>
    void container(html::Node node, F&& body) {
        // Only ancestors are on the stack, and an ancestor's sibling list is
        // never appended to while we are inside it, so these pointers are stable.
        html::Node& n = stack_.back()->append(std::move(node));
        stack_.push_back(&n);
        body();
        stack_.pop_back();
    }

    static std::uint64_t mix(std::uint64_t seed, std::string_view key);
    static std::string dom_id(char prefix, std::uint64_t h);
    std::uint64_t claim(std::string_view id_part, std::string_view what);
    const std::string* client_value(const std::string& name) const;
    void check_client_value(const std::string& name, std::string_view rendered);
    bool fired(const std::string& dom_id) const;

    Pass pass_;
    const Event* event_;
    std::string event_url_;
    StateStore& store_;
    html::Node root_;
    std::vector<html::Node*> stack_;
    std::vector<std::uint64_t> seeds_;
    std::unordered_set<std::uint64_t> used_;
    std::vector<std::string> open_regions_;
    std::unordered_set<std::string> stale_;
};

// Remembers what the browser currently shows, region by region, and turns the
// next frame into the smallest set of out-of-band swaps that brings it up to date.
class RegionTracker {
public:
    // The whole root: for a page load, or as an out-of-band swap to resync a
    // browser whose DOM is unknown.
    std::string full(const Ui& ui, bool oob = false);
    // Only the regions whose own content changed (nested regions excluded).
    std::string delta(const Ui& ui);

private:
    std::unordered_map<std::string, std::size_t> last_;
};

}  // namespace mw
