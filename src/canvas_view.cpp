// Runtime of a WebAssembly canvas module (mw/canvas_view.hpp). The client
// script on server pages calls these exports through ccall; no embind, so the
// module runs under a CSP without 'unsafe-eval'.
#include "mw/canvas_view.hpp"

#include <emscripten/console.h>
#include <emscripten/emscripten.h>

#include <cctype>
#include <cstdlib>
#include <exception>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mw::wasm {

namespace {

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string form_decode(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '+') {
            out += ' ';
        } else if (c == '%' && i + 2 < s.size() && hex_digit(s[i + 1]) >= 0 &&
                   hex_digit(s[i + 2]) >= 0) {
            out += static_cast<char>(hex_digit(s[i + 1]) * 16 + hex_digit(s[i + 2]));
            i += 2;
        } else {
            out += c;
        }
    }
    return out;
}

struct Registry {
    std::vector<std::pair<std::string, CanvasViewFactory>> factories;
    std::unordered_map<int, std::unique_ptr<CanvasView>> views;
    int next = 1;
};

Registry& registry() {
    static Registry r;
    return r;
}

CanvasView* find(int handle) {
    auto& v = registry().views;
    auto it = v.find(handle);
    return it == v.end() ? nullptr : it->second.get();
}

// The browser console, without pulling iostream into the module.
void report(std::string_view what, std::string_view detail) {
    std::string msg = "mywicked canvas view: ";
    msg += what;
    if (!detail.empty()) msg += std::string(": ") + std::string(detail);
    emscripten_console_error(msg.c_str());
}

template <class F>
int guarded(const char* what, F&& f) {
    try {
        f();
        return 0;
    } catch (const std::exception& e) {
        report(what, e.what());
    } catch (...) {
        report(what, "failed");
    }
    return -1;
}

}  // namespace

CanvasParams CanvasParams::parse(std::string_view query) {
    CanvasParams p;
    while (!query.empty()) {
        auto amp = query.find('&');
        auto pair = query.substr(0, amp);
        query = amp == std::string_view::npos ? std::string_view{} : query.substr(amp + 1);
        if (pair.empty()) continue;
        auto eq = pair.find('=');
        auto key = form_decode(pair.substr(0, eq));
        auto value = eq == std::string_view::npos ? std::string{} : form_decode(pair.substr(eq + 1));
        p.values_[std::move(key)] = std::move(value);
    }
    return p;
}

std::string CanvasParams::get(std::string_view name, std::string_view fallback) const {
    auto it = values_.find(name);
    return it == values_.end() ? std::string(fallback) : it->second;
}

double CanvasParams::number(std::string_view name, double fallback) const {
    auto it = values_.find(name);
    if (it == values_.end()) return fallback;
    const auto& s = it->second;
    // strtod, not from_chars: libc++ has no floating-point from_chars yet.
    if (s.empty() || std::isspace(static_cast<unsigned char>(s[0]))) return fallback;
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    return end == s.c_str() + s.size() ? v : fallback;
}

bool CanvasParams::flag(std::string_view name, bool fallback) const {
    auto it = values_.find(name);
    if (it == values_.end()) return fallback;
    const auto& s = it->second;
    return s == "1" || s == "true" || s == "on" || s == "yes";
}

CanvasParams::Rgb CanvasParams::color(std::string_view name, Rgb fallback) const {
    auto s = get(name);
    if (s.size() != 4 && s.size() != 7) return fallback;
    if (s[0] != '#') return fallback;
    int d[6];
    for (std::size_t i = 1; i < s.size(); ++i)
        if ((d[i - 1] = hex_digit(s[i])) < 0) return fallback;
    if (s.size() == 4) return {d[0] / 15.f, d[1] / 15.f, d[2] / 15.f};
    return {(d[0] * 16 + d[1]) / 255.f, (d[2] * 16 + d[3]) / 255.f, (d[4] * 16 + d[5]) / 255.f};
}

void register_canvas_view(std::string name, CanvasViewFactory factory) {
    registry().factories.emplace_back(std::move(name), std::move(factory));
}

}  // namespace mw::wasm

using mw::wasm::CanvasParams;

extern "C" {

// Creates the view `view` ("" = the first registered) on the canvas with DOM id
// `canvas_id`. Returns a handle > 0, or 0 if there is no such view or it threw.
EMSCRIPTEN_KEEPALIVE int mw_canvas_create(const char* view, const char* canvas_id) {
    auto& r = mw::wasm::registry();
    std::string_view name = view ? view : "";
    const mw::wasm::CanvasViewFactory* factory = nullptr;
    for (const auto& [n, f] : r.factories) {
        if (name.empty() || n == name) {
            factory = &f;
            break;
        }
    }
    if (!factory) {
        mw::wasm::report("no view named '" + std::string(name) + "' in this module", {});
        return 0;
    }
    int handle = r.next++;
    int rc = mw::wasm::guarded("start", [&] {
        auto v = (*factory)();
        v->start(canvas_id ? canvas_id : "");
        r.views.emplace(handle, std::move(v));
    });
    return rc == 0 ? handle : 0;
}

EMSCRIPTEN_KEEPALIVE int mw_canvas_params(int handle, const char* query) {
    auto* v = mw::wasm::find(handle);
    if (!v) return -1;
    return mw::wasm::guarded("params", [&] { v->params(CanvasParams::parse(query ? query : "")); });
}

EMSCRIPTEN_KEEPALIVE int mw_canvas_frame(int handle, double t, double dt) {
    auto* v = mw::wasm::find(handle);
    if (!v) return -1;
    return mw::wasm::guarded("frame", [&] { v->frame(t, dt); });
}

EMSCRIPTEN_KEEPALIVE void mw_canvas_destroy(int handle) { mw::wasm::registry().views.erase(handle); }

}  // extern "C"
