// JavaScript bindings for the WebAssembly host. Every call returns an object
// with `html` and `redirect`, or `error` if the view threw.
#include "mw/wasm.hpp"

#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <stdexcept>

namespace mw::wasm {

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

void unmount(std::string root_id) { mounts().erase(root_id); }

void on_invalidate(val callback) { invalidate_callback() = std::move(callback); }

std::string css() { return std::string(default_css()); }

}  // namespace

EMSCRIPTEN_BINDINGS(mywicked) {
    emscripten::function("mount", &mount);
    emscripten::function("event", &event);
    emscripten::function("refresh", &refresh);
    emscripten::function("unmount", &unmount);
    emscripten::function("onInvalidate", &on_invalidate);
    emscripten::function("css", &css);
}

}  // namespace mw::wasm
