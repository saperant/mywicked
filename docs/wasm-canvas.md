# WebAssembly canvases on server pages (`ui.wasm_canvas`)

A server page can hold a canvas that a small WebAssembly module draws on, for 3D views,
plots or anything else that needs to redraw every frame. The page and its controls stay
ordinary server-side mywicked; the module only draws. The server owns the state and sends
it to the module as parameters, and the module picks up changes live, without a reload.

Both halves build in one CMake build, and the module is compiled into the server binary,
so you still deploy one file.

```
browser                                   server binary
┌───────────────────────────────┐        ┌───────────────────────────────┐
│ <canvas>  ← scene3d.wasm draws │◄─GET──│ /_mw/wasm/scene3d.{js,wasm}    │
│   params() ← data-mw-params    │◄─swap─│ ui.wasm_canvas(..., params)    │
│ <select> <input> ...           │──POST►│ view: state → params           │
└───────────────────────────────┘        └───────────────────────────────┘
```

## Build

```cmake
add_executable(app main.cpp)
target_link_libraries(app PRIVATE mywicked::server)
mywicked_add_wasm_module(app scene3d SOURCES scene3d_view.cpp)
```

`mywicked_add_wasm_module(<target> <name> SOURCES ... [INCLUDE_DIRECTORIES ...]
[COMPILE_DEFINITIONS ...] [LINK_OPTIONS ...])` comes with `find_package(mywicked)` (and with
mywicked's own CMakeLists). It runs a nested Emscripten build of the sources as part of the
normal build, then compiles `<name>.js` and `<name>.wasm` into `<target>`. The server serves
them at `/_mw/wasm/<name>.js` and `/_mw/wasm/<name>.wasm`.

Emscripten is found from `MW_EMSCRIPTEN_TOOLCHAIN` (the path to `Emscripten.cmake`), then the
`EMSDK` environment variable, then `emcc` on `PATH`:

```sh
source ~/emsdk/emsdk_env.sh        # once per shell
cmake -S . -B build && cmake --build build
```

Without Emscripten the module is skipped with a configure message; the server still builds
and its canvases stay blank. `<target>` gets `MW_WASM_MODULE_<NAME>=1` when the module was
built, so the page can say so (see `examples/scene3d.cpp`). `-DMW_WASM_MODULES=OFF` skips
every module.

To serve a module built some other way, call
`mw::register_wasm_module(name, js_bytes, wasm_bytes)` before or while serving. The module
must be built as `mywicked_add_wasm_module()` builds it (`cmake/wasm_module/CMakeLists.txt`).

## The page (server side)

```cpp
ui.region("scene", [&] {
    ui.wasm_canvas("cube", "scene3d", 480, 320,
                   {{"speed", std::format("{:.2f}", speed)}, {"color", color}},
                   {.fallback = "This page needs WebGL2."});
});
```

`wasm_canvas(key, module, width, height, params, options)` emits a `<canvas>` inside a
wrapper that carries the parameters (form-encoded). Options: `view` (which view of the
module to run; empty = the first one registered), `cls`, `style`, `fallback`.

When the parameters change, the region re-renders like any other and the browser hands the
new values to the running view. The `<canvas>` element itself is kept across swaps
(`hx-preserve`), so its pixels and WebGL context survive. This works for event responses
and for pushes from `Application::invalidate()` / `Page::invalidate()`.

Give the canvas its own region, as above. A parameter change then re-sends only that small
wrapper, not the inputs next to it. Width and height are fixed when the canvas first
appears.

## The module (WebAssembly side)

```cpp
#include <mw/canvas_view.hpp>
#include <GLES3/gl3.h>
#include <emscripten/html5.h>

class Cube : public mw::wasm::CanvasView {
    void start(const std::string& canvas_id) override {
        EmscriptenWebGLContextAttributes attrs;
        emscripten_webgl_init_context_attributes(&attrs);
        attrs.majorVersion = 2;
        ctx_ = emscripten_webgl_create_context(("#" + canvas_id).c_str(), &attrs);
        emscripten_webgl_make_context_current(ctx_);
        // compile shaders, upload buffers ...
    }
    void params(const mw::wasm::CanvasParams& p) override {
        speed_ = p.number("speed", 0.25);
        color_ = p.color("color", {1, 0.5f, 0.2f});
    }
    void frame(double t, double dt) override {
        emscripten_webgl_make_context_current(ctx_);
        // draw ...
    }
};
MW_CANVAS_VIEW("cube", Cube);
```

- One view object per canvas. Calls arrive in order: `start(canvas_id)`, `params(p)`, then
  `frame(t, dt)` on every animation frame (`t` and `dt` in seconds), with `params(p)` again
  whenever the server sends new values. The view is destroyed when its canvas leaves the page.
- `CanvasParams`: `get(name, fallback)`, `number(name, fallback)`, `flag(name, fallback)`,
  `color(name, fallback)` (`#rgb` / `#rrggbb` to 0..1), `has(name)`, `values()`.
- A module can register several views; `WasmCanvasOptions::view` picks one.
- An exception from a view is logged to the browser console. One from `frame()` stops that
  view (the canvas gets `data-mw-wasm-state="error"`).
- The module talks to the page through four exported C functions, not embind, and is linked
  with `-sDYNAMIC_EXECUTION=0`, so it runs under the default CSP. If you use
  `emscripten::val` (embind) in a view, check it still works without `'unsafe-eval'`.
- It is linked with `-sMAX_WEBGL_VERSION=2` and `-fwasm-exceptions`. Extra flags go in
  `LINK_OPTIONS`.

## In the browser

The page's client script (`/_mw/client.js`) loads each module once, on the first canvas that
uses it, then drives every view from `requestAnimationFrame`. The canvas element shows its
state in `data-mw-wasm-state`: `loading`, `running` or `error`.

The module files are served with `Cache-Control: no-cache` and an `ETag`, so a browser
revalidates them on each page load and never runs a stale module after you deploy a new
binary.

## Security

WebAssembly compilation needs `'wasm-unsafe-eval'` in the CSP's `script-src`. The default
`options.content_security_policy` includes it. It allows compiling WebAssembly only; it does
not allow `eval()` of JavaScript. If you set your own CSP, keep it there or `wasm_canvas`
will not run.

## Example

`examples/scene3d.cpp` (server) and `examples/scene3d_view.cpp` (module): a lit, spinning
WebGL2 cube with speed, color and size controls, plus a "cycle color" switch that the
program's own thread drives through `Application::invalidate()`.

```sh
source ~/emsdk/emsdk_env.sh
cmake -S . -B build && cmake --build build --target scene3d
./build/scene3d 8080      # http://127.0.0.1:8080
```

The browser smoke test (`tests/browser_smoke.mjs`) loads it in Chromium and checks that the
cube draws, that a color change reaches the running view without replacing the canvas, and
that server pushes arrive.

## Compared with the WebAssembly host

The [WebAssembly host](wasm-host.md) runs whole pages in the browser, with no server. A
`wasm_canvas` keeps the page on the server and moves only the drawing to the browser.
