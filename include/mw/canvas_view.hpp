#pragma once
// WebAssembly canvas views for the server host: a view compiled to a small
// WebAssembly module draws on a canvas that a server page emits with
// Ui::wasm_canvas(). The server sends parameters; the view draws.
//
//   // spinner.cpp, built with mywicked_add_wasm_module(app spinner SOURCES spinner.cpp)
//   #include <mw/canvas_view.hpp>
//   #include <GLES3/gl3.h>
//
//   class Spinner : public mw::wasm::CanvasView {
//       void start(const std::string& canvas_id) override { /* create the GL context */ }
//       void params(const mw::wasm::CanvasParams& p) override { speed_ = p.number("speed", 1); }
//       void frame(double t, double dt) override { /* draw */ }
//   };
//   MW_CANVAS_VIEW("spinner", Spinner);
//
//   // on the server
//   ui.wasm_canvas("scene", "spinner", 480, 320, {{"speed", std::to_string(speed)}});
//
// web/ client code (served at /_mw/client.js) loads /_mw/wasm/<module>.js once
// per page, creates one view per canvas and calls frame() from
// requestAnimationFrame. Region swaps keep the <canvas> element, so the GL
// context survives; changed parameters arrive through params().

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace mw::wasm {

// The parameters of a Ui::wasm_canvas() call.
class CanvasParams {
public:
    CanvasParams() = default;
    // Parses "a=1&b=x%20y" (form encoding, as Ui::wasm_canvas() writes it).
    static CanvasParams parse(std::string_view query);

    bool has(std::string_view name) const { return values_.find(name) != values_.end(); }
    std::string get(std::string_view name, std::string_view fallback = {}) const;
    // The value as a number; `fallback` when it is missing or not a number.
    double number(std::string_view name, double fallback = 0) const;
    // "1", "true", "on", "yes" are true; missing = fallback.
    bool flag(std::string_view name, bool fallback = false) const;
    // Parses "#rgb" or "#rrggbb" into 0..1 components; fallback when missing or malformed.
    struct Rgb { float r, g, b; };
    Rgb color(std::string_view name, Rgb fallback = {1, 1, 1}) const;

    const std::map<std::string, std::string, std::less<>>& values() const { return values_; }
    bool operator==(const CanvasParams&) const = default;

private:
    std::map<std::string, std::string, std::less<>> values_;
};

// One running view per canvas. Calls come in this order: start(), params(),
// then frame() every animation frame, with params() again whenever the server
// sends new values. The view is destroyed when its canvas leaves the page.
class CanvasView {
public:
    virtual ~CanvasView() = default;
    // The canvas is in the document: acquire its context here, by its DOM id
    // ("#" + canvas_id for emscripten_webgl_create_context()).
    virtual void start(const std::string& /*canvas_id*/) {}
    // Parameters from the server: once after start(), then on every change.
    virtual void params(const CanvasParams& /*p*/) {}
    // `t`: seconds since start(); `dt`: seconds since the previous frame.
    virtual void frame(double /*t*/, double /*dt*/) {}
};

using CanvasViewFactory = std::function<std::unique_ptr<CanvasView>()>;

// Registers a view under `name`; MW_CANVAS_VIEW does this at startup.
void register_canvas_view(std::string name, CanvasViewFactory factory);

namespace detail {
template <class V>
struct CanvasViewRegistrar {
    explicit CanvasViewRegistrar(const char* name) {
        register_canvas_view(name, [] { return std::make_unique<V>(); });
    }
};
}  // namespace detail

}  // namespace mw::wasm

#define MW_CANVAS_VIEW_CAT2(a, b) a##b
#define MW_CANVAS_VIEW_CAT(a, b) MW_CANVAS_VIEW_CAT2(a, b)
// Registers the CanvasView subclass `Class` under the view name `name`.
#define MW_CANVAS_VIEW(name, Class) \
    static const ::mw::wasm::detail::CanvasViewRegistrar<Class> MW_CANVAS_VIEW_CAT(mw_canvas_view_, __LINE__){name}
