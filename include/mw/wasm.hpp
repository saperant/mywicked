#pragma once
// Layer 2 WebAssembly host: runs pages inside the browser, driven by web/mw.js.
//
//   int main() {
//       mw::wasm::host().mount<Counter>("counter", counter_view);
//   }
//
//   // in the website:
//   import createApp from './app.js';      // Emscripten output
//   import { load } from './mw.js';
//   const mw = await load(createApp);
//   mw.mount(document.querySelector('#counter'), 'counter');
//
// One Session is shared by every UI mounted in the document. Events are
// handled synchronously; Page::invalidate() schedules a re-render.

#include "mw/page.hpp"

#ifdef __EMSCRIPTEN__
#include <emscripten/val.h>

#include <functional>
#include <string>
#include <unordered_map>
#endif

namespace mw::wasm {

class Host : public PageRegistry {};

Host& host();

#ifdef __EMSCRIPTEN__

// A <canvas> element emitted by Ui::canvas(), resolved by its DOM id.
// The element and its contexts are cached; when a region swap replaces the
// element (canvas pixels are not HTML), the cache is dropped and the context
// is re-acquired on the new element.
class Canvas {
public:
    explicit Canvas(std::string dom_id) : dom_id_(std::move(dom_id)) {}

    const std::string& id() const { return dom_id_; }
    // The current DOM element; throws if it is gone (e.g. after unmount).
    emscripten::val element();
    // element().getContext(type), cached per type: "2d", "webgl", "webgl2", ...
    emscripten::val context(const std::string& type);

private:
    std::string dom_id_;
    emscripten::val element_{emscripten::val::undefined()};
    std::unordered_map<std::string, emscripten::val> contexts_;
};

// The canvas with this DOM id (from Ui::canvas()), created on first use.
Canvas& canvas(std::string_view dom_id);

// The common Canvas 2D calls on canvas(dom_id).context("2d"); raw() returns
// the context itself (emscripten::val) for everything else. For 3D, use
// canvas(dom_id).context("webgl2") the same way, or Emscripten's
// emscripten_webgl_create_context("#<id>") with <emscripten/webgl.h>.
class Canvas2d {
public:
    explicit Canvas2d(std::string_view dom_id) : dom_id_(dom_id) {}

    emscripten::val raw() { return canvas(dom_id_).context("2d"); }
    void clear(double w, double h);
    void fill_style(std::string_view css);
    void stroke_style(std::string_view css);
    void line_width(double w);
    void fill_rect(double x, double y, double w, double h);
    void clear_rect(double x, double y, double w, double h);
    void stroke_rect(double x, double y, double w, double h);
    void begin_path();
    void close_path();
    void move_to(double x, double y);
    void line_to(double x, double y);
    void quadratic_curve_to(double cx, double cy, double x, double y);
    void bezier_curve_to(double c1x, double c1y, double c2x, double c2y, double x, double y);
    void arc(double x, double y, double r, double a0, double a1);
    void arc_to(double x1, double y1, double x2, double y2, double r);
    void ellipse(double x, double y, double rx, double ry, double rotation, double a0, double a1);
    void rect(double x, double y, double w, double h);
    void fill();
    void stroke();
    void clip();
    void fill_text(std::string_view text, double x, double y);
    void stroke_text(std::string_view text, double x, double y);
    void save();
    void restore();
    void translate(double x, double y);
    void scale(double x, double y);
    void rotate(double angle);
    void set_font(std::string_view font);
    void set_global_alpha(double alpha);
    void set_line_dash(double offset, std::vector<double> dashes);

private:
    std::string dom_id_;
};

Canvas2d canvas2d(std::string_view dom_id);

// Thin WebGL2 wrapper over canvas(dom_id).context("webgl2"). raw() returns the
// WebGL2RenderingContext (emscripten::val) for everything else.
class WebGL {
public:
    explicit WebGL(std::string_view dom_id) : dom_id_(dom_id) {}

    emscripten::val raw() { return canvas(dom_id_).context("webgl2"); }
    void clear_color(double r, double g, double b, double a);
    void clear();
    void viewport(int x, int y, int w, int h);
    void enable(unsigned cap);
    void disable(unsigned cap);
    void blend_func(unsigned src, unsigned dst);

private:
    std::string dom_id_;
};

WebGL webgl(std::string_view dom_id);

// Registers a handler called with the DOM id of every <canvas> element that
// appears or is replaced by a region swap (web/mw.js reports them via
// canvasAttached). Use it to redraw event-driven (non-animating) canvases.
using CanvasAttachHandler = std::function<void(const std::string& canvas_id)>;
void on_canvas_attached(CanvasAttachHandler handler);

// Async data loading: fetch JSON from `url` in the browser, call `handler`
// with the parsed value, then invalidate the page so the new state renders.
// Usage in a view or event handler:
//   mw::wasm::fetch_json("/api/data", [this](emscripten::val data) {
//       items_ = parse(data);
//       invalidate();
//   });
using FetchHandler = std::function<void(emscripten::val)>;
void fetch_json(std::string url, FetchHandler handler);

#endif  // __EMSCRIPTEN__

}  // namespace mw::wasm
