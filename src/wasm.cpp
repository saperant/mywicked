// JavaScript bindings for the WebAssembly host. Every call returns an object
// with `html` and `redirect`, or `error` if the view threw.
#include "mw/wasm.hpp"

#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <stdexcept>
#include <vector>

namespace mw::wasm {

#ifdef __EMSCRIPTEN__

emscripten::val Canvas::element() {
    auto el = emscripten::val::global("document").call<emscripten::val>("getElementById", dom_id_);
    if (el.isNull() || el.isUndefined()) {
        throw std::runtime_error("mywicked: no <canvas> with id '" + dom_id_ + "' in the document");
    }
    // A region swap replaced the element: the old contexts are gone with it.
    if (!element_.isUndefined() && !element_.strictlyEquals(el)) contexts_.clear();
    element_ = el;
    return element_;
}

emscripten::val Canvas::context(const std::string& type) {
    auto el = element();
    auto it = contexts_.find(type);
    if (it == contexts_.end()) it = contexts_.emplace(type, el.call<emscripten::val>("getContext", type)).first;
    return it->second;
}

namespace {

std::unordered_map<std::string, std::unique_ptr<Canvas>>& canvas_registry() {
    static std::unordered_map<std::string, std::unique_ptr<Canvas>> r;
    return r;
}

std::vector<CanvasAttachHandler>& canvas_handlers() {
    static std::vector<CanvasAttachHandler> h;
    return h;
}

}  // namespace

Canvas& canvas(std::string_view dom_id) {
    auto& r = canvas_registry();
    auto it = r.find(std::string(dom_id));
    if (it != r.end()) return *it->second;
    return *r.emplace(std::string(dom_id), std::make_unique<Canvas>(std::string(dom_id))).first->second;
}

void Canvas2d::clear(double w, double h) { raw().call<void>("clearRect", 0.0, 0.0, w, h); }
void Canvas2d::fill_style(std::string_view css) { raw().set("fillStyle", std::string(css)); }
void Canvas2d::stroke_style(std::string_view css) { raw().set("strokeStyle", std::string(css)); }
void Canvas2d::line_width(double w) { raw().set("lineWidth", w); }
void Canvas2d::fill_rect(double x, double y, double w, double h) { raw().call<void>("fillRect", x, y, w, h); }
void Canvas2d::clear_rect(double x, double y, double w, double h) { raw().call<void>("clearRect", x, y, w, h); }
void Canvas2d::begin_path() { raw().call<void>("beginPath"); }
void Canvas2d::move_to(double x, double y) { raw().call<void>("moveTo", x, y); }
void Canvas2d::line_to(double x, double y) { raw().call<void>("lineTo", x, y); }
void Canvas2d::arc(double x, double y, double r, double a0, double a1) { raw().call<void>("arc", x, y, r, a0, a1); }
void Canvas2d::fill() { raw().call<void>("fill"); }
void Canvas2d::stroke() { raw().call<void>("stroke"); }
void Canvas2d::fill_text(std::string_view text, double x, double y) {
    raw().call<void>("fillText", std::string(text), x, y);
}

Canvas2d canvas2d(std::string_view dom_id) { return Canvas2d(dom_id); }

void on_canvas_attached(CanvasAttachHandler handler) { canvas_handlers().push_back(std::move(handler)); }

#endif  // __EMSCRIPTEN__


// Defined here so that linking the host also links the bindings below.
Host& host() {
    static Host instance;
    return instance;
}

namespace {

using emscripten::val;

Session& session() {
    static Session s;
    return s;
}

std::unordered_map<std::string, std::unique_ptr<PageRuntime>>& mounts() {
    static std::unordered_map<std::string, std::unique_ptr<PageRuntime>> m;
    return m;
}

val& invalidate_callback() {
    static val cb = val::undefined();
    return cb;
}

template <class F>
void for_each_string(const val& obj, F&& f) {
    if (obj.isUndefined() || obj.isNull()) return;
    val keys = val::global("Object").call<val>("keys", obj);
    int n = keys["length"].as<int>();
    for (int i = 0; i < n; ++i) {
        auto key = keys[i].as<std::string>();
        f(key, obj[key].as<std::string>());
    }
}

PageRuntime& runtime(const std::string& root_id) {
    auto it = mounts().find(root_id);
    if (it == mounts().end()) throw std::runtime_error("mywicked: nothing mounted at #" + root_id);
    return *it->second;
}

template <class F>
val guarded(F&& f) {
    val result = val::object();
    try {
        PageRuntime::Update up = f();
        result.set("html", up.html);
        result.set("redirect", up.redirect);
    } catch (const std::exception& e) {
        result.set("error", std::string(e.what()));
    }
    return result;
}

val mount(std::string page, std::string root_id, val params) {
    return guarded([&] {
        const auto* factory = host().find(page);
        if (!factory) throw std::runtime_error("mywicked: no page named '" + page + "'");
        PageRuntime::Options opts{.root_id = root_id, .event_url = "mw:" + root_id + "/", .params = {}};
        for_each_string(params, [&](const std::string& k, const std::string& v) { opts.params[k] = v; });
        auto rt = std::make_unique<PageRuntime>((*factory)(), session(), std::move(opts));
        rt->on_invalidate([root_id] {
            if (!invalidate_callback().isUndefined()) invalidate_callback()(root_id);
        });
        auto up = rt->render();
        mounts()[root_id] = std::move(rt);
        return up;
    });
}

val save_session() {
    val result = val::object();
    try {
        result.set("data", session().save());
    } catch (const std::exception& e) {
        result.set("error", std::string(e.what()));
    }
    return result;
}

void restore_session(std::string data) {
    if (data.empty()) return;
    session().restore(data);
}

val event(std::string root_id, std::string target, val values) {
    return guarded([&] {
        Event ev{.target = std::move(target), .values = {}};
        for_each_string(values, [&](const std::string& k, const std::string& v) { ev.values[k] = v; });
        return runtime(root_id).handle(ev);
    });
}

val refresh(std::string root_id) {
    return guarded([&] { return runtime(root_id).refresh(); });
}

val save_state(std::string root_id) {
    val result = val::object();
    try {
        result.set("data", runtime(root_id).save());
    } catch (const std::exception& e) {
        result.set("error", std::string(e.what()));
    }
    return result;
}

void restore_state(std::string root_id, std::string data) {
    auto it = mounts().find(root_id);
    if (it == mounts().end()) return;
    if (data.empty()) return;
    it->second->restore(data);
}

// Called by web/mw.js when a <canvas data-mw-canvas> appears in the DOM or is
// replaced by a region swap (canvas pixels are not part of the HTML).
val canvas_attached(std::string /*root_id*/, std::string canvas_id) {
    val result = val::object();
    try {
        for (auto& h : canvas_handlers()) h(canvas_id);
    } catch (const std::exception& e) {
        result.set("error", std::string(e.what()));
    }
    return result;
}

void unmount(std::string root_id) {
    mounts().erase(root_id);
    canvas_registry().clear();  // element/context caches re-resolve lazily
}

void on_invalidate(val callback) { invalidate_callback() = std::move(callback); }

std::string css() { return std::string(default_css()); }

#ifdef __EMSCRIPTEN__

std::unordered_map<int, FetchHandler>& fetch_handlers() {
    static std::unordered_map<int, FetchHandler> h;
    return h;
}

int next_fetch_id() {
    static int id = 1;
    return id++;
}

// Called from JS when fetch_json's promise resolves.
void fetch_resolved(int id, val data) {
    auto& handlers = fetch_handlers();
    auto it = handlers.find(id);
    if (it != handlers.end()) {
        it->second(data);
        handlers.erase(it);
    }
}

void fetch_json(std::string url, FetchHandler handler) {
    int id = next_fetch_id();
    fetch_handlers()[id] = std::move(handler);
    val::global("fetch")(url)
        .call<val>("then", val::global("Function")("r", "return r.json()"))
        .call<val>("then", val::global("Function")("d",
            std::string("Module._mw_fetch_resolved(") + std::to_string(id) + ", d)"));
}

#endif  // __EMSCRIPTEN__

}  // namespace

EMSCRIPTEN_BINDINGS(mywicked) {
    emscripten::function("mount", &mount);
    emscripten::function("event", &event);
    emscripten::function("refresh", &refresh);
    emscripten::function("unmount", &unmount);
    emscripten::function("onInvalidate", &on_invalidate);
    emscripten::function("canvasAttached", &canvas_attached);
    emscripten::function("onCanvasAttached", &on_canvas_attached);
    emscripten::function("css", &css);
    emscripten::function("saveState", &save_state);
    emscripten::function("restoreState", &restore_state);
    emscripten::function("saveSession", &save_session);
    emscripten::function("restoreSession", &restore_session);
#ifdef __EMSCRIPTEN__
    emscripten::function("_mw_fetch_resolved", &fetch_resolved);
#endif
}

}  // namespace mw::wasm
