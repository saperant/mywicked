# WebAssembly host (`mw/wasm.hpp` + `web/mw.js`)

The same views compiled to WebAssembly run in the browser; `web/mw.js` plays htmx's
role (it implements the small htmx subset mywicked emits — no htmx is loaded) and calls
into the module synchronously. No network is involved in events.

## Build and run

```sh
source ~/emsdk/emsdk_env.sh
emcmake cmake -S . -B build-wasm -DCMAKE_BUILD_TYPE=MinSizeRel && cmake --build build-wasm -j
ctest --test-dir build-wasm                     # core tests under node
python3 -m http.server -d build-wasm/web 8000   # http://127.0.0.1:8000
```

`build-wasm/web/` contains the Emscripten output (`demo_wasm.js` + `demo_wasm.wasm`),
plus copies of `mw.js` and `index.html`.

## C++ side

```cpp
#include <mw/wasm.hpp>

int main() {
    auto& host = mw::wasm::host();
    host.mount<Counter>("counter", counter_view, "Counter");  // state struct + view
    host.mount<TodoPage>("todo");                              // Page subclass
}
```

One `Session` is shared by every UI mounted in the document. Events are handled
synchronously; `Page::invalidate()` schedules a re-render.

## Persistence (localStorage)

State lives in WASM memory by default and is lost on reload. To persist it, override
`save()` / `restore()` on your `Page` (and/or `Session`) subclasses; `web/mw.js`
serializes them to `localStorage` (debounced after each event) and restores before
the first render, keyed by page name + mount id:

```cpp
class TodoPage : public mw::Page {
    std::string save() const override { /* serialize items */ }
    void restore(std::string_view data) override { /* deserialize items */ }
};
```

Opt out per mount: `mw.mount(el, 'todo', { persist: false })`.

Widget state (`ui.state<T>()`) is **not** persisted — it resets on reload. This is
deliberate: widget state is transient UI state (e.g. "this row is in edit mode"),
while page and session state are the data you want to keep.

## JavaScript side

```js
import createApp from './app_wasm.js';   // Emscripten MODULARIZE + EXPORT_ES6 output
import { load } from './mw.js';

const mw = await load(createApp);          // injects the widget CSS (scoped to .mw-root)
const ui = mw.mount(document.querySelector('#counter'), 'counter', { optional: 'params' });
ui.rootId;                                 // the generated root element id
ui.unmount();
```

- Any number of UIs can be mounted per document; widget ids are seeded by the root id,
  so they never clash.
- `mount(host, page, params)` — `params` are the page's `param(name)` values.
- Widget CSS is scoped to `.mw-root` and derived from `currentColor`, so embedded UIs
  pick up the site's font and colors; the stylesheet is injected first, so site styles
  override it.

## Canvas: 2D/3D graphics on the device

`ui.canvas()` emits a `<canvas>` and returns its DOM id. Draw on it directly — every
frame, from a timer or `requestAnimationFrame`, with no HTML round-trip. Region
diffing re-sends the element only when its attributes change; `web/mw.js` then reports
the new element via `canvasAttached`, because canvas pixels are not part of the HTML.

```cpp
class PhysicsPage : public mw::Page {
public:
    void on_init() override {
        reset();
        timer_ = emscripten_set_interval([](void* self) { static_cast<PhysicsPage*>(self)->tick(); }, 16, this);
        // A region swap replaces the <canvas> element: redraw on the new one.
        mw::wasm::on_canvas_attached([this](const std::string& id) {
            if (id == canvas_id_) draw();
        });
    }
    void render(mw::Ui& ui) override {
        ui.region("hud", [&] { ui.textf("{} balls · {:.0f} fps", balls_.size(), fps_); });
        canvas_id_ = ui.canvas("sim", 480, 320);   // <canvas>, DOM id returned
        ui.row([&] {
            if (ui.button(running_ ? "Pause###toggle" : "Resume###toggle")) running_ = !running_;
            if (ui.button("Reset")) reset();
        });
    }
private:
    void tick() {                       // ~60 Hz
        step(1.0 / 60);
        draw();
        if (hud_due()) invalidate();    // re-sends only the HUD region, a few times per second
    }
    void draw() {
        auto c = mw::wasm::canvas2d(canvas_id_);   // Canvas 2D context of the element
        c.fill_style("#1b1916");
        c.fill_rect(0, 0, 480, 320);
        c.fill_style("#ece6dd");
        for (auto& b : balls_) {
            c.begin_path();
            c.arc(b.x, b.y, b.r, 0, 6.2832);
            c.fill();
        }
    }
    // ...
};
```

### 2D

`mw::wasm::canvas2d(id)` wraps the common Canvas 2D calls on
`mw::wasm::canvas(id).context("2d")`:

`clear(w, h)`, `fill_style(css)`, `stroke_style(css)`, `line_width(w)`,
`fill_rect(x, y, w, h)`, `clear_rect(x, y, w, h)`, `begin_path()`, `move_to(x, y)`,
`line_to(x, y)`, `arc(x, y, r, a0, a1)`, `fill()`, `stroke()`, `fill_text(text, x, y)`.

`raw()` returns the `CanvasRenderingContext2D` as `emscripten::val` for everything else
(`ctx.call<void>("setLineDash", ...)`, `ctx["canvas"]`, …).

### 3D

`mw::wasm::canvas(id).context("webgl2")` gives the same raw `emscripten::val` handle for
a WebGL2 context (likewise `"webgl"`). Alternatively use Emscripten's own GL bindings on
the same element:

```cpp
EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context(("#" + id).c_str(), &attrs);
emscripten_webgl_make_context_current(ctx);
// glClear(...), … from <emscripten/webgl.h>
```

Remember to recreate the context in your `on_canvas_attached` handler: a region swap
replaces the element, and its GL context with it.

### API summary

- `mw::wasm::canvas(dom_id)` → `Canvas&`: `id()`, `element()` (throws if gone),
  `context(type)` — `getContext(type)` cached per type; the cache is dropped when a
  swap replaces the element.
- `mw::wasm::canvas2d(dom_id)` → `Canvas2d` (above).
- `mw::wasm::on_canvas_attached(fn)` — `fn` is called with the DOM id of every
  `<canvas data-mw-canvas>` that appears or is replaced by a swap.

### Demo

The `physics` page in `examples/demo_wasm.cpp` (mounted in `web/index.html`) runs a
bouncing-balls simulation entirely on the device — capture of the actual WASM module:

<video src="physics-demo.mp4" controls muted loop playsinline width="480"></video>

## Known limitations

- Widget state (`ui.state<T>()`) resets on reload by design — it is transient UI
  state. Page and session state persist to localStorage (see above).
- The module is built with `-sENVIRONMENT=web`; the core tests run under node via ctest.
