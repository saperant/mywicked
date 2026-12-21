#include "mw/ui.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace mw {

namespace {

constexpr std::uint64_t kFnvOffset = 14695981039346656037ull;
constexpr std::uint64_t kFnvPrime = 1099511628211ull;

struct Label {
    std::string_view visible;
    std::string_view id;
};

Label parse_label(std::string_view label) {
    if (auto p = label.find("###"); p != std::string_view::npos) return {label.substr(0, p), label.substr(p + 3)};
    if (auto p = label.find("##"); p != std::string_view::npos) return {label.substr(0, p), label};
    return {label, label};
}

}  // namespace

// ---- StateStore -------------------------------------------------------------

void StateStore::begin_frame() {
    for (auto& [key, slot] : slots_) slot.touched = false;
}

void StateStore::sweep() {
    std::erase_if(slots_, [](const auto& kv) { return !kv.second.touched; });
}

// ---- Ui ---------------------------------------------------------------------

Ui::Ui(Pass pass, const Event* event, std::string event_url, StateStore& store, std::string root_id)
    : pass_(pass),
      event_(event),
      event_url_(std::move(event_url)),
      store_(store),
      // The root is always a region, so a page without regions still updates
      // correctly (just less surgically). Every request includes all inputs.
      root_(html::div(html::id(root_id), html::cls("mw-root"), html::flag("data-mw-region"),
                      html::hx::swap(html::hx::Swap::None), html::hx::include("#" + root_id))) {
    stack_.push_back(&root_);
    seeds_.push_back(mix(kFnvOffset, root_id));
    open_regions_.push_back(std::move(root_id));
    if (pass_ == Pass::Render) store_.begin_frame();
}

std::uint64_t Ui::mix(std::uint64_t seed, std::string_view key) {
    // FNV-1a over the key's length and bytes; the length keeps scope
    // boundaries unambiguous ("ab"/"c" vs "a"/"bc").
    std::uint64_t h = seed;
    auto feed = [&](unsigned char c) {
        h ^= c;
        h *= kFnvPrime;
    };
    std::size_t n = key.size();
    for (int i = 0; i < 8; ++i, n >>= 8) feed(static_cast<unsigned char>(n));
    for (unsigned char c : key) feed(c);
    return h;
}

std::string Ui::dom_id(char prefix, std::uint64_t h) {
    // Manual hex: ~10x faster than std::format("{:016x}") on the hot path.
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(17);
    out += prefix;
    for (int shift = 60; shift >= 0; shift -= 4) out += kHex[(h >> shift) & 0xF];
    return out;
}

std::uint64_t Ui::claim(std::string_view id_part, std::string_view what) {
    auto h = mix(seeds_.back(), id_part);
    if (!used_.insert(h).second) {
        throw std::logic_error(std::format(
            "mw::Ui: duplicate {} id '{}' in this scope; wrap it in ui.push_id() or use a 'Label##unique' label",
            what, id_part));
    }
    return h;
}

const std::string* Ui::client_value(const std::string& name) const {
    if (!event_) return nullptr;
    auto it = event_->values.find(name);
    return it == event_->values.end() ? nullptr : &it->second;
}

void Ui::check_client_value(const std::string& name, std::string_view rendered) {
    // The browser's input already holds what the user typed, so the region
    // must be re-sent whenever the view rendered something else (e.g. cleared it).
    if (pass_ != Pass::Render) return;
    if (auto v = client_value(name); v && *v != rendered) stale_.insert(open_regions_.back());
}

bool Ui::fired(const std::string& id) const { return pass_ == Pass::Dispatch && event_ && event_->target == id; }

Ui::IdScope Ui::push_id(std::string_view key) {
    seeds_.push_back(mix(seeds_.back(), key));
    return IdScope(*this);
}

Ui::IdScope Ui::push_id(std::int64_t key) { return push_id(std::to_string(key)); }

void Ui::add(html::Node node) { stack_.back()->append(std::move(node)); }

void Ui::text(std::string_view s) { add(html::span(html::cls("mw-text"), s)); }

void Ui::heading(std::string_view s, int level) {
    level = std::clamp(level, 1, 6);
    add(html::el(std::format("h{}", level), s));
}

bool Ui::button(std::string_view label, const ButtonOptions& opts) {
    auto [visible, id_part] = parse_label(label);
    auto id = dom_id('w', claim(id_part, "button"));
    auto b = html::button(html::id(id), html::type("button"), html::hx::post(event_url_ + id), visible);
    if (!opts.cls.empty()) b.set(html::cls(opts.cls));
    if (opts.disabled) b.set(html::disabled());
    if (!opts.confirm.empty()) b.set(html::hx::confirm(opts.confirm));
    add(std::move(b));
    return fired(id);
}

bool Ui::action(std::string_view key, html::Node& node) {
    auto id = dom_id('w', claim(key, "action"));
    node.set(html::id(id));
    node.set(html::hx::post(event_url_ + id));
    return fired(id);
}

const std::string* Ui::value(std::string_view name) const { return client_value(std::string(name)); }

bool Ui::input_text(std::string_view label, std::string& value, const InputOptions& opts) {
    auto [visible, id_part] = parse_label(label);
    auto id = dom_id('w', claim(id_part, "input"));

    bool changed = false;
    if (auto v = dispatching() ? client_value(id) : nullptr) {
        changed = *v != value;
        value = *v;
    }
    check_client_value(id, value);

    auto in = html::input(html::id(id), html::name(id), html::type(opts.type), html::value(value));
    if (!opts.placeholder.empty()) in.set(html::placeholder(opts.placeholder));
    if (opts.submit_on_enter || !opts.trigger.empty()) {
        in.set(html::hx::post(event_url_ + id));
        in.set(html::hx::trigger(opts.trigger.empty() ? "keyup[key=='Enter']" : opts.trigger));
    }
    if (visible.empty()) {
        add(std::move(in));
    } else {
        add(html::label(html::cls("mw-field"), html::span(visible), std::move(in)));
    }
    return opts.submit_on_enter ? fired(id) : changed;
}

bool Ui::checkbox(std::string_view label, bool& value) {
    auto [visible, id_part] = parse_label(label);
    auto id = dom_id('w', claim(id_part, "checkbox"));

    // Unchecked boxes are not submitted, so a hidden marker named id~ travels with
    // every event: the box was on the page, and without its own value it is off.
    // (A hidden "0" under the same name would depend on the order the browser
    // sends values in; htmx puts the triggering element first.)
    bool changed = false;
    if (dispatching()) {
        const std::string* v = client_value(id);
        if (v || client_value(id + "~")) {
            bool now = v && *v == "1";
            changed = now != value;
            value = now;
        }
    }
    check_client_value(id, value ? "1" : "0");

    auto box = html::input(html::id(id), html::type("checkbox"), html::name(id), html::value("1"),
                           html::hx::post(event_url_ + id), html::hx::trigger("change"));
    if (value) box.set(html::checked());
    add(html::label(html::cls("mw-check"), html::input(html::type("hidden"), html::name(id + "~"), html::value("0")),
                    std::move(box), visible));
    return changed;
}

bool Ui::select(std::string_view label, std::string& value, const std::vector<SelectOption>& options,
                const SelectOptions& opts) {
    auto [visible, id_part] = parse_label(label);
    auto id = dom_id('w', claim(id_part, "select"));

    bool changed = false;
    if (auto v = dispatching() ? client_value(id) : nullptr) {
        bool known = std::ranges::any_of(options, [&](const SelectOption& o) { return o.value == *v; });
        if (known) {
            changed = *v != value;
            value = *v;
        }
    }
    check_client_value(id, value);

    auto sel = html::select(html::id(id), html::name(id));
    if (opts.post_on_change) {
        sel.set(html::hx::post(event_url_ + id));
        sel.set(html::hx::trigger("change"));
    }
    if (opts.disabled) sel.set(html::disabled());
    for (const auto& o : options) {
        auto opt = html::option(html::value(o.value), o.label);
        if (o.value == value) opt.set(html::flag("selected"));
        sel.append(std::move(opt));
    }
    if (visible.empty()) {
        add(std::move(sel));
    } else {
        add(html::label(html::cls("mw-field"), html::span(visible), std::move(sel)));
    }
    return changed;
}

bool Ui::radio_group(std::string_view label, std::string& value, const std::vector<SelectOption>& options,
                     const RadioOptions& opts) {
    auto [visible, id_part] = parse_label(label);
    auto group_id = dom_id('g', claim(id_part, "radio group"));

    bool changed = false;
    if (auto v = dispatching() ? client_value(group_id) : nullptr) {
        bool known = std::ranges::any_of(options, [&](const SelectOption& o) { return o.value == *v; });
        if (known) {
            changed = *v != value;
            value = *v;
        }
    }

    auto container = html::div(html::cls("mw-radio-group"), html::id(group_id));
    if (!visible.empty()) {
        container.append(html::span(html::cls("mw-field-label"), visible));
    }
    for (const auto& o : options) {
        auto rid = group_id + "-" + o.value;
        auto inp = html::input(html::id(rid), html::type("radio"), html::name(group_id), html::value(o.value));
        if (o.value == value) inp.set(html::checked());
        if (opts.post_on_change) {
            inp.set(html::hx::post(event_url_ + rid));
            inp.set(html::hx::trigger("change"));
        }
        container.append(html::label(html::cls("mw-check"), std::move(inp), o.label));
    }
    add(std::move(container));
    return changed;
}

bool Ui::input_number(std::string_view label, long long& value, const NumberOptions& opts) {
    auto [visible, id_part] = parse_label(label);
    auto id = dom_id('w', claim(id_part, "number"));

    auto clamp = [&](long long v) {
        if (opts.min) v = std::max(v, *opts.min);
        if (opts.max) v = std::min(v, *opts.max);
        return v;
    };
    bool changed = false;
    if (auto v = dispatching() ? client_value(id) : nullptr) {
        long long parsed = 0;
        auto [end, ec] = std::from_chars(v->data(), v->data() + v->size(), parsed);
        if (ec == std::errc() && end == v->data() + v->size()) {
            parsed = clamp(parsed);
            changed = parsed != value;
            value = parsed;
        }
    }
    check_client_value(id, std::to_string(value));

    auto in = html::input(html::id(id), html::name(id), html::type("number"), html::value(std::to_string(value)),
                          html::attr("step", std::to_string(opts.step)), html::attr("inputmode", "numeric"));
    if (opts.min) in.set(html::attr("min", std::to_string(*opts.min)));
    if (opts.max) in.set(html::attr("max", std::to_string(*opts.max)));
    if (opts.post_on_change) {
        in.set(html::hx::post(event_url_ + id));
        in.set(html::hx::trigger("change"));
    }
    if (visible.empty()) {
        add(std::move(in));
    } else {
        add(html::label(html::cls("mw-field"), html::span(visible), std::move(in)));
    }
    return changed;
}

bool Ui::input_number(std::string_view label, int& value, const NumberOptions& opts) {
    long long v = value;
    bool changed = input_number(label, v, opts);
    value = static_cast<int>(v);
    return changed;
}

bool Ui::textarea(std::string_view label, std::string& value, const TextAreaOptions& opts) {
    auto [visible, id_part] = parse_label(label);
    auto id = dom_id('w', claim(id_part, "textarea"));

    bool changed = false;
    if (auto v = dispatching() ? client_value(id) : nullptr) {
        changed = *v != value;
        value = *v;
    }
    check_client_value(id, value);

    auto ta = html::textarea(html::id(id), html::name(id), html::attr("rows", std::to_string(opts.rows)), value);
    if (!opts.placeholder.empty()) ta.set(html::placeholder(opts.placeholder));
    if (!opts.trigger.empty()) {
        ta.set(html::hx::post(event_url_ + id));
        ta.set(html::hx::trigger(opts.trigger));
    }
    if (visible.empty()) {
        add(std::move(ta));
    } else {
        add(html::label(html::cls("mw-field"), html::span(visible), std::move(ta)));
    }
    return changed;
}

void Ui::link(std::string_view text, std::string href, std::string_view cls) {
    auto a = html::a(html::href(std::move(href)), text);
    if (!cls.empty()) a.set(html::cls(std::string(cls)));
    add(std::move(a));
}

std::string Ui::canvas(std::string_view key, int width, int height, const CanvasOptions& opts) {
    auto id = dom_id('c', claim(key, "canvas"));
    auto c = html::canvas(html::id(id), html::attr("width", std::to_string(width)),
                          html::attr("height", std::to_string(height)), html::attr("data-mw-canvas", opts.context));
    if (!opts.cls.empty()) c.set(html::cls(opts.cls));
    if (!opts.style.empty()) c.set(html::attr("style", opts.style));
    if (!opts.fallback.empty()) c.append(html::text(opts.fallback));
    add(std::move(c));
    return id;
}

namespace {

std::string form_encode(std::string_view s) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

}  // namespace

std::string Ui::wasm_canvas(std::string_view key, std::string_view module, int width, int height,
                            const WasmParams& params, const WasmCanvasOptions& opts) {
    auto id = dom_id('c', claim(key, "wasm canvas"));
    std::string query;
    for (const auto& [k, v] : params) {
        if (!query.empty()) query += '&';
        query += form_encode(k) + '=' + form_encode(v);
    }
    // The browser keeps the <canvas> element across swaps (hx-preserve), so its
    // pixels and GL context survive; the parameters travel on the wrapper.
    auto c = html::canvas(html::id(id), html::attr("width", std::to_string(width)),
                          html::attr("height", std::to_string(height)), html::attr("hx-preserve", "true"),
                          html::attr("data-mw-wasm", std::string(module)), html::attr("data-mw-view", opts.view));
    if (!opts.style.empty()) c.set(html::attr("style", opts.style));
    if (!opts.fallback.empty()) c.append(html::text(opts.fallback));
    auto wrap = html::div(html::cls(opts.cls.empty() ? "mw-wasm" : "mw-wasm " + opts.cls),
                          html::attr("data-mw-params", query), std::move(c));
    add(std::move(wrap));
    return id;
}

// ---- RegionTracker ----------------------------------------------------------

namespace {

struct RegionSnapshot {
    const html::Node* node;
    std::string id;
    std::size_t hash;  // of the region's own content, nested regions stubbed out
    int parent;
};

bool is_region(const html::Node& n) { return n.kind() == html::Node::Kind::Element && n.has("data-mw-region"); }

void collect(const html::Node& region, int parent, std::vector<RegionSnapshot>& out) {
    int self = static_cast<int>(out.size());
    out.push_back({&region, *region.get("id"), 0, parent});

    std::vector<const html::Node*> nested;
    html::RenderOptions opts;
    opts.substitute = [&](const html::Node& n, std::string& s) {
        if (!is_region(n)) return false;
        s += "<!--region ";
        s += *n.get("id");
        s += "-->";
        nested.push_back(&n);
        return true;
    };
    std::string own;
    html::render(region, own, opts);
    // FNV-1a inline: faster than std::hash<std::string> for our use (short strings).
    std::size_t hash = 14695981039346656037ull;
    for (unsigned char c : own) { hash ^= c; hash *= 1099511628211ull; }
    out[self].hash = hash;

    for (const auto* n : nested) collect(*n, self, out);
}

std::vector<RegionSnapshot> snapshot(const html::Node& root) {
    std::vector<RegionSnapshot> out;
    collect(root, -1, out);
    return out;
}

void remember(const std::vector<RegionSnapshot>& snaps, std::unordered_map<std::string, std::size_t>& last) {
    last.clear();
    for (const auto& s : snaps) last[s.id] = s.hash;
}

}  // namespace

static const html::Attr kOob = html::hx::swap_oob();

std::string RegionTracker::full(const Ui& ui, bool oob) {
    remember(snapshot(ui.root()), last_);
    std::string out;
    html::RenderOptions opts;
    if (oob) opts.extra_root_attrs = {&kOob, 1};
    html::render(ui.root(), out, opts);
    return out;
}

std::string RegionTracker::delta(const Ui& ui) {
    auto snaps = snapshot(ui.root());

    // Snapshots are in pre-order, so a parent is always decided before its
    // children. A sent region already carries everything nested inside it.
    std::vector<bool> sent(snaps.size()), covered(snaps.size());
    std::string out;
    for (std::size_t i = 0; i < snaps.size(); ++i) {
        const auto& s = snaps[i];
        if (s.parent >= 0) covered[i] = covered[s.parent] || sent[s.parent];
        auto it = last_.find(s.id);
        bool dirty = it == last_.end() || it->second != s.hash || ui.stale(s.id);
        if (dirty && !covered[i]) {
            sent[i] = true;
            html::RenderOptions opts;
            opts.extra_root_attrs = {&kOob, 1};
            html::render(*s.node, out, opts);
        }
    }
    remember(snaps, last_);
    return out;
}

}  // namespace mw
